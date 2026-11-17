// SPDX-License-Identifier: GPL-3.0-or-later
// CYD-CSI-SENSE by JMSCNC, Copyright (C) 2026 Rev. J. Money / JMSCNC (jmscnc.com).
// Licensed GPL-3.0-or-later; keep this attribution (GPLv3 section 7(b), see NOTICE.md).
// Host tests for the Nov 2026 architecture-audit fixes: capacity caps sized from kMaxLinks
// (tunes, wizard pairs, replay geometry) with explicit overflow counts, JSON escaping for
// the dashboard, helper rate checks, the MapMorph display glide, the split-out field-map
// helpers (trip edges, wizard pairs) and learnThreshold living in the map core.
// Run: test/host/run.sh
#include <math.h>
#include <initializer_list>
#include <stdio.h>
#include <string.h>

#include "field.h"
#include "field_map.h"
#include "json_esc.h"
#include "map_morph.h"
#include "perim_geom.h"
#include "perimeter.h"
#include "perim_node.h"  // Public node API must compile on the host without Arduino/ESP-NOW.
#include "settings.h"
#include "../../src/cyd/field_base.h"  // ReplayGeom only (no Arduino in this header)

using namespace csi;
using namespace csi::perim;
static int fails = 0;
#define CHECK(c) do { if (!(c)) { printf("FAIL %s:%d  %s\n", __FILE__, __LINE__, #c); fails++; } } while (0)

// ---- caps ----
static_assert(kMaxTunes == kMaxLinks, "one tune per map link");
static_assert(sizeof(app::ReplayGeom::links) / sizeof(app::ReplayGeom::links[0]) == kMaxLinks, "replay keeps every link");

static void testTuneCap() {
    PerimMap m;
    m.reset(1);
    int ok = 0;
    for (int a = 2; a < 40 && ok < kMaxTunes + 20; a++)
        for (int b = a + 1; b < 40 && ok < kMaxTunes + 20; b++, ok++) m.setTune((uint16_t)a, (uint16_t)b, 1.f, 2.f, 0);
    CHECK(m.nTunes == kMaxTunes);       // was 48
    CHECK(m.tunesDropped == 20);        // overflow counted, not silent
    CHECK(m.setTune(2, 3, 2.f, 3.f, -1));  // updating an existing pair still works when full
    CHECK(m.findTune(3, 2) && m.findTune(3, 2)->thr20 == 60);
    m.clearTunes();
    CHECK(m.nTunes == 0 && m.tunesDropped == 0);
    printf("caps: %d tunes kept (was 48), overflow counted\n", kMaxTunes);
}

// 24 live nodes on a circle: 276 possible pairs, more than kMaxLinks
static void fullYard(PerimMap& m) {
    m.reset(1);
    m.setShape(SHAPE_CIRCLE, 23);
    for (int i = 0; i < 23; i++) m.touchNode((uint16_t)(100 + i), 3700, 1, 0, 1000, (uint8_t)(i + 2), (uint32_t)(i + 2));
    m.touchNode(1, 0, 0, PF_BASE, 1000, 1, 1);
    m.layout();
    for (int i = 0; i < 24; i++) {
        PSummaryHead h = {};
        h.orig = i == 0 ? 1 : (uint16_t)(99 + i);
        PEntry e[kMaxEntries];
        int ne = 0;
        for (int k = 1; k <= kMaxEntries && ne < kMaxEntries; k++) {
            int j = (i + k) % 24;
            e[ne++] = {j == 0 ? (uint16_t)1 : (uint16_t)(99 + j), qScore(0.2f), -60};
        }
        h.n = (uint8_t)ne;
        m.ingest(h, e, 1000);
    }
}

static void testWizardPairs() {
    PerimMap m;
    fullYard(m);
    CHECK(m.linkCount() == kMaxLinks);
    static uint16_t a[kMaxLinks], b[kMaxLinks];
    static uint8_t na[kMaxLinks], nb[kMaxLinks];
    int dropped = -1;
    int n = field::wizardPairs(m, a, b, na, nb, kMaxLinks, &dropped);
    const int bigDropped = dropped;
    CHECK(n == kMaxLinks);  // was capped at 66, silently
    CHECK(dropped > 0);     // the rest is counted
    int bad = 0, dup = 0;
    for (int i = 0; i < n; i++) {
        if (!a[i] || !b[i] || a[i] == b[i]) bad++;
        if (na[i] && nb[i] && na[i] > nb[i]) bad++;  // A = the lower node number
        for (int j = 0; j < i; j++)
            if ((a[i] == a[j] && b[i] == b[j]) || (a[i] == b[j] && b[i] == a[j])) dup++;
    }
    CHECK(bad == 0 && dup == 0);
    for (int i = 1; i < n; i++) {  // sorted by (lower num, higher num)
        int k0 = (na[i - 1] ? na[i - 1] : 200) * 256 + (nb[i - 1] ? nb[i - 1] : 200);
        int k1 = (na[i] ? na[i] : 200) * 256 + (nb[i] ? nb[i] : 200);
        CHECK(k0 <= k1);
        if (k0 > k1) break;
    }
    // small yard: nothing dropped, every link listed
    PerimMap s;
    s.reset(1);
    s.touchNode(10, 0, 1, 0, 1000, 2, 2);
    s.touchNode(11, 0, 1, 0, 1000, 3, 3);
    s.layout();
    PSummaryHead h = {};
    h.orig = 10;
    h.n = 1;
    PEntry e = {11, qScore(0.2f), -60};
    s.ingest(h, &e, 1000);
    n = field::wizardPairs(s, a, b, na, nb, kMaxLinks, &dropped);
    CHECK(dropped == 0);
    CHECK(n >= 1);
    printf("wizard: %d pairs of a 24-node yard listed, %d counted as overflow (was 66, silent)\n", kMaxLinks, bigDropped);
}

