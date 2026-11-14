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

    uint8_t ly[layoutSize(2)] = {};
    PLayoutHead lh = {};
    lh.h = {kMagicP, kPVer, PT_LAYOUT, g.id, 1};
    lh.n = 2;
    lh.originId = 1;
    memcpy(ly, &lh, sizeof(lh));
    PLayoutNode ln[2] = {{1, 0, 0, 1, 0}, {10, 300, 0, 2, 0}};
    memcpy(ly + sizeof(lh), ln, sizeof(ln));
    sealFrame(ly, sizeof(ly), g);
    CHECK(openFrame(ly, sizeof(ly), g) == PT_LAYOUT);
    CHECK(openFrame(ly, sizeof(ly) - 1, g) == 0);
    ly[sizeof(lh)] ^= 1;
    CHECK(openFrame(ly, sizeof(ly), g) == 0);  // bad tag
    printf("frames: beacon %d B, summary(12) %d B, layout(2) %d B\n",
           (int)sizeof(PBeacon), (int)summarySize(kMaxEntries), (int)layoutSize(2));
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
    int nMove = 0;
    for (int i = 0; i < m.nCells; i++)
        if (m.cells[i].state == CELL_MOVE) nMove++;
    CHECK(m.nCells > 0 && nMove > 0);  // tripped diagonals light grid cells too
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


static void testShapes() {
    int16_t x[8], y[8];
    CHECK(shapeSlotCount(SHAPE_TRIANGLE, 6) == 3);
    CHECK(shapeSlotCount(SHAPE_SQUARE, 6) == 4);
    CHECK(shapeSlotCount(SHAPE_OCTAGON, 6) == 8);
    CHECK(shapeSlotCount(SHAPE_CIRCLE, 6) == 6);
    CHECK(shapeNeedCount(SHAPE_TRIANGLE, 99) == 3);
    CHECK(shapeFromName("square") == SHAPE_SQUARE);
    CHECK(shapeFromName("ring") == SHAPE_CIRCLE);
    for (int i = 0; i < 3; i++) shapeSlotXY(SHAPE_TRIANGLE, 3, i, &x[i], &y[i]);
    // slot 0 at the top (smaller y in screen coords)
    CHECK(y[0] < y[1] && y[0] < y[2]);
    CHECK(x[1] > x[2]);  // slot 1 is the right-hand vertex
    uint8_t a[64], b[64];
    int n = shapeExpectedPairs(SHAPE_TRIANGLE, 3, a, b, 32);
    CHECK(n == 3);  // three edges
    n = shapeExpectedPairs(SHAPE_SQUARE, 4, a, b, 32);
    CHECK(n == 6);  // 4 edges + 2 diagonals
    n = shapeExpectedPairs(SHAPE_OCTAGON, 8, a, b, 64);
    CHECK(n == 28);  // K8: every pair is a tripwire (edges + interior chords)
    n = shapeExpectedPairs(SHAPE_LINE, 2, a, b, 32);
    CHECK(n == 1);
    n = shapeExpectedPairs(SHAPE_PENTAGON, 5, a, b, 32);
    CHECK(n == 10);
    n = shapeExpectedPairs(SHAPE_HEXAGON, 6, a, b, 32);
    CHECK(n == 15);
    n = shapeExpectedPairs(SHAPE_HEPTAGON, 7, a, b, 32);
    CHECK(n == 21);
    n = shapeExpectedPairs(SHAPE_CIRCLE, 9, a, b, 64);
    CHECK(n == 36);  // K9
    CHECK(autoShapeForCount(2) == SHAPE_LINE);
    CHECK(autoShapeForCount(3) == SHAPE_TRIANGLE);
    CHECK(autoShapeForCount(4) == SHAPE_SQUARE);
    CHECK(autoShapeForCount(5) == SHAPE_PENTAGON);
    CHECK(autoShapeForCount(6) == SHAPE_HEXAGON);
    CHECK(autoShapeForCount(7) == SHAPE_HEPTAGON);
    CHECK(autoShapeForCount(8) == SHAPE_OCTAGON);
    CHECK(autoShapeForCount(9) == SHAPE_CIRCLE);
    CHECK(shapeFromName("auto") == SHAPE_AUTO);
    CHECK(shapeNeedCount(SHAPE_AUTO, 99) == 2);
    CHECK(resolvedShape(SHAPE_AUTO, 4) == SHAPE_SQUARE);
}

