// SPDX-License-Identifier: GPL-3.0-or-later
// CYD-CSI-SENSE by JMSCNC, Copyright (C) 2026 Rev. J. Money / JMSCNC (jmscnc.com).
// Licensed GPL-3.0-or-later; keep this attribution (GPLv3 section 7(b), see NOTICE.md).
// PERIMETER MODE core, see perimeter.h. SipHash-2-4 follows the reference description by
// Jean-Philippe Aumasson and Daniel J. Bernstein (public domain / CC0 reference code).
#include "perimeter.h"

#include <math.h>
#include <string.h>

namespace csi {
namespace perim {

// ---------------- SipHash-2-4 ----------------
static inline uint64_t rotl(uint64_t x, int b) { return (x << b) | (x >> (64 - b)); }
static inline uint64_t rd64(const uint8_t* p) {
    uint64_t v = 0;
    for (int i = 7; i >= 0; i--) v = (v << 8) | p[i];
    return v;
}
#define SIPROUND                                                       \
    do {                                                               \
        v0 += v1; v1 = rotl(v1, 13); v1 ^= v0; v0 = rotl(v0, 32);      \
        v2 += v3; v3 = rotl(v3, 16); v3 ^= v2;                         \
        v0 += v3; v3 = rotl(v3, 21); v3 ^= v0;                         \
        v2 += v1; v1 = rotl(v1, 17); v1 ^= v2; v2 = rotl(v2, 32);      \
    } while (0)

uint64_t siphash24(const uint8_t key[16], const uint8_t* m, size_t n) {
    uint64_t k0 = rd64(key), k1 = rd64(key + 8);
    uint64_t v0 = 0x736f6d6570736575ULL ^ k0, v1 = 0x646f72616e646f6dULL ^ k1;
    uint64_t v2 = 0x6c7967656e657261ULL ^ k0, v3 = 0x7465646279746573ULL ^ k1;
    size_t full = n & ~(size_t)7;
    for (size_t i = 0; i < full; i += 8) {
        uint64_t mi = rd64(m + i);
        v3 ^= mi;
        SIPROUND; SIPROUND;
        v0 ^= mi;
    }
    uint64_t b = (uint64_t)n << 56;
    for (size_t i = 0; i < (n & 7); i++) b |= (uint64_t)m[full + i] << (8 * i);
    v3 ^= b;
    SIPROUND; SIPROUND;
    v0 ^= b;
    v2 ^= 0xff;
    SIPROUND; SIPROUND; SIPROUND; SIPROUND;
    return v0 ^ v1 ^ v2 ^ v3;
}

GroupKey groupKeyFrom(const char* pass) {
    static const uint8_t salt0[16] = {'J', 'M', 'S', 'C', 'N', 'C', '-', 'P', 'E', 'R', 'I', 'M', '-', 'K', '0', 0};
    static const uint8_t salt1[16] = {'J', 'M', 'S', 'C', 'N', 'C', '-', 'P', 'E', 'R', 'I', 'M', '-', 'K', '1', 0};
    static const uint8_t salt2[16] = {'J', 'M', 'S', 'C', 'N', 'C', '-', 'P', 'E', 'R', 'I', 'M', '-', 'I', 'D', 0};
    GroupKey g;
    size_t n = pass ? strlen(pass) : 0;
    const uint8_t* p = (const uint8_t*)(pass ? pass : "");
    uint64_t a = siphash24(salt0, p, n), b = siphash24(salt1, p, n);
    // stretch a little so a short passphrase costs something to brute-force offline
    for (int i = 0; i < 1000; i++) {
        uint8_t t[16];
        memcpy(t, &a, 8);
        memcpy(t + 8, &b, 8);
        a = siphash24(salt0, t, 16);
        b = siphash24(salt1, t, 16);
    }
    memcpy(g.k, &a, 8);
    memcpy(g.k + 8, &b, 8);
    g.id = (uint32_t)siphash24(salt2, p, n);
    return g;
}

uint16_t nodeIdFromMac(const uint8_t* mac) {
    uint16_t id = (uint16_t)(mac[4] << 8 | mac[5]);
    if (id == 0 || id == 0xffff) id ^= (uint16_t)(mac[3] << 8 | mac[2]) | 1;
    return id;
}

void sealFrame(uint8_t* buf, size_t len, const GroupKey& g) {
    uint64_t t = siphash24(g.k, buf, len - 8);
    memcpy(buf + len - 8, &t, 8);
}

uint8_t openFrame(const uint8_t* buf, size_t len, const GroupKey& g) {
    if (len < sizeof(PHeader) + 8) return 0;
    PHeader h;
    memcpy(&h, buf, sizeof(h));
    if (h.magic != kMagicP || h.ver != kPVer || h.group != g.id) return 0;
    if (h.type == PT_BEACON) {
        if (len != sizeof(PBeacon)) return 0;
    } else if (h.type == PT_SUMMARY) {
        if (len < summarySize(0)) return 0;
        uint8_t n = buf[sizeof(PSummaryHead) - 1];
        if (n > kMaxEntries || len != summarySize(n)) return 0;
    } else {
        return 0;
    }
    uint64_t t = siphash24(g.k, buf, len - 8), r;
    memcpy(&r, buf + len - 8, 8);
    return t == r ? h.type : 0;
}

// ---------------- PerimLink ----------------
void PerimLink::reset() { *this = PerimLink(); }

void PerimLink::push(const PacketFeatures& f, float rssi, uint32_t nowMs) {
    float x[kLinkDims];
    memcpy(x, f.band, sizeof(f.band));
    memcpy(x + kBands, f.pd, sizeof(f.pd));
    hampel_.apply(x);
    pushFeat(x, rssi, nowMs);
}

void PerimLink::pushFeat(const float* x, float rssi, uint32_t nowMs) {
    if (!init_) {
        for (int i = 0; i < kLinkDims; i++) { mean_[i] = x[i]; var_[i] = 0; }
        init_ = true;
        firstMs_ = rateMs_ = nowMs;
        rssi_ = rssi;
    } else {
        float dt = (float)(nowMs - lastMs_);
        if (dt < 1) dt = 1;
        if (dt > 1000) dt = 1000;
        float a = 1.0f - expf(-dt / 1500.0f);  // ~1.5 s window, independent of packet rate
        for (int i = 0; i < kLinkDims; i++) {
            float d = x[i] - mean_[i];
            mean_[i] += a * d;
            var_[i] = (1.0f - a) * (var_[i] + a * d * d);
        }
        rssi_ += 0.1f * (rssi - rssi_);
    }
    lastMs_ = nowMs;
    packets_++;
}

void PerimLink::tick(uint32_t nowMs) {
    if (!fresh(nowMs)) { score_ = 0; rate_ = 0; return; }
    if (nowMs - rateMs_ >= 2000) {
        rate_ = (packets_ - ratePk_) * 1000.0f / (nowMs - rateMs_);
        ratePk_ = packets_;
        rateMs_ = nowMs;
    }
    float e = 0;
    for (int i = 0; i < kLinkDims; i++) e += var_[i];
    energy_ = e;
    float le = logf(e + 1e-9f);
    uint32_t age = nowMs - firstMs_;
    if (age < kWarmMs) { score_ = 0; return; }
    if (!calibrated_) {
        cal_.add(le);
        score_ = 0;
        if (age >= kWarmMs + kCalMs && cal_.n >= 10) {
            mu_ = (float)cal_.mean;
            sd_ = sqrtf((float)cal_.var());
            calibrated_ = true;
        }
        return;
    }
    float sd = sd_ < 0.15f ? 0.15f : sd_;
    score_ = expf(le - (mu_ + k * sd));  // 1.0 = threshold, 2.0 = twice the threshold energy
    // adaptive baseline: follow slow changes while quiet; if it stays "hot" for minutes
    // (wind, a fan, a parked car's engine), creep toward it so it can't latch forever
    float alpha = 0;
    if (score_ < 0.8f) { alpha = 0.01f; hotSinceMs_ = 0; }
    else if (score_ > 1.0f) {
        if (!hotSinceMs_) hotSinceMs_ = nowMs;
        if (nowMs - hotSinceMs_ > 120000) alpha = 0.002f;
    }
    if (alpha > 0) {
        float d = le - mu_;
        mu_ += alpha * d;
        float v = sd_ * sd_;
        v = (1 - alpha) * (v + alpha * d * d);
        sd_ = sqrtf(v);
    }
}

// ---------------- Dedupe ----------------
bool Dedupe::seen(uint16_t orig, uint16_t seq) {
    uint32_t k = (uint32_t)orig << 16 | seq;
    for (int i = 0; i < 64; i++) if (used_[i] && keys_[i] == k) return true;
    keys_[head_] = k;
    used_[head_] = true;
    head_ = (head_ + 1) & 63;
    return false;
}

// ---------------- NeighborTable ----------------
int NeighborTable::find(const uint8_t* mac) const {
    for (int i = 0; i < kMaxNbr; i++) if (n[i].used && !memcmp(n[i].mac, mac, 6)) return i;
    return -1;
}

int NeighborTable::upsert(const uint8_t* mac, const PBeacon& b, float rssi, uint32_t nowMs, bool* isNew) {
    int s = find(mac);
    if (isNew) *isNew = false;
    if (s < 0) {
        for (int i = 0; i < kMaxNbr && s < 0; i++) if (!n[i].used) s = i;
        if (s < 0) return -1;
        n[s] = Neighbor();
        n[s].used = true;
        memcpy(n[s].mac, mac, 6);
        n[s].rssi = rssi;
        if (isNew) *isNew = true;
    }
    Neighbor& x = n[s];
    x.id = b.h.src;
    x.flags = b.flags;
    x.hops = b.hops;
    x.vbat = b.vbatMv;
    x.rssi += 0.2f * (rssi - x.rssi);
    x.lastMs = nowMs;
    return s;
}

uint32_t NeighborTable::expire(uint32_t nowMs, uint32_t timeoutMs) {
    uint32_t freed = 0;
    for (int i = 0; i < kMaxNbr; i++)
        if (n[i].used && nowMs - n[i].lastMs > timeoutMs) { n[i].used = false; freed |= 1u << i; }
    return freed;
}

uint8_t NeighborTable::hopsToBase(bool isBase) const {
    if (isBase) return 0;
    int best = 0xff;
    for (int i = 0; i < kMaxNbr; i++)
        if (n[i].used && n[i].hops < 0xfe && n[i].hops + 1 < best) best = n[i].hops + 1;
    return (uint8_t)best;
}

int NeighborTable::count() const {
    int c = 0;
    for (int i = 0; i < kMaxNbr; i++) c += n[i].used;
    return c;
}

// ---------------- PerimMap ----------------
float MapLink::score(uint32_t nowMs) const {
    float s = 0;
    if (tAB && nowMs - tAB < 3500) s = sAB;
    if (tBA && nowMs - tBA < 3500 && sBA > s) s = sBA;
    return s;
}

void PerimMap::reset(uint16_t id) {
    *this = PerimMap();
    baseId = id;
    int i = ensureNode(id, 0);
    if (i >= 0) { nodes[i].hops = 0; nodes[i].flags = PF_BASE; }
}

int PerimMap::findNode(uint16_t id) const {
    for (int i = 0; i < kMaxNodes; i++) if (nodes[i].used && nodes[i].id == id) return i;
    return -1;
}

int PerimMap::ensureNode(uint16_t id, uint32_t nowMs) {
    int i = findNode(id);
    if (i >= 0) return i;
    int oldest = -1;
    for (int k = 0; k < kMaxNodes; k++) {
        if (!nodes[k].used) { i = k; break; }
        if (nodes[k].id != baseId && (oldest < 0 || nodes[k].lastMs < nodes[oldest].lastMs)) oldest = k;
    }
    if (i < 0) {  // full: recycle the longest-silent node (and its links)
        i = oldest;
        if (i < 0) return -1;
        for (auto& l : links) if (l.used && (l.a == nodes[i].id || l.b == nodes[i].id)) l.used = false;
    }
    nodes[i] = MapNode();
    nodes[i].used = true;
    nodes[i].id = id;
    nodes[i].lastMs = nowMs;
    layoutDirty = true;
    return i;
}

int PerimMap::ensureLink(uint16_t a, uint16_t b) {
    if (a > b) { uint16_t t = a; a = b; b = t; }
    int fr = -1;
    for (int i = 0; i < kMaxLinks; i++) {
        if (links[i].used && links[i].a == a && links[i].b == b) return i;
        if (!links[i].used && fr < 0) fr = i;
    }
    if (fr < 0) {  // recycle the stalest link
        uint32_t best = 0xffffffff;
        for (int i = 0; i < kMaxLinks; i++) {
            uint32_t t = links[i].tAB > links[i].tBA ? links[i].tAB : links[i].tBA;
            if (t < best) { best = t; fr = i; }
        }
    }
    links[fr] = MapLink();
    links[fr].used = true;
    links[fr].a = a;
    links[fr].b = b;
    layoutDirty = true;
    return fr;
}

void PerimMap::touchNode(uint16_t id, uint16_t vbat, uint8_t hops, uint8_t flags, uint32_t nowMs) {
    int i = ensureNode(id, nowMs);
    if (i < 0) return;
    nodes[i].lastMs = nowMs;
    nodes[i].vbat = vbat;
    nodes[i].hops = id == baseId ? 0 : hops;
    nodes[i].flags = flags | (id == baseId ? PF_BASE : 0);
}

void PerimMap::ingest(const PSummaryHead& h, const PEntry* e, uint32_t nowMs) {
    touchNode(h.orig, h.vbatMv, h.hops, h.flags, nowMs);
    for (int k = 0; k < h.n && k < kMaxEntries; k++) {
        uint16_t peer = e[k].peer;
        if (peer == h.orig) continue;
        int pn = ensureNode(peer, nowMs);
        if (pn < 0) continue;
        int li = ensureLink(h.orig, peer);
        MapLink& L = links[li];
        float s = dqScore(e[k].score);
        // the origin measured the peer's beacons: direction peer -> orig
        if (peer == L.a) { L.sAB = s; L.tAB = nowMs; }
        else { L.sBA = s; L.tBA = nowMs; }
        L.rssi = e[k].rssi;
    }
}

void PerimMap::place(uint16_t id, int x, int y) {
    int i = findNode(id);
    if (i < 0) return;
    nodes[i].x = (int16_t)(x < 0 ? 0 : x > kMapSize ? kMapSize : x);
    nodes[i].y = (int16_t)(y < 0 ? 0 : y > kMapSize ? kMapSize : y);
    nodes[i].placed = true;
}

void PerimMap::unplaceAll() {
    for (auto& n : nodes) n.placed = false;
    layoutDirty = true;
}

int PerimMap::nodeCount() const {
    int c = 0;
    for (auto& n : nodes) c += n.used;
    return c;
}
int PerimMap::linkCount() const {
    int c = 0;
    for (auto& l : links) c += l.used;
    return c;
}

// Ring layout: the base in the middle, the others around a circle in "chain" order (walk to
// the strongest unvisited neighbour), which usually matches a physical ring of nodes.
void PerimMap::layout() {
    layoutDirty = false;
    int order[kMaxNodes], n = 0;
    bool done[kMaxNodes] = {};
    int bi = findNode(baseId);
    if (bi >= 0) done[bi] = true;
    int cur = -1;
    for (;;) {
        int next = -1, bestR = -1000;
        if (cur >= 0) {
            for (auto& l : links) {
                if (!l.used) continue;
                int o = -1;
                if (l.a == nodes[cur].id) o = findNode(l.b);
                else if (l.b == nodes[cur].id) o = findNode(l.a);
                if (o >= 0 && !done[o] && l.rssi > bestR) { bestR = l.rssi; next = o; }
            }
        }
        if (next < 0) {  // start / jump: lowest unvisited id
            for (int i = 0; i < kMaxNodes; i++)
                if (nodes[i].used && !done[i] && (next < 0 || nodes[i].id < nodes[next].id)) next = i;
        }
        if (next < 0) break;
        done[next] = true;
        order[n++] = next;
        cur = next;
    }
    const float c = kMapSize / 2.0f, r = kMapSize * 0.40f;
    if (bi >= 0 && !nodes[bi].placed) { nodes[bi].x = (int16_t)c; nodes[bi].y = (int16_t)c; }
    for (int k = 0; k < n; k++) {
        MapNode& m = nodes[order[k]];
        if (m.placed) continue;
        float a = -1.5707963f + 6.2831853f * k / (n ? n : 1);
        m.x = (int16_t)(c + r * cosf(a));
        m.y = (int16_t)(c + r * sinf(a));
    }
}

static bool segCross(float ax, float ay, float bx, float by, float cx, float cy, float dx, float dy, float& px, float& py) {
    float rx = bx - ax, ry = by - ay, sx = dx - cx, sy = dy - cy;
    float den = rx * sy - ry * sx;
    if (fabsf(den) < 1e-6f) return false;
    float t = ((cx - ax) * sy - (cy - ay) * sx) / den;
    float u = ((cx - ax) * ry - (cy - ay) * rx) / den;
    if (t <= 0.02f || t >= 0.98f || u <= 0.02f || u >= 0.98f) return false;
    px = ax + t * rx;
    py = ay + t * ry;
    return true;
}

void PerimMap::update(uint32_t nowMs) {
    if (layoutDirty) layout();
    struct D { float ax, ay, bx, by, w; uint16_t a, b; };
    D d[kMaxLinks];
    int nd = 0;
    float best = 0;
    contact.linkA = contact.linkB = 0;
    for (auto& l : links) {
        if (!l.used) continue;
        float s = l.score(nowMs);
        if (s > best) { best = s; contact.linkA = l.a; contact.linkB = l.b; }
        if (s <= 1.0f) continue;
        int ia = findNode(l.a), ib = findNode(l.b);
        if (ia < 0 || ib < 0) continue;
        float w = (s > 6 ? 6 : s) - 1.0f;
        d[nd++] = {(float)nodes[ia].x, (float)nodes[ia].y, (float)nodes[ib].x, (float)nodes[ib].y, w, l.a, l.b};
    }
    contact.strength = best;
    contact.nLinks = nd;
    if (nd > 0) {
        // crossings of disturbed links (not sharing a node) are the best evidence
        float sx = 0, sy = 0, sw = 0;
        for (int i = 0; i < nd; i++)
            for (int j = i + 1; j < nd; j++) {
                if (d[i].a == d[j].a || d[i].a == d[j].b || d[i].b == d[j].a || d[i].b == d[j].b) continue;
                float px, py;
                if (segCross(d[i].ax, d[i].ay, d[i].bx, d[i].by, d[j].ax, d[j].ay, d[j].bx, d[j].by, px, py)) {
                    float w = sqrtf(d[i].w * d[j].w);
                    sx += w * px; sy += w * py; sw += w;
                }
            }
        if (sw <= 0) {  // otherwise: weighted centroid of the disturbed link midpoints
            for (int i = 0; i < nd; i++) {
                sx += d[i].w * 0.5f * (d[i].ax + d[i].bx);
                sy += d[i].w * 0.5f * (d[i].ay + d[i].by);
                sw += d[i].w;
            }
        }
        float ex = sx / sw, ey = sy / sw;
        if (!contact.active) {
            contact.active = true;
            contact.sinceMs = nowMs;
            contact.x = ex;
            contact.y = ey;
            trailN = 0;
        } else {
            contact.x += 0.5f * (ex - contact.x);
            contact.y += 0.5f * (ey - contact.y);
        }
        lastActiveMs_ = nowMs;
        if (trailN == kTrailMax) {
            memmove(trailX, trailX + 1, sizeof(float) * (kTrailMax - 1));
            memmove(trailY, trailY + 1, sizeof(float) * (kTrailMax - 1));
            trailN--;
        }
        trailX[trailN] = contact.x;
        trailY[trailN] = contact.y;
        trailN++;
    } else if (contact.active && nowMs - lastActiveMs_ > 5000) {
        contact.active = false;
    }
    // trend: is the estimate moving toward the base on the map? (map geometry, not range)
    contact.trend = 0;
    int bi = findNode(baseId);
    if (contact.active && trailN >= 6 && bi >= 0) {
        int k = trailN - 6;
        float vx = trailX[trailN - 1] - trailX[k], vy = trailY[trailN - 1] - trailY[k];
        float bx = nodes[bi].x - contact.x, by = nodes[bi].y - contact.y;
        float bl = sqrtf(bx * bx + by * by) + 1e-3f;
        float toward = (vx * bx + vy * by) / bl;  // map units over ~5 updates
        if (toward > 25) contact.trend = 1;
        else if (toward < -25) contact.trend = -1;
    }
}

}  // namespace perim
}  // namespace csi
