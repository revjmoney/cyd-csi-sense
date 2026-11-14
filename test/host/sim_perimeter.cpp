// SPDX-License-Identifier: GPL-3.0-or-later
// CYD-CSI-SENSE by JMSCNC, Copyright (C) 2026 Rev. J. Money / JMSCNC (jmscnc.com).
// Licensed GPL-3.0-or-later; keep this attribution (GPLv3 section 7(b), see NOTICE.md).
//
// SIMULATED perimeter: an 8-node ring (radius 15 m) plus the CYD base inside it, one walker
// crossing the ring, and one foreign unit with a different group key. Every unit runs the
// real src/common/perimeter.* code: authenticated beacons, auto-join neighbour tables,
// PerimLink scores, flooded summaries with TTL + de-dup, and the base PerimMap estimate.
// The radio and the CSI are fake: a link "sees" the walker as extra feature wobble that
// falls off with distance from the link line (Gaussian, ~1.2 m). Synthetic data only.
//
// usage: sim_perimeter [nodes=8] > tools/out/sim_perim.log
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "perimeter.h"

using namespace csi;
using namespace csi::perim;

static float frand() { return rand() / (float)RAND_MAX; }
static float gauss() {
    float u = frand() + 1e-7f, v = frand();
    return sqrtf(-2 * logf(u)) * cosf(6.2831853f * v);
}

struct Unit {
    uint8_t mac[6];
    uint16_t id;
    float x, y, range;
    bool base = false, foreign = false;
    GroupKey key;
    NeighborTable nt;
    PerimLink links[kMaxNbr];
    Dedupe dd;
    uint16_t bseq = 0, sseq = 0;
    uint32_t nextBeacon = 0, nextSummary = 0;
};

struct Pending { uint32_t at; int from; uint8_t buf[250]; size_t len; };
static Pending s_q[512];
static int s_qn = 0;
static Unit U[16];
static int NU = 0;
static PerimMap s_map;
static int s_baseIdx = 0;
static uint32_t s_relayed = 0, s_rejected = 0, s_toBase = 0, s_hopHist[kTtl + 2] = {};

static float wx, wy;
static bool walking = false;

static float distSeg(float px, float py, float ax, float ay, float bx, float by) {
    float vx = bx - ax, vy = by - ay, l2 = vx * vx + vy * vy;
    float t = l2 > 0 ? ((px - ax) * vx + (py - ay) * vy) / l2 : 0;
    t = t < 0 ? 0 : t > 1 ? 1 : t;
    float dx = ax + t * vx - px, dy = ay + t * vy - py;
    return sqrtf(dx * dx + dy * dy);
}

static bool inRange(int i, int j, float* dOut = nullptr) {
    float dx = U[i].x - U[j].x, dy = U[i].y - U[j].y, d = sqrtf(dx * dx + dy * dy);
    if (dOut) *dOut = d;
    float r = U[i].range < U[j].range ? U[i].range : U[j].range;
    return d <= r;
}

static void features(int tx, int rx, uint32_t ms, PacketFeatures& f) {
    float t = ms / 1000.0f;
    float d = distSeg(wx, wy, U[tx].x, U[tx].y, U[rx].x, U[rx].y);
    float A = walking ? 0.12f * expf(-(d / 1.2f) * (d / 1.2f)) : 0;
    uint32_t h = (U[tx].id * 2654435761u) ^ (U[rx].id * 40503u);
    for (int k = 0; k < kBands; k++) {
        float ph = ((h >> (k % 24)) & 255) / 40.0f;
        f.band[k] = 1.0f + 0.2f * sinf(h * 0.001f + k) + 0.012f * gauss() + A * sinf(6.2831853f * (0.7f + 0.11f * k) * t + ph);
        f.pd[k] = 0.3f * cosf(h * 0.002f + k) + 0.015f * gauss() + A * 0.8f * sinf(6.2831853f * (0.9f + 0.07f * k) * t + 2 * ph);
    }
}