static void testRingOrder() {
    uint16_t ids[4] = {10, 20, 30, 40};
    int8_t rssi[16];
    for (int i = 0; i < 16; i++) rssi[i] = -100;
    for (int i = 0; i < 4; i++) rssi[i * 4 + i] = 0;
    // strong ring 10-30-20-40-10, weak diagonals
    auto set = [&](uint16_t a, uint16_t b, int8_t r) {
        int ia = -1, ib = -1;
        for (int i = 0; i < 4; i++) { if (ids[i] == a) ia = i; if (ids[i] == b) ib = i; }
        rssi[ia * 4 + ib] = r;
        rssi[ib * 4 + ia] = r;
    };
    set(10, 30, -40);
    set(30, 20, -42);
    set(20, 40, -41);
    set(40, 10, -43);
    set(10, 20, -80);
    set(30, 40, -80);
    uint16_t order[4];
    CHECK(ringOrderFromRssi(ids, rssi, 4, order) == 4);
    printf("ring order: %u %u %u %u\n", order[0], order[1], order[2], order[3]);
    CHECK(order[0] == 10);
    // after orientation, the ring is 10-30-20-40 (next hop from 10 is 30, not 40,
    // because 30 < 40? wait we flip so order[1] < order[n-1], 30 vs 40, so 10-30-20-40)
    CHECK(order[1] == 30 && order[2] == 20 && order[3] == 40);

    // no RSSI: id / MAC order
    int8_t none[16];
    for (int i = 0; i < 16; i++) none[i] = -100;
    uint16_t scramble[4] = {40, 10, 30, 20};
    CHECK(ringOrderFromRssi(scramble, none, 4, order) == 4);
    CHECK(order[0] == 10 && order[1] == 20 && order[2] == 30 && order[3] == 40);
}

static void testAutoArrange() {
    PerimMap m;
    m.reset(1);
    m.setShape(SHAPE_SQUARE);
    uint32_t t = 1000;
    uint16_t ids[4] = {10, 20, 30, 40};
    for (int i = 0; i < 4; i++) m.touchNode(ids[i], 3900, 1, 0, t);
    // RSSI ring 10-30-20-40
    auto send = [&](uint16_t a, uint16_t b, int8_t r) {
        PSummaryHead h = {};
        h.orig = a;
        h.n = 1;
        PEntry e = {b, qScore(0.2f), r};
        m.ingest(h, &e, t);
    };
    send(10, 30, -40);
    send(30, 20, -42);
    send(20, 40, -41);
    send(40, 10, -43);
    m.layout();
    CHECK(m.needCount() == 4);
    CHECK(m.readyCount() == 4);
    CHECK(!m.waiting());
    // four vertices of an axis-aligned square; auto order starts at 10
    int i10 = m.findNode(10), i30 = m.findNode(30);
    CHECK(i10 >= 0 && m.nodes[i10].slot == 0);
    CHECK(i30 >= 0 && m.nodes[i30].slot == 1);
    // manual slot overrides auto
    m.assignSlot(40, 0);
    m.layout();
    int i40 = m.findNode(40);
    CHECK(i40 >= 0 && m.nodes[i40].slot == 0 && m.nodes[i40].slotLocked);
    CHECK(m.nodes[i10].slot != 0);  // 10 was bumped off slot 0

    // partial triangle
    PerimMap p;
    p.reset(1);
    p.setShape(SHAPE_TRIANGLE);
    p.touchNode(10, 0, 1, 0, t);
    p.touchNode(20, 0, 1, 0, t);
    p.layout();
    CHECK(p.waiting());
    CHECK(p.readyCount() == 2 && p.needCount() == 3);
    CHECK(p.nodes[p.findNode(10)].slot >= 0);
    // empty third slot still has coordinates
    CHECK(p.nSlots == 3);
}

