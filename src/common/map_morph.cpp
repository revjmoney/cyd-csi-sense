// SPDX-License-Identifier: GPL-3.0-or-later
// CYD-CSI-SENSE by JMSCNC, Copyright (C) 2026 Rev. J. Money / JMSCNC (jmscnc.com).
// Licensed GPL-3.0-or-later; keep this attribution (GPLv3 section 7(b), see NOTICE.md).
// Display glide for PERIMETER map nodes, see map_morph.h. Logic moved unchanged from the
// old MapNode morph fields, setLogical() and PerimMap::tickMorph().
#include "map_morph.h"

namespace csi {
namespace perim {

void MapMorph::clear() {
    for (auto& d : n) d = MorphNode();
}

static void moveHook(void* ctx, const PerimMap& m, int idx, int16_t x, int16_t y, bool snap) {
    static_cast<MapMorph*>(ctx)->moved(m, idx, x, y, snap);
}

void MapMorph::attach(PerimMap& m) {
    m.moveFn = moveHook;
    m.moveCtx = this;
}

static void snapTo(MorphNode& d, uint16_t id, int16_t x, int16_t y) {
    d.id = id;
    d.have = true;
    d.pending = false;
    d.moving = false;
    d.dx = x;
    d.dy = y;
    d.startMs = 0;
}

void MapMorph::moved(const PerimMap& m, int i, int16_t x, int16_t y, bool snap) {
    if (i < 0 || i >= kMaxNodes) return;
    const MapNode& mn = m.nodes[i];  // still the old logical position
    MorphNode& d = n[i];
    if (snap || !d.have || d.id != mn.id) { snapTo(d, mn.id, x, y); return; }
    if (mn.x != x || mn.y != y) {
        d.mx0 = d.dx;
        d.my0 = d.dy;
        d.pending = true;  // the next tick stamps the clock
    }
}

void MapMorph::tick(const PerimMap& m, uint32_t nowMs) {
    for (int i = 0; i < kMaxNodes; i++) {
        const MapNode& mn = m.nodes[i];
        MorphNode& d = n[i];
        if (!mn.used) { d = MorphNode(); continue; }
        if (!d.have || d.id != mn.id) { snapTo(d, mn.id, mn.x, mn.y); continue; }
        if (d.pending) {
            d.pending = false;
            d.moving = true;
            d.startMs = nowMs;
        }
        if (!d.moving) {
            d.dx = mn.x;
            d.dy = mn.y;
            continue;
        }
        uint32_t dt = nowMs >= d.startMs ? nowMs - d.startMs : 0;
        if (dt >= kDurMs) {
            d.dx = mn.x;
            d.dy = mn.y;
            d.moving = false;
        } else {
            float u = dt / (float)kDurMs;
            d.dx = (int16_t)(d.mx0 + (mn.x - d.mx0) * u + 0.5f);
            d.dy = (int16_t)(d.my0 + (mn.y - d.my0) * u + 0.5f);
        }
    }
}

int16_t MapMorph::x(const PerimMap& m, int i) const {
    const MorphNode& d = n[i];
    return d.have && d.id == m.nodes[i].id ? d.dx : m.nodes[i].x;
}
int16_t MapMorph::y(const PerimMap& m, int i) const {
    const MorphNode& d = n[i];
    return d.have && d.id == m.nodes[i].id ? d.dy : m.nodes[i].y;
}

}  // namespace perim
}  // namespace csi
