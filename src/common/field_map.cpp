// SPDX-License-Identifier: GPL-3.0-or-later
// CYD-CSI-SENSE by JMSCNC, Copyright (C) 2026 Rev. J. Money / JMSCNC (jmscnc.com).
// Licensed GPL-3.0-or-later; keep this attribution (GPLv3 section 7(b), see NOTICE.md).
// See field_map.h. Logic moved unchanged from src/cyd/field_base.cpp.
#include "field_map.h"

namespace csi {
namespace field {

using namespace csi::perim;

void TripEdges::clear() {
    for (int i = 0; i < kMaxLinks; i++) { key_[i] = 0; trip_[i] = false; }
}

void TripEdges::scan(const PerimMap& m, TripScan& t) {
    t = TripScan();
    for (int i = 0; i < kMaxLinks; i++) {
        const MapLink& l = m.links[i];
        uint32_t key = l.used ? ((uint32_t)l.a << 16 | l.b) : 0;
        if (key != key_[i]) { key_[i] = key; trip_[i] = false; }
        if (!l.used) continue;
        bool tr = l.trip;
        if (tr) t.anyTrip = true;
        if (tr && !trip_[i]) {
            t.anyEdge = true;
            if (l.eff > t.edgeStr || !t.edgeA) { t.edgeStr = l.eff; t.edgeA = l.a; t.edgeB = l.b; }
            if (t.nEdges < TripScan::kKeep) t.edges[t.nEdges] = (int16_t)i;
            t.nEdges++;
        }
        trip_[i] = tr;
    }
}

static uint8_t numOf(const PerimMap& m, uint16_t id) {
    int i = m.findNode(id);
    return i >= 0 ? m.nodes[i].nodeNum : 0;
}

int wizardPairs(const PerimMap& m, uint16_t* A, uint16_t* B, uint8_t* NA, uint8_t* NB, int max, int* dropped) {
    int n = 0;
    int drop = 0;
    auto add = [&](uint16_t a, uint16_t b) {
        if (!a || !b || a == b) return;
        if (a > b) { uint16_t t = a; a = b; b = t; }
        for (int i = 0; i < n; i++) if (A[i] == a && B[i] == b) return;
        if (n < max) {
            A[n] = a;
            B[n] = b;
            NA[n] = numOf(m, a);
            NB[n] = numOf(m, b);
            n++;
        } else {
            drop++;
        }
    };
    for (auto& l : m.links) if (l.used) add(l.a, l.b);
    uint16_t ea[kMaxLinks], eb[kMaxLinks];
    int ne = m.expectedPairs(ea, eb, kMaxLinks);
    for (int i = 0; i < ne; i++) add(ea[i], eb[i]);
    // order by node numbers (unnumbered last); stable insertion sort
    auto key = [&](int i) {
        int x = NA[i] ? NA[i] : 200, y = NB[i] ? NB[i] : 200;
        if (x > y) { int t = x; x = y; y = t; }
        return x * 256 + y;
    };
    auto swapAt = [&](int i, int j) {
        uint16_t ta = A[i], tb = B[i];
        uint8_t na = NA[i], nb = NB[i];
        A[i] = A[j]; B[i] = B[j]; NA[i] = NA[j]; NB[i] = NB[j];
        A[j] = ta; B[j] = tb; NA[j] = na; NB[j] = nb;
    };
    for (int i = 1; i < n; i++)
        for (int j = i; j > 0; j--) {
            if (key(j) < key(j - 1)) swapAt(j, j - 1); else break;
        }
    for (int i = 0; i < n; i++) {
        // A = lower node number
        if (!(NA[i] && NB[i] && NB[i] < NA[i])) continue;
        uint16_t t = A[i]; A[i] = B[i]; B[i] = t;
        uint8_t u = NA[i]; NA[i] = NB[i]; NB[i] = u;
    }
    if (dropped) *dropped = drop;
    return n;
}

}  // namespace field
}  // namespace csi