static void broadcast(int from, const uint8_t* buf, size_t len, uint32_t now, bool beacon) {
    for (int j = 0; j < NU; j++) {
        if (j == from) continue;
        float d;
        if (!inRange(from, j, &d)) continue;
        float r = U[from].range < U[j].range ? U[from].range : U[j].range;
        float loss = 0.03f + 0.3f * powf(d / r, 6);  // more loss near the edge of range
        if (frand() < loss) continue;
        Unit& R = U[j];
        uint8_t type = openFrame(buf, len, R.key);
        if (!type) { s_rejected++; continue; }
        if (type == PT_BEACON) {
            PBeacon b;
            memcpy(&b, buf, sizeof(b));
            bool nw;
            float rssi = -40 - 25 * log10f(d + 1) + 2 * gauss();
            int slot = R.nt.upsert(U[from].mac, b, rssi, now, &nw);
            if (slot >= 0 && nw) R.links[slot].reset();
            if (slot >= 0 && beacon) {  // the same frame is the CSI probe
                PacketFeatures f;
                features(from, j, now, f);
                R.links[slot].push(f, rssi, now);
            }
            if (R.base) s_map.touchNode(b.h.src, b.vbatMv, b.hops, b.flags, now);
        } else {
            PSummaryHead h;
            memcpy(&h, buf, sizeof(h));
            if (h.orig == R.id || R.dd.seen(h.orig, h.seq)) continue;
            if (R.base) {
                s_map.ingest(h, (const PEntry*)(buf + sizeof(h)), now);
                s_toBase++;
                int hops = kTtl - h.ttl + 1;
                if (hops >= 0 && hops <= kTtl + 1) s_hopHist[hops]++;
            }
            if (shouldRelay(R.base, R.nt.hopsToBase(R.base), h.txHops, h.ttl) && s_qn < 512) {  // relay after jitter
                Pending& p = s_q[s_qn++];
                p.at = now + 5 + rand() % 20;
                p.from = j;
                p.len = len;
                memcpy(p.buf, buf, len);
                PSummaryHead* ph = (PSummaryHead*)p.buf;
                ph->ttl--;
                ph->h.src = R.id;
                ph->txHops = R.nt.hopsToBase(R.base);
                sealFrame(p.buf, len, R.key);
            }
        }
    }
}

