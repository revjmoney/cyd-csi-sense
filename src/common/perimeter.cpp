// SPDX-License-Identifier: GPL-3.0-or-later
// CYD-CSI-SENSE by JMSCNC, Copyright (C) 2026 Rev. J. Money / JMSCNC (jmscnc.com).
// Licensed GPL-3.0-or-later; keep this attribution (GPLv3 section 7(b), see NOTICE.md).
// PERIMETER MODE core, see perimeter.h. SipHash-2-4 follows the reference description by
// Jean-Philippe Aumasson and Daniel J. Bernstein (public domain / CC0 reference code).
#include "perimeter.h"
#include <new>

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
    } else if (h.type == PT_ANNOUNCE) {
        if (len != sizeof(PAnnounce)) return 0;
    } else if (h.type == PT_CTRL) {
        if (len != sizeof(PCtrl)) return 0;
    } else if (h.type == PT_STATE) {
        if (len != sizeof(PState)) return 0;
    } else if (h.type == PT_HEALTH) {
        if (len != sizeof(PHealth)) return 0;
    } else if (h.type == PT_LAYOUT) {
        if (len < sizeof(PLayoutHead) + 8) return 0;
        PLayoutHead lh;
        memcpy(&lh, buf, sizeof(lh));
        if (lh.n > kMaxNodes || len != layoutSize(lh.n)) return 0;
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
    x.nodeNum = b.nodeNum;
    x.joinSeq = b.joinSeq;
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
    MoveFn fn = moveFn;
    void* ctx = moveCtx;
    this->~PerimMap();
    new (this) PerimMap;
    moveFn = fn;
    moveCtx = ctx;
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
    if (const TuneRec* t = findTune(a, b)) {
        links[fr].sens = t->sens20 / 20.f;
        links[fr].thr = t->thr20 / 20.f;
        links[fr].clearMs = t->clearMs;
    }
    layoutDirty = true;
    return fr;
}