static void testAutoShapeAndCompleteGraph() {
    // Auto: live count includes the base; 2=line, 4=square vertices, 5=pentagon, 9=circle.
    PerimMap m;
    m.reset(1);
    CHECK(m.shape == SHAPE_AUTO);
    CHECK(m.liveCount() == 1);
    CHECK(m.waiting());  // Auto waits until 2 live units
    m.touchNode(10, 0, 1, 0, 1000);
    m.layout();
    CHECK(!m.waiting());
    CHECK(m.liveCount() == 2);
    CHECK(m.resolved() == SHAPE_LINE);
    CHECK(m.nSlots == 2);
    int i1 = m.findNode(1), i10 = m.findNode(10);
    CHECK(i1 >= 0 && i10 >= 0);
    CHECK(m.nodes[i1].slot >= 0 && m.nodes[i10].slot >= 0);
    CHECK(m.nodes[i1].slot != m.nodes[i10].slot);
    // base is a vertex, not stuck at the centre
    const int c = kMapSize / 2;
    CHECK(!(m.nodes[i1].x == c && m.nodes[i1].y == c));

    m.touchNode(20, 0, 1, 0, 1100);
    m.touchNode(30, 0, 1, 0, 1200);
    m.layout();
    CHECK(m.resolved() == SHAPE_SQUARE);
    CHECK(m.nSlots == 4);
    CHECK(m.liveCount() == 4);
    // all four, including the base, sit on square vertices
    int slots[4] = {-1,-1,-1,-1};
    uint16_t ids[4] = {1, 10, 20, 30};
    for (int k = 0; k < 4; k++) {
        int i = m.findNode(ids[k]);
        CHECK(i >= 0);
        CHECK(m.nodes[i].slot >= 0 && m.nodes[i].slot < 4);
        slots[m.nodes[i].slot] = ids[k];
        CHECK(!(m.nodes[i].x == c && m.nodes[i].y == c));
    }
    for (int s = 0; s < 4; s++) CHECK(slots[s] > 0);
    uint16_t pa[16], pb[16];
    int np = m.expectedPairs(pa, pb, 16);
    CHECK(np == 6);  // K4
    int filled = 0;
    for (int i = 0; i < np; i++) if (pa[i] && pb[i]) filled++;
    CHECK(filled == 6);

    // manual slot is kept when another node joins (square -> pentagon)
    m.assignSlot(10, 0);
    m.touchNode(40, 0, 1, 0, 1300);
    m.layout();
    CHECK(m.resolved() == SHAPE_PENTAGON);
    CHECK(m.nSlots == 5);
    CHECK(m.nodes[m.findNode(10)].slot == 0 && m.nodes[m.findNode(10)].slotLocked);
    np = m.expectedPairs(pa, pb, 16);
    CHECK(np == 10);  // K5

    // 9 live nodes -> circle, complete graph K9
    for (uint16_t id = 50; id <= 80; id += 10) m.touchNode(id, 0, 1, 0, 1400);
    m.layout();
    CHECK(m.liveCount() == 9);
    CHECK(m.resolved() == SHAPE_CIRCLE);
    CHECK(m.nSlots == 9);
    uint16_t qa[64], qb[64];
    np = m.expectedPairs(qa, qb, 64);
    CHECK(np == 36);

    // explicit square still parks the base at the centre (legacy)
    PerimMap s;
    s.reset(1);
    s.setShape(SHAPE_SQUARE);
    for (uint16_t id = 10; id <= 40; id += 10) s.touchNode(id, 0, 1, 0, 1000);
    s.layout();
    int bi = s.findNode(1);
    CHECK(bi >= 0);
    CHECK(s.nodes[bi].x == c && s.nodes[bi].y == c);
    CHECK(s.nodes[bi].slot < 0);
    CHECK(s.nSlots == 4);
    CHECK(s.expectedPairs(pa, pb, 16) == 6);
}

static void macSet(uint8_t* m, uint8_t last) {
    m[0] = 0xAA; m[1] = 0xBB; m[2] = 0xCC; m[3] = 0xDD; m[4] = 0x00; m[5] = last;
}