static void testTripEdges() {
    PerimMap m;
    m.reset(1);
    for (int i = 0; i < 6; i++) {
        m.links[i].used = true;
        m.links[i].a = 1;
        m.links[i].b = (uint16_t)(10 + i);
        m.links[i].eff = 1.0f + i * 0.1f;
    }
    field::TripEdges te;
    field::TripScan t;
    te.scan(m, t);
    CHECK(!t.anyEdge && !t.anyTrip && t.nEdges == 0);
    for (int i = 0; i < 6; i++) m.links[i].trip = true;
    te.scan(m, t);
    CHECK(t.anyEdge && t.anyTrip && t.nEdges == 6);
    CHECK(t.edges[0] == 0 && t.edges[3] == 3);  // first 4 kept, slot order
    CHECK(t.edgeA == 1 && t.edgeB == 15);       // strongest new trip
    te.scan(m, t);
    CHECK(!t.anyEdge && t.anyTrip);              // held, no new edge
    m.links[2].b = 99;                           // slot recycled for another pair while tripped
    te.scan(m, t);
    CHECK(t.anyEdge && t.nEdges == 1 && t.edges[0] == 2);
    printf("trip edges: rising edges, hold, recycled slot ok\n");
}

static void testJsonEscape() {
    char o[64];
    jsonEscape(o, sizeof(o), "Kitchen");
    CHECK(!strcmp(o, "Kitchen"));
    jsonEscape(o, sizeof(o), "a\"b\\c");
    CHECK(!strcmp(o, "a\\\"b\\\\c"));
    jsonEscape(o, sizeof(o), "x\ny\tz\r\x01");
    CHECK(!strcmp(o, "x\\ny\\tz\\r\\u0001"));
    jsonEscape(o, sizeof(o), "caf\xc3\xa9");  // UTF-8 passes through
    CHECK(!strcmp(o, "caf\xc3\xa9"));
    char s[5];  // room for 4 chars
    size_t n = jsonEscape(s, sizeof(s), "ab\"cd");  // never split an escape
    CHECK(n == 4 && !strcmp(s, "ab\\\""));
    n = jsonEscape(s, sizeof(s), "abc\"");
    CHECK(n == 3 && !strcmp(s, "abc"));
    jsonEscape(o, sizeof(o), nullptr);
    CHECK(o[0] == 0);
    CHECK(jsonEscCap(12) == 73);  // kZoneNameLen 12 -> 73 B worst case
    printf("json: zone names / wizard messages escaped\n");
}

static void testRates() {
    CHECK(!txHzValid(0) && !txHzValid(9) && txHzValid(10) && txHzValid(200) && !txHzValid(201) && !txHzValid(65535));
    CHECK(!pingHzValid(0) && pingHzValid(10) && pingHzValid(100) && !pingHzValid(101) && !pingHzValid(-5));
    printf("helper rates: tx 10..200, ping 10..100\n");
}

static void testLearnThresholdHome() {
    // same function, now in perim (map core); field re-exports it
    CHECK(perim::learnThreshold(2.0f, 1.f) == field::learnThreshold(2.0f, 1.f));
    CHECK(fabsf(perim::learnThreshold(2.0f, 1.f) - 2.6f) < 1e-4f);
    CHECK(perim::learnThreshold(0.1f, 0.f) == 1.0f);
    CHECK(perim::learnThreshold(50.f, 1.f) == 12.0f);
}

static void testMorph() {
    PerimMap m;
    MapMorph d;
    d.attach(m);
    m.reset(1);
    CHECK(m.moveFn != nullptr);  // survives reset
    m.touchNode(10, 0, 1, 0, 0);
    m.place(10, 100, 100);       // manual: snap
    int i = m.findNode(10);
    CHECK(d.x(m, i) == 100 && d.y(m, i) == 100);
    m.unplaceAll();
    m.setShape(SHAPE_LINE);
    m.layout();                  // layout move: glide requested, not started
    int16_t tx = m.nodes[i].x, ty = m.nodes[i].y;
    CHECK(tx != 100 || ty != 100);
    CHECK(d.x(m, i) == 100);     // still shown at the old spot until the next tick
    d.tick(m, 10000);            // tick stamps the glide start
    CHECK(d.x(m, i) == 100 && d.y(m, i) == 100);
    d.tick(m, 10500);            // halfway
    CHECK(d.x(m, i) == (int16_t)(100 + (tx - 100) * 0.5f + 0.5f));
    d.tick(m, 11000);            // done
    CHECK(d.x(m, i) == tx && d.y(m, i) == ty);
    // a copy without the observer never touches d
    PerimMap c = m;
    c.moveFn = nullptr;
    c.place(10, 900, 900);
    CHECK(d.x(m, i) == tx);
    printf("morph: snap on place, 1 s glide stamped at the tick, copies detached\n");
}