void PerimMap::touchNode(uint16_t id, uint16_t vbat, uint8_t hops, uint8_t flags, uint32_t nowMs,
                        uint8_t nodeNum, uint32_t joinSeq) {
    int i = ensureNode(id, nowMs);
    if (i < 0) return;
    nodes[i].lastMs = nowMs;
    if (nowMs) {
        nodes[i].heard = true;
        nodes[i].lost = false;
    }
    nodes[i].vbat = vbat;
    nodes[i].hops = id == baseId ? 0 : hops;
    nodes[i].flags = flags | (id == baseId ? PF_BASE : 0);
    if (nodeNum) nodes[i].nodeNum = nodeNum;
    if (joinSeq) nodes[i].joinSeq = joinSeq;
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
    int16_t nx = (int16_t)(x < 0 ? 0 : x > kMapSize ? kMapSize : x);
    int16_t ny = (int16_t)(y < 0 ? 0 : y > kMapSize ? kMapSize : y);
    if (moveFn) moveFn(moveCtx, *this, i, nx, ny, true);
    nodes[i].x = nx;
    nodes[i].y = ny;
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


int PerimMap::slotCount() const {
    if (shape == SHAPE_AUTO) {
        int n = nSlots > 0 ? (int)nSlots : liveCount();
        return n < 2 ? 2 : n;
    }
    return shapeSlotCount(shape, circleN);
}
int PerimMap::needCount() const { return shapeNeedCount(shape, circleN); }
int PerimMap::readyCount() const {
    int c = 0;
    for (auto& n : nodes) if (n.used && n.id != baseId) c++;
    return c;
}
int PerimMap::liveCount() const {
    int c = 0;
    for (auto& n : nodes) if (n.used) c++;
    return c;
}
bool PerimMap::waiting() const {
    if (shape == SHAPE_AUTO) return liveCount() < 2;
    return readyCount() < needCount();
}

void PerimMap::setShape(LayoutShape s, int n) {
    if (s >= SHAPE_COUNT) s = SHAPE_CIRCLE;
    shape = s;
    if (n > 0) {
        int v = n < 3 ? 3 : n > kMaxNodes - 1 ? kMaxNodes - 1 : n;
        circleN = (uint8_t)v;
    }
    int ns = slotCount();
    for (auto& node : nodes)
        if (node.slotLocked && (node.slot < 0 || node.slot >= ns)) {
            node.slotLocked = false;
            node.slot = -1;
        }
    layoutDirty = true;
}

void PerimMap::assignSlot(uint16_t id, int slot) {
    int i = ensureNode(id, 0);
    if (i < 0) return;
    int ns = slotCount();
    if (slot < 0) {
        nodes[i].slotLocked = false;
        nodes[i].slot = -1;
        layoutDirty = true;
        return;
    }
    if (slot >= ns) slot = ns - 1;
    for (auto& n : nodes)
        if (n.used && n.slotLocked && n.slot == slot && n.id != id) {
            n.slotLocked = false;
            n.slot = -1;
        }
    nodes[i].slot = (int8_t)slot;
    nodes[i].slotLocked = true;
    nodes[i].placed = false;
    layoutDirty = true;
}

void PerimMap::clearSlots() {
    for (auto& n : nodes) {
        n.placed = false;
        n.slotLocked = false;
        n.slot = -1;
    }
    layoutDirty = true;
}

uint16_t PerimMap::occupant(int slot) const {
    for (auto& n : nodes)
        if (n.used && n.slot == slot) return n.id;
    return 0;
}

int PerimMap::expectedPairs(uint16_t* a, uint16_t* b, int max) const {
    uint8_t sa[kMaxLinks], sb[kMaxLinks];
    int nArg = nSlots > 0 ? (int)nSlots : (shape == SHAPE_AUTO ? liveCount() : (int)circleN);
    LayoutShape s = (shape == SHAPE_AUTO) ? SHAPE_AUTO : shape;
    int n = shapeExpectedPairs(s, nArg, sa, sb, kMaxLinks);
    int o = 0;
    for (int i = 0; i < n && o < max; i++) {
        a[o] = occupant(sa[i]);
        b[o] = occupant(sb[i]);
        o++;
    }
    return o;
}

// New logical map position. Manual freeform (placed) and manual slot-locked nodes are
// left where they are by the caller. The 1 s on-screen glide is MapMorph (map_morph.h),
// told about every move through the map's MoveFn.
static void setLogical(PerimMap& pm, MapNode& n, int16_t x, int16_t y) {
    if (n.placed) return;
    if (pm.moveFn) pm.moveFn(pm.moveCtx, pm, (int)(&n - pm.nodes), x, y, false);
    n.x = x;
    n.y = y;
}

// Shape slots. Explicit shapes keep the base in the middle unless it has a
// manual slot or freeform position. Auto places every live node, including the
// base, as a vertex of the count-derived polygon. Unlocked nodes are
// auto-arranged in RSSI ring order (fallback: id/MAC order). Positions from
// auto-arrange are approximate; applyMetricLayout may then fit RSSI/tape MDS.
void PerimMap::layout() {
    layoutDirty = false;
    const bool autoMode = (shape == SHAPE_AUTO);
    int locked = 0, autos = 0, live = 0;
    int autoIdx[kMaxNodes];
    uint16_t autoIds[kMaxNodes];
    for (int i = 0; i < kMaxNodes; i++) {
        if (!nodes[i].used) continue;
        live++;
        if (nodes[i].slotLocked) locked++;
        else if (nodes[i].placed) continue;
        else if (!autoMode && nodes[i].id == baseId) continue;
        else {
            autoIdx[autos] = i;
            autoIds[autos] = nodes[i].id;
            autos++;
        }
    }
    resolvedShape_ = resolvedShape(shape, live);
    int want = autoMode ? (live < 2 ? 2 : live) : shapeNeedCount(shape, circleN);
    int ns = want;
    if (!autoMode && shape == SHAPE_CIRCLE && (locked + autos) > ns) ns = locked + autos;
    if (ns < 1) ns = want;
    if (ns > kMaxNodes) ns = kMaxNodes;
    nSlots = (uint8_t)ns;
    LayoutShape draw = autoMode ? resolvedShape_ : shape;
    for (int s = 0; s < ns; s++) shapeSlotXY(draw, ns, s, &slotX[s], &slotY[s]);

    int bi = findNode(baseId);
    if (!autoMode) {
        if (bi >= 0 && nodes[bi].slotLocked && nodes[bi].slot >= 0 && nodes[bi].slot < ns) {
            if (!nodes[bi].placed) setLogical(*this, nodes[bi], slotX[nodes[bi].slot], slotY[nodes[bi].slot]);
        } else if (bi >= 0 && !nodes[bi].placed) {
            setLogical(*this, nodes[bi], (int16_t)(kMapSize / 2), (int16_t)(kMapSize / 2));
            nodes[bi].slot = -1;
        }
    }

    bool taken[kMaxNodes] = {};
    for (auto& n : nodes) {
        if (!n.used) continue;
        if (n.slotLocked && n.slot >= 0 && n.slot < ns) {
            taken[n.slot] = true;
            if (!n.placed) setLogical(*this, n, slotX[n.slot], slotY[n.slot]);
        } else if (n.slotLocked) {
            n.slotLocked = false;
            n.slot = -1;
        }
    }
    if (autos > 0) {
        int8_t rssi[kMaxNodes * kMaxNodes];
        for (int i = 0; i < autos * autos; i++) rssi[i] = -100;
        for (int i = 0; i < autos; i++) rssi[i * autos + i] = 0;
        for (auto& l : links) {
            if (!l.used) continue;
            int ia = -1, ib = -1;
            for (int k = 0; k < autos; k++) {
                if (autoIds[k] == l.a) ia = k;
                if (autoIds[k] == l.b) ib = k;
            }
            if (ia < 0 || ib < 0) continue;
            rssi[ia * autos + ib] = l.rssi;
            rssi[ib * autos + ia] = l.rssi;
        }
        uint16_t order[kMaxNodes];
        ringOrderFromRssi(autoIds, rssi, autos, order);

        int nextSlot = 0;
        for (int k = 0; k < autos; k++) {
            while (nextSlot < ns && taken[nextSlot]) nextSlot++;
            if (nextSlot >= ns) break;
            int idx = -1;
            for (int i = 0; i < autos; i++)
                if (autoIds[i] == order[k]) { idx = autoIdx[i]; break; }
            if (idx < 0) continue;
            MapNode& m = nodes[idx];
            m.slot = (int8_t)nextSlot;
            if (!m.placed) setLogical(*this, m, slotX[nextSlot], slotY[nextSlot]);
            taken[nextSlot] = true;
            nextSlot++;
        }
    }
    applyMetricLayout();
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
    // NODE LOST: heard earlier, silent now. A lost node is never shown as CLEAR.
    for (auto& n : nodes) {
        if (!n.used || n.id == baseId || !n.heard) continue;
        bool silent = nowMs - n.lastMs > kLostMs;
        if (silent && !n.lost) { n.lost = true; n.lostSinceMs = nowMs; }
    }
    // Per-link tuning: effective score, trip with time-to-clear, learn window peaks.
    bool learn = learning(nowMs);
    for (auto& l : links) {
        if (!l.used) continue;
        float raw = l.score(nowMs);
        float thr = l.thr < 0.05f ? 1.f : l.thr;
        l.eff = raw * l.sens / thr;
        if (l.eff > 1.0f) {
            if (!l.trip) l.tripSinceMs = nowMs;
            l.trip = true;
            l.overMs = nowMs;
        } else if (l.trip && nowMs - l.overMs >= l.clearMs) {
            l.trip = false;
        }
        if (learn) {
            bool fresh = (l.tAB && nowMs - l.tAB < 3500) || (l.tBA && nowMs - l.tBA < 3500);
            if (fresh) {
                l.learnSeen = true;
                if (raw > l.learnPeak) l.learnPeak = raw;
            }
        }
    }
    if (learnUntilMs && !learn && !learnDone) {
        learnedLinks = 0;
        for (auto& l : links) {
            if (!l.used || !l.learnSeen) continue;
            float t = learnThreshold(l.learnPeak, l.sens);
            setTune(l.a, l.b, l.sens, t, -1);
            learnedLinks++;
        }
        learnDone = true;
        learnUntilMs = 0;
    }
    auto& d = contactScratch_;
    int nd = 0;
    float best = 0;
    contact.linkA = contact.linkB = 0;
    for (auto& l : links) {
        if (!l.used) continue;
        float s = l.eff;
        if (s > best) { best = s; contact.linkA = l.a; contact.linkB = l.b; }
        if (!l.trip) continue;
        int ia = findNode(l.a), ib = findNode(l.b);
        if (ia < 0 || ib < 0) continue;
        float w = (s > 6 ? 6 : s) - 1.0f;
        if (w < 0.05f) w = 0.05f;  // held by time-to-clear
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
    tickGrid(nowMs);
}

void PerimMap::calibrate(float dMeters, float rssiAtD) {
    if (dMeters < 0.1f) dMeters = 0.1f;
    if (dMeters > 200.f) dMeters = 200.f;
    range.d0M = dMeters;
    range.rssi0 = rssiAtD;
    range.calibrated = true;
    layoutDirty = true;
}

bool PerimMap::setTapeLink(uint16_t a, uint16_t b, float meters) {
    bool ok = setTape(tapes, &nTapes, kMaxTapes, a, b, meters);
    if (ok) layoutDirty = true;
    return ok;
}

void PerimMap::clearTapeLink(uint16_t a, uint16_t b) {
    clearTape(tapes, &nTapes, a, b);
    layoutDirty = true;
}

void PerimMap::setGrid(GridKind k, uint8_t nDiv, uint8_t nWedge, uint8_t nRing) {
    grid.kind = k;
    if (nDiv) grid.nDiv = nDiv;
    if (nWedge) grid.nWedge = nWedge;
    if (nRing) grid.nRing = nRing;
    nCells = 0;
}

bool PerimMap::setTune(uint16_t a, uint16_t b, float sens, float thr, int clearMs) {
    if (a == b) return false;
    if (a > b) { uint16_t t = a; a = b; b = t; }
    if (sens < 0.25f) sens = 0.25f;
    if (sens > 4.f) sens = 4.f;
    if (thr < 1.f) thr = 1.f;
    if (thr > 12.f) thr = 12.f;
    int i = 0;
    for (; i < nTunes; i++) if (tunes[i].a == a && tunes[i].b == b) break;
    if (i == nTunes) {
        if (nTunes >= kMaxTunes) {
            if (tunesDropped < 0xffff) tunesDropped++;
            return false;
        }
        nTunes++;
        tunes[i] = TuneRec();
        tunes[i].a = a;
        tunes[i].b = b;
    }
    tunes[i].sens20 = (uint8_t)(sens * 20.f + 0.5f);
    tunes[i].thr20 = (uint8_t)(thr * 20.f + 0.5f);
    if (clearMs >= 0) tunes[i].clearMs = (uint16_t)(clearMs > 30000 ? 30000 : clearMs);
    for (auto& l : links) {
        if (!l.used || l.a != a || l.b != b) continue;
        l.sens = tunes[i].sens20 / 20.f;
        l.thr = tunes[i].thr20 / 20.f;
        l.clearMs = tunes[i].clearMs;
    }
    return true;
}

const TuneRec* PerimMap::findTune(uint16_t a, uint16_t b) const {
    if (a > b) { uint16_t t = a; a = b; b = t; }
    for (int i = 0; i < nTunes; i++) if (tunes[i].a == a && tunes[i].b == b) return &tunes[i];
    return nullptr;
}

void PerimMap::clearTunes() {
    nTunes = 0;
    tunesDropped = 0;
    for (auto& l : links) { l.sens = 1.f; l.thr = 1.f; l.clearMs = 0; }
}

void PerimMap::learnBegin(uint32_t nowMs, uint32_t durMs) {
    if (durMs < 5000) durMs = 5000;
    if (durMs > 600000) durMs = 600000;
    learnStartMs = nowMs;
    learnUntilMs = nowMs + durMs;
    if (!learnUntilMs) learnUntilMs = 1;
    learnDone = false;
    learnedLinks = 0;
    for (auto& l : links) { l.learnPeak = 0; l.learnSeen = false; }
}

void PerimMap::health(const PHealth& h, uint32_t nowMs) {
    int i0 = findNode(h.orig);
    uint8_t hops = i0 >= 0 ? nodes[i0].hops : 0xff;
    touchNode(h.orig, h.vbatMv, hops, h.flags, nowMs);
    int i = findNode(h.orig);
    if (i < 0) return;
    MapNode& n = nodes[i];
    n.hasHealth = true;
    n.upS = h.upS;
    n.upAtMs = nowMs;
    n.rssiBest = h.rssiBest;
    n.outPin = h.outPin;
    n.outKind = h.outKind;
    n.nNbr = h.nNbr;
}

int PerimMap::lostCount() const {
    int k = 0;
    for (auto& n : nodes) if (n.used && n.lost) k++;
    return k;
}

int PerimMap::bestRssiOf(uint16_t id) const {
    int best = 0;
    for (auto& l : links) {
        if (!l.used || (l.a != id && l.b != id) || l.rssi <= -100) continue;
        if (best == 0 || l.rssi > best) best = l.rssi;
    }
    return best;
}

static bool haveLinkOrTape(const PerimMap& m, uint16_t a, uint16_t b, int8_t* rssiOut) {
    if (findTape(m.tapes, m.nTapes, a, b) >= 0) {
        if (rssiOut) *rssiOut = -100;
        return true;
    }
    if (a > b) { uint16_t t = a; a = b; b = t; }
    for (int i = 0; i < kMaxLinks; i++) {
        const MapLink& l = m.links[i];
        if (l.used && l.a == a && l.b == b) {
            if (rssiOut) *rssiOut = l.rssi;
            return true;
        }
    }
    return false;
}

// ---------------- metric layout (RSSI / tape distances -> metres, sides, area) ----------------
// applyMetricLayout runs these steps in order. MetricFit carries the working state between
// them; every step keeps the arithmetic (and its order) of the original single function.
namespace {
struct MetricFit {
    int usedIdx[kMaxNodes];
    int nUsed = 0;
    float metX[kMaxNodes] = {}, metY[kMaxNodes] = {};  // MDS metres, by node index
    bool hasMet[kMaxNodes] = {};
    bool usedMds = false;
    int ring[kMaxNodes];  // boundary ring (node indices) in slot order
    int nr = 0;
    float sumSide = 0;
    int nSideGot = 0;
};
}  // namespace

static void metricClear(PerimMap& m) {
    m.metricReady = false;
    m.metricCalibrated = m.range.calibrated;
    m.areaM2 = 0;
    m.perimM = 0;
    m.nSides = 0;
    for (int i = 0; i < kMaxNodes; i++) {
        m.sideM[i] = 0;
        m.sideUnc[i] = 0;
        m.sideTape[i] = false;
        m.sideA[i] = 0;
        m.sideB[i] = 0;
    }
}

// Pairwise distances (tape, else RSSI estimate) between the first kMdsMax used nodes.
// Returns how many pairs have one; *anyTape if any came from a tape.
static int metricDistances(const PerimMap& m, const int* mid, int nm, float* dist, bool* anyTape) {
    for (int i = 0; i < nm * nm; i++) dist[i] = 0;
    int nDist = 0;
    *anyTape = false;
    for (int i = 0; i < nm; i++)
        for (int j = i + 1; j < nm; j++) {
            int8_t rssi = -100;
            uint16_t ia = m.nodes[mid[i]].id, ib = m.nodes[mid[j]].id;
            if (!haveLinkOrTape(m, ia, ib, &rssi)) continue;
            LinkRange lr = linkRange(ia, ib, (float)rssi, m.range, m.tapes, m.nTapes);
            if (!lr.valid || lr.meters <= 0) continue;
            dist[i * nm + j] = dist[j * nm + i] = lr.meters;
            nDist++;
            if (lr.tape) *anyTape = true;
        }
    return nDist;
}

// MDS frame anchors: origin = node 1, else the base, else the lowest id; direction = node 2,
// else the first other node.
static void mdsAnchors(const PerimMap& m, const int* mid, int nm, int* origin, int* dir) {
    int foundNum1 = -1, foundBase = -1, foundLow = 0;
    uint16_t bestId = 0xffff;
    for (int i = 0; i < nm; i++) {
        const MapNode& n = m.nodes[mid[i]];
        if (n.nodeNum == 1) foundNum1 = i;
        if (n.id == m.baseId) foundBase = i;
        if (n.id < bestId) { bestId = n.id; foundLow = i; }
    }
    *origin = foundNum1 >= 0 ? foundNum1 : (foundBase >= 0 ? foundBase : foundLow);
    *dir = nm > 1 ? 1 : 0;
    for (int i = 0; i < nm; i++)
        if (i != *origin) { *dir = i; break; }
    for (int i = 0; i < nm; i++)
        if (i != *origin && m.nodes[mid[i]].nodeNum == 2) { *dir = i; break; }
}

// Distances -> MDS -> aligned metres (needs a spanning number of distances).
static void metricMds(PerimMap& m, MetricFit& f) {
    int mid[kMdsMax], nm = 0;
    for (int k = 0; k < f.nUsed && nm < kMdsMax; k++) mid[nm++] = f.usedIdx[k];
    float dist[kMdsMax * kMdsMax];
    bool anyTape = false;
    int nDist = metricDistances(m, mid, nm, dist, &anyTape);
    if (anyTape) m.metricCalibrated = true;
    if (nm < 2 || nDist < nm - 1) return;
    float mx[kMdsMax], my[kMdsMax];
    if (!mdsLayout(dist, nm, mx, my)) return;
    int origin = 0, dir = 0;
    mdsAnchors(m, mid, nm, &origin, &dir);
    alignLayout(mx, my, nm, origin, dir, m.layoutBearingDeg);
    for (int i = 0; i < nm; i++) {
        f.metX[mid[i]] = mx[i];
        f.metY[mid[i]] = my[i];
        f.hasMet[mid[i]] = true;
    }
    f.usedMds = true;
    m.metricReady = true;
}

// Boundary ring in slot order (Auto includes the base; explicit shapes do not).
static void metricRing(const PerimMap& m, MetricFit& f) {
    f.nr = 0;
    for (int s = 0; s < m.nSlots && f.nr < kMaxNodes; s++) {
        uint16_t id = m.occupant(s);
        if (!id) continue;
        int i = m.findNode(id);
        if (i < 0) continue;
        if (m.shape != SHAPE_AUTO && id == m.baseId) continue;
        f.ring[f.nr++] = i;
    }
}

// One ring side: tape / RSSI estimate if the pair is heard, else the MDS distance.
static void metricSide(PerimMap& m, MetricFit& f, int k, int ia, int ib) {
    m.sideA[k] = m.nodes[ia].id;
    m.sideB[k] = m.nodes[ib].id;
    int8_t rssi = -100;
    if (haveLinkOrTape(m, m.nodes[ia].id, m.nodes[ib].id, &rssi)) {
        LinkRange lr = linkRange(m.nodes[ia].id, m.nodes[ib].id, (float)rssi, m.range, m.tapes, m.nTapes);
        if (lr.valid) {
            m.sideM[k] = lr.meters;
            m.sideUnc[k] = lr.uncert;
            m.sideTape[k] = lr.tape;
            if (lr.tape) m.metricCalibrated = true;
            f.sumSide += lr.meters;
            f.nSideGot++;
            return;
        }
    }
    if (f.hasMet[ia] && f.hasMet[ib]) {
        float dx = f.metX[ia] - f.metX[ib], dy = f.metY[ia] - f.metY[ib];
        m.sideM[k] = sqrtf(dx * dx + dy * dy);
        m.sideUnc[k] = rangeAbsUncert(m.sideM[k], m.range);
        f.sumSide += m.sideM[k];
        f.nSideGot++;
    }
}

static void metricSides(PerimMap& m, MetricFit& f) {
    const int nr = f.nr;
    m.nSides = (nr <= 1) ? 0 : (nr == 2 ? 1 : nr);
    f.sumSide = 0;
    f.nSideGot = 0;
    for (int k = 0; k < m.nSides; k++) metricSide(m, f, k, f.ring[k], f.ring[nr == 2 ? 1 : (k + 1) % nr]);
}

// Area / perimeter: MDS polygon, else the sum of sides, else a regular polygon of the mean side.
static void metricAreaPerim(PerimMap& m, const MetricFit& f) {
    const int nr = f.nr;
    if (nr >= 3 && f.usedMds) {
        float rx[kMaxNodes], ry[kMaxNodes];
        int ok = 0;
        for (int k = 0; k < nr; k++) {
            if (!f.hasMet[f.ring[k]]) { ok = 0; break; }
            rx[ok] = f.metX[f.ring[k]];
            ry[ok] = f.metY[f.ring[k]];
            ok++;
        }
        if (ok == nr) {
            m.areaM2 = shoelaceArea(rx, ry, nr);
            m.perimM = polygonPerimeter(rx, ry, nr);
        }
    }
    if (m.perimM <= 0 && f.nSideGot > 0) {
        m.perimM = 0;
        for (int k = 0; k < m.nSides; k++) m.perimM += m.sideM[k];
    }
    // Regular-polygon estimate from the mean ring side. Used when MDS was not
    // available, and also when MDS collapsed to a near-zero area (a 4-cycle
    // of equal sides with no diagonals is under-constrained).
    if (nr >= 3 && f.nSideGot == m.nSides && f.nSideGot > 0) {
        float mean = f.sumSide / f.nSideGot;
        float ringP = mean * (float)nr;
        float apothem = mean / (2.f * tanf(kPi / (float)nr));
        float regularA = 0.5f * ringP * apothem;
        if (m.perimM <= 0) m.perimM = ringP;
        if (m.areaM2 < regularA * 0.25f) m.areaM2 = regularA;
    }
    if (nr == 2 && f.nSideGot >= 1) {
        m.areaM2 = 0;
        m.perimM = m.sideM[0];
    }
    if (f.nSideGot > 0 || f.usedMds) m.metricReady = true;
}

// Layout origin for metre coordinates: node 1, else the base, else the lowest id.
static int metricOrigin(const PerimMap& m, const MetricFit& f) {
    int origI = -1;
    uint16_t bestId = 0xffff;
    int foundNum1 = -1, foundBase = -1;
    for (int k = 0; k < f.nUsed; k++) {
        int i = f.usedIdx[k];
        if (m.nodes[i].nodeNum == 1) foundNum1 = i;
        if (m.nodes[i].id == m.baseId) foundBase = i;
        if (m.nodes[i].id < bestId) { bestId = m.nodes[i].id; origI = i; }
    }
    if (foundNum1 >= 0) origI = foundNum1;
    else if (foundBase >= 0) origI = foundBase;
    return origI;
}

static void clearMetricFlags(PerimMap& m, const MetricFit& f) {
    for (int k = 0; k < f.nUsed; k++) m.nodes[f.usedIdx[k]].hasMetric = false;
}

// No MDS: metres per map unit from the estimated sides vs their on-map length (0 = none).
static float sideScale(const PerimMap& m) {
    float sumPx = 0;
    int nPx = 0;
    for (int k = 0; k < m.nSides; k++) {
        int ia = m.findNode(m.sideA[k]), ib = m.findNode(m.sideB[k]);
        if (ia < 0 || ib < 0 || m.sideM[k] <= 0) continue;
        float px = (float)(m.nodes[ia].x - m.nodes[ib].x);
        float py = (float)(m.nodes[ia].y - m.nodes[ib].y);
        float plen = sqrtf(px * px + py * py);
        if (plen < 1.f) continue;
        sumPx += m.sideM[k] / plen;
        nPx++;
    }
    return nPx > 0 ? (sumPx / nPx) : 0;
}

// Metre coordinates relative to the layout origin (node 1 / base / lowest id).
static void metricNodeCoords(PerimMap& m, const MetricFit& f) {
    int origI = metricOrigin(m, f);
    if (f.usedMds) {
        for (int k = 0; k < f.nUsed; k++) {
            int i = f.usedIdx[k];
            if (!f.hasMet[i]) { m.nodes[i].hasMetric = false; continue; }
            float ox = origI >= 0 && f.hasMet[origI] ? f.metX[origI] : 0;
            float oy = origI >= 0 && f.hasMet[origI] ? f.metY[origI] : 0;
            m.nodes[i].xm = f.metX[i] - ox;
            m.nodes[i].ym = f.metY[i] - oy;
            m.nodes[i].hasMetric = true;
        }
        return;
    }
    if (f.nSideGot <= 0 || origI < 0) { clearMetricFlags(m, f); return; }
    float sc = sideScale(m);
    if (sc <= 0) { clearMetricFlags(m, f); return; }
    float ox = (float)m.nodes[origI].x, oy = (float)m.nodes[origI].y;
    for (int k = 0; k < f.nUsed; k++) {
        int i = f.usedIdx[k];
        m.nodes[i].xm = ((float)m.nodes[i].x - ox) * sc;
        m.nodes[i].ym = ((float)m.nodes[i].y - oy) * sc;
        m.nodes[i].hasMetric = true;
    }
}

// Auto: fit MDS metres into the map for unlocked, unplaced nodes. Manual
// slots and freeform positions stay put. Explicit shapes keep the base-at-
// centre slot layout so existing arrangements remain stable.
static void metricFitAuto(PerimMap& m, const MetricFit& f) {
    if (m.shape != SHAPE_AUTO || !f.usedMds) return;
    float cx = 0, cy = 0;
    int c = 0;
    for (int k = 0; k < f.nUsed; k++) {
        int i = f.usedIdx[k];
        if (!f.hasMet[i]) continue;
        cx += f.metX[i];
        cy += f.metY[i];
        c++;
    }
    if (c > 0) { cx /= c; cy /= c; }
    float rmax = 0.01f;
    for (int k = 0; k < f.nUsed; k++) {
        int i = f.usedIdx[k];
        if (!f.hasMet[i]) continue;
        float dx = f.metX[i] - cx, dy = f.metY[i] - cy;
        float r = sqrtf(dx * dx + dy * dy);
        if (r > rmax) rmax = r;
    }
    float sc = (kMapSize * 0.40f) / rmax;
    for (int k = 0; k < f.nUsed; k++) {
        int i = f.usedIdx[k];
        if (!f.hasMet[i] || m.nodes[i].placed || m.nodes[i].slotLocked) continue;
        int xx = (int)(kMapSize / 2.f + (f.metX[i] - cx) * sc + 0.5f);
        int yy = (int)(kMapSize / 2.f + (f.metY[i] - cy) * sc + 0.5f);
        if (xx < 0) xx = 0;
        if (yy < 0) yy = 0;
        if (xx > kMapSize) xx = kMapSize;
        if (yy > kMapSize) yy = kMapSize;
        setLogical(m, m.nodes[i], (int16_t)xx, (int16_t)yy);
    }
    // When MDS is unavailable, Auto keeps the regular-polygon slot positions
    // (already assigned). Mean estimated sides still feed area / perimeter above.
}

void PerimMap::applyMetricLayout() {
    metricClear(*this);
    MetricFit f;
    for (int i = 0; i < kMaxNodes; i++)
        if (nodes[i].used) f.usedIdx[f.nUsed++] = i;
    if (f.nUsed < 2) return;
    metricMds(*this, f);
    metricRing(*this, f);
    metricSides(*this, f);
    metricAreaPerim(*this, f);
    metricNodeCoords(*this, f);
    metricFitAuto(*this, f);
}

void PerimMap::tickGrid(uint32_t nowMs) {
    float minX = 1e9f, minY = 1e9f, maxX = -1e9f, maxY = -1e9f;
    float cx = 0, cy = 0;
    int n = 0;
    for (auto& nd : nodes) {
        if (!nd.used) continue;
        float x = (float)nd.x, y = (float)nd.y;
        if (x < minX) minX = x;
        if (y < minY) minY = y;
        if (x > maxX) maxX = x;
        if (y > maxY) maxY = y;
        cx += x;
        cy += y;
        n++;
    }
    if (n < 2) {
        nCells = 0;
        lastGridMs_ = nowMs;
        return;
    }
    cx /= n;
    cy /= n;
    if (maxX - minX < 8) { minX = cx - 4; maxX = cx + 4; }
    if (maxY - minY < 8) { minY = cy - 4; maxY = cy + 4; }
    float padX = 0.05f * (maxX - minX) + 2.f;
    float padY = 0.05f * (maxY - minY) + 2.f;
    grid.minX = minX - padX;
    grid.maxX = maxX + padX;
    grid.minY = minY - padY;
    grid.maxY = maxY + padY;
    grid.cx = cx;
    grid.cy = cy;

    // Preserve previous scores across a rebuild of the same cell count/kind so
    // decay and state transitions stay continuous.
    GridCell prev[kMaxGridCells];
    int nPrev = nCells;
    for (int i = 0; i < nPrev && i < kMaxGridCells; i++) prev[i] = cells[i];
    gridInitCells(grid, cells, kMaxGridCells);
    nCells = gridCellCount(grid);
    if (nPrev == nCells) {
        for (int i = 0; i < nCells; i++) {
            cells[i].scoreMove = prev[i].scoreMove;
            cells[i].scoreOcc = prev[i].scoreOcc;
            cells[i].state = prev[i].state;
        }
    }

    for (auto& l : links) {
        if (!l.used) continue;
        int ia = findNode(l.a), ib = findNode(l.b);
        if (ia < 0 || ib < 0) continue;
        float s = l.eff;  // tuned (raw when untuned)
        float motionW = 0, occW = 0;
        if (s > 1.0f) motionW = (s > 7.f ? 6.f : s - 1.0f);
        else if (s >= 0.35f) occW = s;  // mid-band presence / breathing stand-in
        if (motionW <= 0 && occW <= 0) continue;
        int crossed[kMaxGridCells];
        int nc = gridCellsOnSegment(grid, (float)nodes[ia].x, (float)nodes[ia].y,
                                    (float)nodes[ib].x, (float)nodes[ib].y,
                                    crossed, kMaxGridCells);
        if (nc > 0) gridAddLink(cells, nCells, crossed, nc, motionW, occW);
    }

    uint32_t dt = (lastGridMs_ == 0 || nowMs < lastGridMs_) ? 0 : (nowMs - lastGridMs_);
    lastGridMs_ = nowMs;
    // Always classify, even on the first tick (dt=0 means no decay). Thresholds
    // are below the geom-unit-test defaults so a single tripped link that is
    // split across a typical 6x6 / pie grid still lights MOVEMENT.
    gridTick(cells, nCells, dt, 0.12f, 0.08f);
}

// ---------------- layout shapes ----------------
const char* shapeName(LayoutShape s) {
    static const char* k[] = {"triangle", "square", "circle", "octagon", "auto",
                              "line", "pentagon", "hexagon", "heptagon"};
    return s < SHAPE_COUNT ? k[s] : "circle";
}
LayoutShape shapeFromName(const char* s) {
    if (!s || !*s) return SHAPE_CIRCLE;
    if (!strcmp(s, "auto")) return SHAPE_AUTO;
    if (!strcmp(s, "triangle") || !strcmp(s, "tri")) return SHAPE_TRIANGLE;
    if (!strcmp(s, "square") || !strcmp(s, "sq")) return SHAPE_SQUARE;
    if (!strcmp(s, "octagon") || !strcmp(s, "oct")) return SHAPE_OCTAGON;
    if (!strcmp(s, "circle") || !strcmp(s, "ring")) return SHAPE_CIRCLE;
    if (!strcmp(s, "line")) return SHAPE_LINE;
    if (!strcmp(s, "pentagon") || !strcmp(s, "pent")) return SHAPE_PENTAGON;
    if (!strcmp(s, "hexagon") || !strcmp(s, "hex")) return SHAPE_HEXAGON;
    if (!strcmp(s, "heptagon") || !strcmp(s, "hept")) return SHAPE_HEPTAGON;
    return SHAPE_CIRCLE;
}
LayoutShape autoShapeForCount(int nLive) {
    if (nLive <= 2) return SHAPE_LINE;
    if (nLive == 3) return SHAPE_TRIANGLE;
    if (nLive == 4) return SHAPE_SQUARE;
    if (nLive == 5) return SHAPE_PENTAGON;
    if (nLive == 6) return SHAPE_HEXAGON;
    if (nLive == 7) return SHAPE_HEPTAGON;
    if (nLive == 8) return SHAPE_OCTAGON;
    return SHAPE_CIRCLE;
}
LayoutShape resolvedShape(LayoutShape s, int nLive) {
    return s == SHAPE_AUTO ? autoShapeForCount(nLive) : s;
}
static int clampCircleN(int n) { return n < 3 ? 3 : n > kMaxNodes - 1 ? kMaxNodes - 1 : n; }
int shapeSlotCount(LayoutShape s, int circleN) {
    switch (s) {
        case SHAPE_LINE: return 2;
        case SHAPE_TRIANGLE: return 3;
        case SHAPE_SQUARE: return 4;
        case SHAPE_PENTAGON: return 5;
        case SHAPE_HEXAGON: return 6;
        case SHAPE_HEPTAGON: return 7;
        case SHAPE_OCTAGON: return 8;
        case SHAPE_AUTO: return circleN < 2 ? 2 : (circleN > kMaxNodes ? kMaxNodes : circleN);
        default: return clampCircleN(circleN);
    }
}
int shapeNeedCount(LayoutShape s, int circleN) {
    if (s == SHAPE_AUTO) return 2;
    return shapeSlotCount(s, circleN);
}

void shapeSlotXY(LayoutShape s, int circleN, int slot, int16_t* x, int16_t* y) {
    const float c = kMapSize / 2.0f, r = kMapSize * 0.40f;
    const float pi = 3.14159265f;
    int n = shapeSlotCount(s, circleN);
    if (n < 1) n = 1;
    if (slot < 0) slot = 0;
    slot %= n;
    int xx, yy;
    if (s == SHAPE_LINE || n == 2) {
        xx = (int)(c + (slot == 0 ? -r : r) + 0.5f);
        yy = (int)(c + 0.5f);
    } else {
        float ang;
        if (s == SHAPE_SQUARE) {
            // axis-aligned square, vertices on the same ring, top-left first, clockwise (y down)
            ang = -0.75f * pi + 0.5f * pi * slot;  // -135, -45, 45, 135 deg
        } else if (s == SHAPE_OCTAGON) {
            // flat-top octagon, first vertex at -90+22.5 deg
            ang = -0.5f * pi + 0.125f * pi + (2 * pi * slot / 8.0f);
        } else {
            // regular n-gon: first slot at the top, even spacing
            ang = -0.5f * pi + 2 * pi * slot / (float)n;
        }
        xx = (int)(c + r * cosf(ang) + 0.5f);
        yy = (int)(c + r * sinf(ang) + 0.5f);
    }
    if (xx < 0) xx = 0;
    if (yy < 0) yy = 0;
    if (xx > kMapSize) xx = kMapSize;
    if (yy > kMapSize) yy = kMapSize;
    if (x) *x = (int16_t)xx;
    if (y) *y = (int16_t)yy;
}

int shapeExpectedPairs(LayoutShape s, int circleN, uint8_t* a, uint8_t* b, int max) {
    // Complete graph: every slot pair is a tripwire (edges + interior chords / centre-lines).
    int n = shapeSlotCount(s, circleN);
    int o = 0;
    auto add = [&](int i, int j) {
        if (o >= max) return;
        if (i > j) { int t = i; i = j; j = t; }
        for (int k = 0; k < o; k++) if (a[k] == i && b[k] == j) return;
        a[o] = (uint8_t)i;
        b[o] = (uint8_t)j;
        o++;
    };
    for (int i = 0; i < n; i++)
        for (int j = i + 1; j < n; j++) add(i, j);
    return o;
}

// ---------------- RSSI ring order ----------------
int ringOrderFromRssi(const uint16_t* ids, const int8_t* rssi, int n, uint16_t* order) {
    if (n <= 0) return 0;
    if (n == 1) { order[0] = ids[0]; return 1; }
    // If every off-diagonal is the missing-link floor, fall back to id (MAC) order.
    bool any = false;
    for (int i = 0; i < n && !any; i++)
        for (int j = 0; j < n; j++)
            if (i != j && rssi[i * n + j] > -100) any = true;
    if (!any) {
        int ix[kMaxNodes];
        for (int i = 0; i < n; i++) ix[i] = i;
        for (int i = 0; i < n; i++)
            for (int j = i + 1; j < n; j++)
                if (ids[ix[j]] < ids[ix[i]]) { int t = ix[i]; ix[i] = ix[j]; ix[j] = t; }
        for (int i = 0; i < n; i++) order[i] = ids[ix[i]];
        return n;
    }
    // Try each start; greedy nearest-neighbour tour; pick the one with the best
    // closing-sum of RSSI (including the edge back to start).
    int bestStart = 0, bestScore = -1000000;
    uint16_t best[kMaxNodes];
    for (int start = 0; start < n; start++) {
        bool used[kMaxNodes] = {};
        int tour[kMaxNodes];
        tour[0] = start;
        used[start] = true;
        int score = 0;
        for (int step = 1; step < n; step++) {
            int cur = tour[step - 1], nxt = -1, br = -1000;
            for (int j = 0; j < n; j++)
                if (!used[j] && rssi[cur * n + j] > br) { br = rssi[cur * n + j]; nxt = j; }
            if (nxt < 0) {  // jump to lowest remaining id
                for (int j = 0; j < n; j++)
                    if (!used[j] && (nxt < 0 || ids[j] < ids[nxt])) nxt = j;
                br = -100;
            }
            tour[step] = nxt;
            used[nxt] = true;
            score += br;
        }
        score += rssi[tour[n - 1] * n + tour[0]];
        if (score > bestScore || (score == bestScore && ids[start] < ids[bestStart])) {
            bestScore = score;
            bestStart = start;
            for (int i = 0; i < n; i++) best[i] = ids[tour[i]];
        }
    }
    // Rotate so the tour starts at the lowest id, then flip so the next hop is the
    // lower of the two neighbours (stable orientation).
    int rot = 0;
    for (int i = 1; i < n; i++) if (best[i] < best[rot]) rot = i;
    uint16_t tmp[kMaxNodes];
    for (int i = 0; i < n; i++) tmp[i] = best[(rot + i) % n];
    if (n >= 3 && tmp[1] > tmp[n - 1]) {
        for (int i = 1; i < (n + 1) / 2; i++) {
            uint16_t s = tmp[i];
            tmp[i] = tmp[n - i];
            tmp[n - i] = s;
        }
    }
    for (int i = 0; i < n; i++) order[i] = tmp[i];
    return n;
}

// ---------------- master election ----------------
bool ClusterElect::better(uint32_t jsA, const uint8_t* macA, uint32_t jsB, const uint8_t* macB) {
    bool aOn = jsA != 0, bOn = jsB != 0;
    if (aOn != bOn) return aOn;
    if (aOn && jsA != jsB) return jsA < jsB;
    return memcmp(macA, macB, 6) < 0;
}

void ClusterElect::reset() { *this = ClusterElect(); }

void ClusterElect::setSelf(uint16_t id, const uint8_t* mac, uint8_t nodeNum, uint32_t joinSeq, uint8_t flags) {
    self.used = true;
    self.id = id;
    if (mac) memcpy(self.mac, mac, 6);
    self.nodeNum = nodeNum;
    self.joinSeq = joinSeq;
    self.flags = (uint8_t)(flags & ~PF_BASE);
    bumpWatermarks();
}

void ClusterElect::bumpWatermarks() {
    if (self.joinSeq + 1 > nextJoinSeq_) nextJoinSeq_ = self.joinSeq + 1;
    if (self.nodeNum + 1 > nextNum_) nextNum_ = (uint8_t)(self.nodeNum + 1);
    for (int i = 0; i < kMaxNodes; i++) {
        if (!peers[i].used) continue;
        if (peers[i].joinSeq + 1 > nextJoinSeq_) nextJoinSeq_ = peers[i].joinSeq + 1;
        if (peers[i].nodeNum + 1 > nextNum_) nextNum_ = (uint8_t)(peers[i].nodeNum + 1);
    }
    if (nextNum_ < 1) nextNum_ = 1;
    if (nextJoinSeq_ < 1) nextJoinSeq_ = 1;
}

void ClusterElect::hear(const Announce& a, uint32_t nowMs) {
    if (!a.used || a.id == self.id) return;
    int s = -1, free = -1;
    for (int i = 0; i < kMaxNodes; i++) {
        if (peers[i].used && peers[i].id == a.id) { s = i; break; }
        if (!peers[i].used && free < 0) free = i;
    }
    if (s < 0) {
        if (free < 0) return;
        s = free;
    }
    peers[s] = a;
    peers[s].used = true;
    peers[s].lastMs = nowMs;
    bumpWatermarks();
}

void ClusterElect::expire(uint32_t nowMs, uint32_t timeoutMs) {
    for (int i = 0; i < kMaxNodes; i++)
        if (peers[i].used && nowMs - peers[i].lastMs > timeoutMs) peers[i].used = false;
}

const Announce* ClusterElect::pickBest() const {
    const Announce* best = nullptr;
    if (self.used) best = &self;
    for (int i = 0; i < kMaxNodes; i++) {
        if (!peers[i].used) continue;
        if (!best || better(peers[i].joinSeq, peers[i].mac, best->joinSeq, best->mac)) best = &peers[i];
    }
    return best;
}

void ClusterElect::becomeMaster() {
    self.flags = (uint8_t)(self.flags | PF_BASE);
    if (self.joinSeq == 0) self.joinSeq = 1;
    if (self.nodeNum == 0) self.nodeNum = 1;
    masterId_ = self.id;
    bumpWatermarks();
}

void ClusterElect::leaveMaster() {
    self.flags = (uint8_t)(self.flags & ~PF_BASE);
}

uint8_t ClusterElect::assignNext(uint16_t id, const uint8_t* mac, uint32_t* joinSeqOut) {
    (void)mac;
    // keep an existing number if unique
    uint8_t have = 0;
    for (int i = 0; i < kMaxNodes; i++)
        if (peers[i].used && peers[i].id == id && peers[i].nodeNum) have = peers[i].nodeNum;
    uint8_t num = have;
    if (!num) {
        num = nextNum_;
        // skip numbers already taken by a live peer or by us
        for (int guard = 0; guard < 64; guard++) {
            bool taken = self.nodeNum == num;
            for (int i = 0; i < kMaxNodes && !taken; i++)
                if (peers[i].used && peers[i].id != id && peers[i].nodeNum == num) taken = true;
            if (!taken) break;
            num = (uint8_t)(num + 1);
            if (num == 0) num = 1;
        }
    }
    uint32_t js = 0;
    for (int i = 0; i < kMaxNodes; i++)
        if (peers[i].used && peers[i].id == id && peers[i].joinSeq) js = peers[i].joinSeq;
    if (!js) js = nextJoinSeq_++;
    if (num + 1 > nextNum_) nextNum_ = (uint8_t)(num + 1);
    if (js + 1 > nextJoinSeq_) nextJoinSeq_ = js + 1;
    if (joinSeqOut) *joinSeqOut = js;
    return num;
}

void ClusterElect::applyAssign(uint8_t nodeNum, uint32_t joinSeq) {
    if (nodeNum) self.nodeNum = nodeNum;
    if (joinSeq) self.joinSeq = joinSeq;
    bumpWatermarks();
}

uint8_t ClusterElect::tick(uint32_t nowMs) {
    expire(nowMs);
    uint8_t ev = 0;
    bool wasMaster = isMaster();
    uint8_t wasNum = self.nodeNum;
    uint32_t wasJs = self.joinSeq;

    const Announce* best = pickBest();
    // unassigned: wait for a live master, or after the listen window become first if we win
    if (self.joinSeq == 0) {
        const Announce* liveM = nullptr;
        for (int i = 0; i < kMaxNodes; i++)
            if (peers[i].used && (peers[i].flags & PF_BASE) && nowMs - peers[i].lastMs < kElectFailMs)
                liveM = &peers[i];
        if (liveM) {
            masterId_ = liveM->id;
            leaveMaster();
            ev |= 8;  // want PC_JOIN
        } else if (nowMs >= listenUntilMs_) {
            if (best && best->id == self.id) {
                becomeMaster();
            } else if (best) {
                masterId_ = best->id;
                leaveMaster();
                ev |= 8;
            }
        }
    } else {
        // assigned: follow the best candidate, with failover and reclaim
        bool masterGone = true;
        if (isMaster()) masterGone = false;
        else {
            for (int i = 0; i < kMaxNodes; i++)
                if (peers[i].used && peers[i].id == masterId_ && nowMs - peers[i].lastMs < kElectFailMs)
                    masterGone = false;
            if (masterId_ == 0) masterGone = true;
        }
        if (best && best->id == self.id) {
            if (isMaster()) {
                // yield if a better (already-assigned, lower joinSeq) peer has been
                // heard steadily for kElectReclaimMs
                const Announce* rival = nullptr;
                for (int i = 0; i < kMaxNodes; i++) {
                    if (!peers[i].used || peers[i].joinSeq == 0) continue;
                    if (better(peers[i].joinSeq, peers[i].mac, self.joinSeq, self.mac)) {
                        rival = &peers[i];
                        break;
                    }
                }
                if (rival) {
                    if (betterId_ != rival->id) { betterId_ = rival->id; betterSinceMs_ = nowMs; }
                    if (nowMs - betterSinceMs_ >= kElectReclaimMs) {
                        leaveMaster();
                        masterId_ = rival->id;
                    }
                } else {
                    betterId_ = 0;
                }
            } else if (masterGone || nowMs >= listenUntilMs_) {
                becomeMaster();
            }
        } else if (best) {
            if (isMaster()) {
                // a better candidate exists
                if (betterId_ != best->id) { betterId_ = best->id; betterSinceMs_ = nowMs; }
                if (masterGone || nowMs - betterSinceMs_ >= kElectReclaimMs) {
                    leaveMaster();
                    masterId_ = best->id;
                }
            } else {
                masterId_ = best->id;
                betterId_ = 0;
            }
        }
    }
    if (isMaster() != wasMaster) ev |= isMaster() ? 2 : 4;
    if (self.nodeNum != wasNum || self.joinSeq != wasJs || (ev & 6)) ev |= 1;
    return ev;
}


}  // namespace perim
}  // namespace csi
