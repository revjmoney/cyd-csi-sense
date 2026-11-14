// SPDX-License-Identifier: GPL-3.0-or-later
// CYD-CSI-SENSE by JMSCNC, Copyright (C) 2026 Rev. J. Money / JMSCNC (jmscnc.com).
// Licensed GPL-3.0-or-later; keep this attribution (GPLv3 section 7(b), see NOTICE.md).
// Host unit tests for PERIMETER MODE (src/common/perimeter.*).  Run: test/host/run.sh
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "perimeter.h"

using namespace csi;
using namespace csi::perim;
static int fails = 0;
#define CHECK(c) do { if (!(c)) { printf("FAIL %s:%d  %s\n", __FILE__, __LINE__, #c); fails++; } } while (0)
static float frand() { return rand() / (float)RAND_MAX; }

static void testSipHash() {
    // reference vector from the SipHash paper: key 00..0f, message 00..0e
    uint8_t k[16], m[15];
    for (int i = 0; i < 16; i++) k[i] = i;
    for (int i = 0; i < 15; i++) m[i] = i;
    uint64_t h = siphash24(k, m, 15);
    printf("siphash: %016llx\n", (unsigned long long)h);
    CHECK(h == 0xa129ca6149be45e5ULL);
}

static void testFrames() {
    GroupKey g = groupKeyFrom("my-camp-key"), other = groupKeyFrom("someone-else");
    CHECK(g.id != other.id);
    PBeacon b = {};
    b.h = {kMagicP, kPVer, PT_BEACON, g.id, 0x1234};
    b.seq = 7;
    sealFrame((uint8_t*)&b, sizeof(b), g);
    CHECK(openFrame((uint8_t*)&b, sizeof(b), g) == PT_BEACON);
    CHECK(openFrame((uint8_t*)&b, sizeof(b), other) == 0);  // other group: ignored
    PBeacon f = b;
    f.h.group = other.id;                                    // spoofed id, wrong key
    CHECK(openFrame((uint8_t*)&f, sizeof(f), other) == 0);
    b.seq = 8;                                               // tampered
    CHECK(openFrame((uint8_t*)&b, sizeof(b), g) == 0);
    uint8_t s[summarySize(3)] = {};
    PSummaryHead h = {};
    h.h = {kMagicP, kPVer, PT_SUMMARY, g.id, 1};
    h.n = 3;
    memcpy(s, &h, sizeof(h));
    sealFrame(s, sizeof(s), g);
    CHECK(openFrame(s, sizeof(s), g) == PT_SUMMARY);
    CHECK(openFrame(s, sizeof(s) - 1, g) == 0);
    printf("frames: beacon %d B, summary(12) %d B\n", (int)sizeof(PBeacon), (int)summarySize(kMaxEntries));
}

static void testDedupe() {
    Dedupe d;
    CHECK(!d.seen(5, 1));
    CHECK(d.seen(5, 1));
    CHECK(!d.seen(5, 2));
    CHECK(!d.seen(6, 1));
}

static void testRelayRule() {
    CHECK(shouldRelay(false, 1, 2, 5));     // closer to the base than the sender: relay
    CHECK(!shouldRelay(false, 2, 1, 5));    // farther: don't
    CHECK(!shouldRelay(false, 2, 2, 5));    // same ring: don't
    CHECK(shouldRelay(false, 0xff, 1, 5));  // unknown: flood
    CHECK(!shouldRelay(false, 1, 2, 1));    // TTL spent
    CHECK(!shouldRelay(true, 0, 1, 5));     // the base consumes
}

static void testNeighbors() {
    NeighborTable t;
    PBeacon b = {};
    uint8_t mac[6] = {1, 2, 3, 4, 5, 6};
    b.h.src = 0x0506;
    b.hops = 2;
    bool nw;
    int s = t.upsert(mac, b, -60, 1000, &nw);
    CHECK(s == 0 && nw);
    CHECK(t.upsert(mac, b, -60, 1100, &nw) == 0 && !nw);
    CHECK(t.hopsToBase(false) == 3);
    CHECK(t.expire(12000) == 1u);
    CHECK(t.count() == 0);
}

static void testLinkScore() {
    PerimLink l;
    float x[kLinkDims];
    uint32_t t = 0;
    for (int i = 0; i < 400; i++, t += 100) {  // 10 Hz, quiet: 40 s
        for (int k = 0; k < kLinkDims; k++) x[k] = 1.0f + 0.01f * (frand() - 0.5f);
        l.pushFeat(x, -60, t);
        if (i % 5 == 0) l.tick(t);
    }
    CHECK(l.calibrated());
    float quiet = l.score();
    float peak = 0;
    for (int i = 0; i < 50; i++, t += 100) {  // someone walks through the link
        for (int k = 0; k < kLinkDims; k++) x[k] = 1.0f + 0.01f * (frand() - 0.5f) + 0.1f * sinf(t * 0.006f + k);
        l.pushFeat(x, -60, t);
        if (i % 5 == 0) { l.tick(t); if (l.score() > peak) peak = l.score(); }
    }
    printf("link score: quiet %.2f, walking peak %.1f\n", quiet, peak);
    CHECK(quiet < 1.0f);
    CHECK(peak > 3.0f);
}

static void testMapContact() {
    PerimMap m;
    m.reset(1);
    // square of four nodes + base in the middle, placed by hand
    uint16_t ids[4] = {10, 11, 12, 13};
    int xy[4][2] = {{200, 200}, {800, 200}, {800, 800}, {200, 800}};
    uint32_t t = 1000;
    for (int i = 0; i < 4; i++) m.touchNode(ids[i], 3900, 1, 0, t);
    for (int i = 0; i < 4; i++) m.place(ids[i], xy[i][0], xy[i][1]);
    m.place(1, 500, 500);
    // the two diagonals 10-12 and 11-13 are disturbed: they cross at the centre
    auto send = [&](uint16_t orig, uint16_t peer, float s) {
        PSummaryHead h = {};
        h.orig = orig;
        h.n = 1;
        PEntry e = {peer, qScore(s), -60};
        m.ingest(h, &e, t);
    };
    send(10, 12, 3.0f);
    send(11, 13, 3.0f);
    send(10, 11, 0.2f);
    m.update(t);
    printf("contact: active %d at (%.0f, %.0f) links %d\n", m.contact.active, m.contact.x, m.contact.y, m.contact.nLinks);
    CHECK(m.contact.active);
    CHECK(fabsf(m.contact.x - 500) < 5 && fabsf(m.contact.y - 500) < 5);
    // relayed / far-away node with no placement still gets a ring position
    m.touchNode(20, 0, 3, 0, t);
    m.update(t);
    int i20 = m.findNode(20);
    CHECK(i20 >= 0 && (m.nodes[i20].x != 0 || m.nodes[i20].y != 0));
    // contact clears 5 s after the links go quiet
    send(10, 12, 0.1f);
    send(11, 13, 0.1f);
    t += 6000;
    m.update(t);
    CHECK(!m.contact.active);
}

int main() {
    srand(7);
    testSipHash();
    testFrames();
    testDedupe();
    testRelayRule();
    testNeighbors();
    testLinkScore();
    testMapContact();
    if (fails) { printf("\n%d perimeter test(s) FAILED\n", fails); return 1; }
    printf("\nall perimeter tests passed\n");
    return 0;
}