// Relayed identity advertisements let all nodes in A--B--C choose the same master.
static void testMeshElection() {
    for (bool fresh : {false, true}) {
        ClusterElect e[3];
        Dedupe seen[3];
        const GroupKey key = groupKeyFrom("host-mesh-test");
        uint8_t mac[3][6] = {{0,0,0,0,0,1},{0,0,0,0,0,2},{0,0,0,0,0,3}};
        e[0].setSelf(1, mac[0], 1, 1, 0);
        e[1].setSelf(2, mac[1], fresh ? 2 : 3, fresh ? 2 : 3, 0);
        e[2].setSelf(3, mac[2], fresh ? 0 : 2, fresh ? 0 : 2, 0);
        for (auto& n : e) n.setListenUntil(4000);
        for (uint32_t t = 1000; t <= 20000; t += 1000) {
            for (int src = 0; src < 3; src++) {
                PAnnounce a = {};
                a.h = {kMagicP, kPVer, PT_ANNOUNCE, key.id, (uint16_t)(src+1)};
                a.seq = (uint16_t)(t / 1000);
                a.ttl = kTtl;
                memcpy(a.mac, mac[src], 6);
                a.nodeNum = e[src].selfNum();
                a.joinSeq = e[src].selfJoinSeq();
                a.flags = e[src].self.flags;
                // Two radio hops, retaining origin, identity and sequence.
                for (int dst = 0; dst < 3; dst++) {
                    if (dst == src) continue;
                    PAnnounce wire = a;
                    if (dst-src == 2 || src-dst == 2) wire.ttl--;
                    sealFrame((uint8_t*)&wire, sizeof(wire), key);
                    CHECK(openFrame((uint8_t*)&wire, sizeof(wire), key) == PT_ANNOUNCE);
                    CHECK(!seen[dst].seen(wire.h.src, wire.seq));
                    CHECK(seen[dst].seen(wire.h.src, wire.seq));
                    Announce peer = e[src].self;
                    e[dst].hear(peer, t);
                }
            }
            for (auto& n : e) n.tick(t);
            // The elected master can address a remote, unnumbered peer through relays.
            for (int master=0; master<3; master++) if (e[master].isMaster())
                for (int dst=0; dst<3; dst++) if (dst!=master && !e[dst].selfJoinSeq()) {
                    uint32_t js=0;
                    uint8_t num=e[master].assignNext((uint16_t)(dst+1), mac[dst], &js);
                    PCtrl c = {};
                    c.h={kMagicP,kPVer,PT_CTRL,key.id,(uint16_t)(master+1)};
                    c.seq=(uint16_t)t; c.ttl=kTtl-1; c.cmd=PC_ASSIGN;
                    c.target=(uint16_t)(dst+1); c.nodeNum=num; c.joinSeq=js;
                    sealFrame((uint8_t*)&c,sizeof(c),key);
                    CHECK(openFrame((uint8_t*)&c,sizeof(c),key)==PT_CTRL);
                    e[dst].applyAssign(c.nodeNum,c.joinSeq);
                }
        }
        CHECK(e[0].isMaster() && !e[1].isMaster() && !e[2].isMaster());
        CHECK(e[2].selfNum() != 0 && e[2].masterId() == 1);
    }
    printf("mesh: relayed identities converge; remote assignments authenticated\n");
}

static void testCredentialValidation() {
    Credentials c={};
    strcpy(c.apPass,"csisense");strcpy(c.group,"change-me-jmscnc");
    CHECK(credentialsProblem(c)==nullptr);
    strcpy(c.wifiPass,"short"); CHECK(credentialsProblem(c)!=nullptr);
    strcpy(c.wifiPass,"12345678"); CHECK(credentialsProblem(c)==nullptr);
    memset(c.wifiSsid,'x',sizeof(c.wifiSsid)); CHECK(credentialsProblem(c)!=nullptr);
    c.wifiSsid[32]=0; CHECK(credentialsProblem(c)==nullptr);
    memset(c.group,'x',sizeof(c.group)); CHECK(credentialsProblem(c)!=nullptr);
    c.group[64]=0; CHECK(credentialsProblem(c)==nullptr);
    c.apPass[0]=0; CHECK(credentialsProblem(c)!=nullptr);
    printf("credentials: defaults, limits, unterminated inputs and required passphrases checked\n");
}

int main() {
    testCredentialValidation();
    testMeshElection();
    testTuneCap();
    testWizardPairs();
    testTripEdges();
    testJsonEscape();
    testRates();
    testLearnThresholdHome();
    testMorph();
    if (fails) { printf("\n%d audit-fix test(s) FAILED\n", fails); return 1; }
    printf("all audit-fix tests passed\n");
    return 0;
}