int main(int argc, char** argv) {
    int nodes = argc > 1 ? atoi(argv[1]) : 8;
    if (nodes < 3) nodes = 3;
    if (nodes > 12) nodes = 12;
    srand(42);
    GroupKey camp = groupKeyFrom("jmscnc-demo-camp"), stranger = groupKeyFrom("not-our-group");
    // base (CYD, internal PCB antenna: shorter range) inside the ring, toward the bottom
    auto addUnit = [&](float x, float y, float range, bool base, bool foreign) {
        Unit& u = U[NU];
        uint8_t m[6] = {0x24, 0x6f, 0x28, (uint8_t)(0x10 + NU), (uint8_t)(0x40 + NU * 7), (uint8_t)(0x11 * (NU + 1))};
        memcpy(u.mac, m, 6);
        u.id = nodeIdFromMac(m);
        u.x = x; u.y = y; u.range = range; u.base = base; u.foreign = foreign;
        u.key = foreign ? stranger : camp;
        u.nextBeacon = rand() % 200;
        u.nextSummary = 500 + rand() % 500;
        return NU++;
    };
    s_baseIdx = addUnit(0, -9, 16, true, false);
    for (int i = 0; i < nodes; i++) {
        float a = 1.5707963f - 6.2831853f * i / nodes;  // node 0 at the top
        addUnit(15 * cosf(a), 15 * sinf(a), 25, false, false);
    }
    int foreignIdx = addUnit(-12, -14, 25, false, true);
    (void)foreignIdx;
    s_map.reset(U[s_baseIdx].id);
    auto toMap = [](float v) { return (int)((v + 20) * 25); };
    for (int i = 0; i < NU; i++) if (!U[i].foreign) {
        s_map.touchNode(U[i].id, 0, U[i].base ? 0 : 0xff, U[i].base ? PF_BASE : 0, 0);
        s_map.place(U[i].id, toMap(U[i].x), toMap(-U[i].y));  // as if placed by hand on the map
    }
    for (int i = 0; i < NU; i++)
        printf("N,%u,%.2f,%.2f,%d,%d\n", U[i].id, U[i].x, U[i].y, U[i].base ? 1 : 0, U[i].foreign ? 1 : 0);

    const float ax = -24, ay = 8, bx = 24, by = -2, speed = 1.2f;
    const uint32_t tWalk = 45000, tEnd = 110000;
    const float len = sqrtf((bx - ax) * (bx - ax) + (by - ay) * (by - ay));
    double errSum = 0;
    int errN = 0, insideN = 0, detectN = 0;
    for (uint32_t now = 0; now <= tEnd; now += 10) {
        float w = now >= tWalk ? (now - tWalk) / 1000.0f * speed : -1;
        walking = w >= 0 && w <= len;
        if (walking) { wx = ax + (bx - ax) * w / len; wy = ay + (by - ay) * w / len; }
        else { wx = 99; wy = 99; }
        for (int i = 0; i < NU; i++) {
            Unit& u = U[i];
            if (now >= u.nextBeacon) {
                u.nextBeacon = now + 200 + rand() % 7 - 3;  // 5 Hz
                PBeacon b = {};
                b.h = {kMagicP, kPVer, PT_BEACON, u.key.id, u.id};
                b.seq = ++u.bseq;
                b.flags = u.base ? PF_BASE : 0;
                b.hops = u.nt.hopsToBase(u.base);
                b.vbatMv = u.base ? 0 : (uint16_t)(3950 - i * 20);
                b.nNbr = (uint8_t)u.nt.count();
                b.hz = 5;
                sealFrame((uint8_t*)&b, sizeof(b), u.key);
                broadcast(i, (uint8_t*)&b, sizeof(b), now, true);
            }
            if (now >= u.nextSummary) {
                u.nextSummary = now + 500;
                uint32_t freed = u.nt.expire(now);
                for (int s = 0; s < kMaxNbr; s++) if (freed & (1u << s)) u.links[s].reset();
                uint8_t buf[250];
                PSummaryHead h = {};
                h.h = {kMagicP, kPVer, PT_SUMMARY, u.key.id, u.id};
                h.orig = u.id;
                h.seq = ++u.sseq;
                h.ttl = kTtl;
                h.hops = h.txHops = u.nt.hopsToBase(u.base);
                h.vbatMv = u.base ? 0 : (uint16_t)(3950 - i * 20);
                PEntry* e = (PEntry*)(buf + sizeof(h));
                for (int s = 0; s < kMaxNbr; s++) {
                    if (!u.nt.n[s].used) continue;
                    u.links[s].tick(now);
                    if (!u.links[s].calibrated() || !u.links[s].fresh(now)) continue;
                    e[h.n++] = {u.nt.n[s].id, qScore(u.links[s].score()), (int8_t)u.links[s].rssi()};
                }
                memcpy(buf, &h, sizeof(h));
                size_t L = summarySize(h.n);
                sealFrame(buf, L, u.key);
                if (u.base) s_map.ingest(h, e, now);
                u.dd.seen(h.orig, h.seq);
                broadcast(i, buf, L, now, false);
            }
        }
        for (int k = 0; k < s_qn;) {  // due relays
            if (now >= s_q[k].at) {
                Pending p = s_q[k];
                s_q[k] = s_q[--s_qn];
                s_relayed++;
                broadcast(p.from, p.buf, p.len, now, false);
            } else k++;
        }
        if (now % 500 == 0) {
            s_map.update(now);
            const ContactEst& c = s_map.contact;
            float ex = c.x / 25.0f - 20, ey = -(c.y / 25.0f - 20);
            bool inside = walking && sqrtf(wx * wx + wy * wy) < 16;
            if (inside) { insideN++; if (c.active) detectN++; }
            if (inside && c.active) {
                errSum += sqrtf((ex - wx) * (ex - wx) + (ey - wy) * (ey - wy));
                errN++;
            }
            printf("T,%.1f,%.2f,%.2f,%d,%d,%.2f,%.2f,%d,%.2f,%d\n", now / 1000.0f, walking ? wx : NAN, walking ? wy : NAN,
                   walking, c.active, c.active ? ex : NAN, c.active ? ey : NAN, c.trend, c.strength, c.nLinks);
        }
        if (now % 1000 == 0 && now >= 30000) {
            for (auto& l : s_map.links)
                if (l.used) printf("L,%.1f,%u,%u,%.2f\n", now / 1000.0f, l.a, l.b, l.score(now));
        }
    }
    printf("S,nodes_on_map,%d\nS,links_on_map,%d\nS,summaries_at_base,%u\nS,relayed_frames,%u\nS,rejected_foreign,%u\n",
           s_map.nodeCount(), s_map.linkCount(), s_toBase, s_relayed, s_rejected);
    for (int h = 1; h <= kTtl; h++) if (s_hopHist[h]) printf("S,hops_%d,%u\n", h, s_hopHist[h]);
    printf("S,detected_inside_pct,%.0f\nS,mean_error_m,%.2f\n", insideN ? 100.0 * detectN / insideN : 0, errN ? errSum / errN : 0);
    for (int i = 0; i < NU; i++) {
        int k = s_map.findNode(U[i].id);
        printf("S,node_%u_hops,%d\n", U[i].id, k >= 0 ? s_map.nodes[k].hops : -1);
    }
    return 0;
}