static void testElection() {
    ClusterElect a, b, c;
    uint8_t ma[6], mb[6], mc[6];
    macSet(ma, 1); macSet(mb, 2); macSet(mc, 3);
    a.setSelf(0x0001, ma, 0, 0, 0);
    b.setSelf(0x0002, mb, 0, 0, 0);
    c.setSelf(0x0003, mc, 0, 0, 0);
    a.setListenUntil(4000);
    b.setListenUntil(4000);
    c.setListenUntil(4000);
    // during listen, no one is master yet
    a.tick(1000);
    CHECK(!a.isMaster());
    // after listen, alone: lowest MAC (a) becomes node 1 / master
    a.tick(5000);
    CHECK(a.isMaster() && a.selfNum() == 1 && a.selfJoinSeq() == 1);

    // b hears a (master) and does not take over
    Announce aa = a.self;
    aa.flags = a.self.flags;
    b.hear(aa, 5100);
    b.tick(5100);
    CHECK(!b.isMaster());
    CHECK(b.masterId() == 0x0001);
    // master assigns b
    uint32_t js = 0;
    uint8_t num = a.assignNext(0x0002, mb, &js);
    CHECK(num == 2 && js == 2);
    b.applyAssign(num, js);
    CHECK(b.selfNum() == 2 && b.selfJoinSeq() == 2);

    // MAC tie-break: two unassigned nodes, no joinSeq; after listen the lower MAC wins
    ClusterElect x, y;
    uint8_t mx[6], my[6];
    macSet(mx, 9); macSet(my, 8);  // y has lower MAC
    x.setSelf(0x1009, mx, 0, 0, 0);
    y.setSelf(0x1008, my, 0, 0, 0);
    x.setListenUntil(100);
    y.setListenUntil(100);
    Announce ay = y.self;
    x.hear(ay, 50);
    Announce ax = x.self;
    y.hear(ax, 50);
    x.tick(200);
    y.tick(200);
    CHECK(!x.isMaster());
    CHECK(y.isMaster());  // lower MAC

    // failover: master a disappears, b (joinSeq 2) becomes master
    ClusterElect f;
    uint8_t mf[6];
    macSet(mf, 2);
    f.setSelf(0x0002, mf, 2, 2, 0);
    f.setListenUntil(0);
    Announce master = {};
    master.used = true;
    master.id = 0x0001;
    macSet(master.mac, 1);
    master.nodeNum = 1;
    master.joinSeq = 1;
    master.flags = PF_BASE;
    f.hear(master, 1000);
    f.tick(1000);
    CHECK(!f.isMaster());
    // master silent for kElectFailMs
    f.tick(1000 + kElectFailMs + 10);
    CHECK(f.isMaster());
    printf("failover: b is master after a went silent\n");

    // original master returns and reclaims after kElectReclaimMs
    ClusterElect orig;
    uint8_t mo[6];
    macSet(mo, 1);
    orig.setSelf(0x0001, mo, 1, 1, 0);
    orig.setListenUntil(0);
    Announce fb = f.self;
    fb.flags = (uint8_t)(fb.flags | PF_BASE);
    orig.hear(fb, 20000);
    orig.tick(20000);
    // orig has lower joinSeq, so it should become (or already be) the best and take master
    // (self is best, so it becomes master immediately after listenUntil=0)
    CHECK(orig.isMaster());
    // f hears orig and yields after reclaim window
    Announce oc = orig.self;
    oc.flags = (uint8_t)(oc.flags | PF_BASE);
    f.hear(oc, 20000);
    f.tick(20000);
    f.tick(20000 + kElectReclaimMs);
    CHECK(!f.isMaster());
    CHECK(f.masterId() == 0x0001);
    printf("reclaim: original master took over again\n");
}

static void testAutoMetric() {
    // Auto square (4 live units incl. the base), taped 4 m sides: area and
    // perimeter must come out in metres, not stay blank.
    PerimMap m;
    m.reset(1);
    m.touchNode(10, 0, 1, 0, 1000);
    m.touchNode(20, 0, 1, 0, 1000);
    m.touchNode(30, 0, 1, 0, 1000);
    m.layout();
    CHECK(m.resolved() == SHAPE_SQUARE);
    CHECK(m.nSlots == 4);
    uint16_t ring[4];
    for (int s = 0; s < 4; s++) {
        ring[s] = m.occupant(s);
        CHECK(ring[s] != 0);
    }
    for (int s = 0; s < 4; s++)
        CHECK(m.setTapeLink(ring[s], ring[(s + 1) % 4], 4.0f));
    m.layout();
    CHECK(m.metricReady);
    CHECK(m.nSides == 4);
    for (int s = 0; s < 4; s++) {
        CHECK(m.sideTape[s]);
        CHECK(fabsf(m.sideM[s] - 4.0f) < 0.05f);
    }
    CHECK(m.perimM > 14.0f && m.perimM < 18.0f);
    CHECK(m.areaM2 > 12.0f && m.areaM2 < 20.0f);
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
    testShapes();
    testRingOrder();
    testAutoArrange();
    testAutoShapeAndCompleteGraph();
    testAutoMetric();
    testElection();
    if (fails) { printf("\n%d perimeter test(s) FAILED\n", fails); return 1; }
    printf("\nall perimeter tests passed\n");
    return 0;
}
