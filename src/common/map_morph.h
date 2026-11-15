// SPDX-License-Identifier: GPL-3.0-or-later
// CYD-CSI-SENSE by JMSCNC, Copyright (C) 2026 Rev. J. Money / JMSCNC (jmscnc.com).
// Licensed GPL-3.0-or-later; keep this attribution (GPLv3 section 7(b), see NOTICE.md).
//
// Display-side node positions for the PERIMETER map. When the layout moves a node, the
// HUD, dashboard and replay show it gliding to the new spot over 1 s instead of jumping.
// This used to live in MapNode (dx/dy/mx0/my0/morphMs/hadPos); it is display state, so
// it now sits beside the map instead of inside it. The map reports each logical move
// through its MoveFn (attach()); the CYD runtime ticks the instance right after
// PerimMap::update() (same place and clock as the old tickMorph) and hands copies to the
// UI / web with perimCopy(). Same numbers as before, frame for frame. Portable, host-tested.
#pragma once
#include <stdint.h>

#include "perimeter.h"

namespace csi {
namespace perim {

struct MorphNode {
    uint16_t id = 0;
    bool have = false;      // has a shown position (was MapNode::hadPos)
    bool pending = false;   // a glide was requested; the next tick stamps its start
    bool moving = false;
    int16_t dx = 0, dy = 0;     // shown position, map units
    int16_t mx0 = 0, my0 = 0;   // where the glide started
    uint32_t startMs = 0;
};

struct MapMorph {
    static constexpr uint32_t kDurMs = 1000;
    MorphNode n[kMaxNodes];

    void clear();
    // Follow m's logical moves (sets m.moveFn / m.moveCtx). One map per MapMorph.
    void attach(PerimMap& m);
    // Move report from the map (before x/y change). First position of a node and manual
    // place() snap; a later layout move glides from the shown position.
    void moved(const PerimMap& m, int i, int16_t x, int16_t y, bool snap);
    // Call right after PerimMap::update(): stamps requested glides with this tick's clock
    // and advances them (1 s). Nodes not seen before snap.
    void tick(const PerimMap& m, uint32_t nowMs);
    // Shown position of node slot i; the logical x/y if this slot is not tracked yet.
    int16_t x(const PerimMap& m, int i) const;
    int16_t y(const PerimMap& m, int i) const;
};

}  // namespace perim
}  // namespace csi
