// SPDX-License-Identifier: GPL-3.0-or-later
// CYD-CSI-SENSE by JMSCNC, Copyright (C) 2026 Rev. J. Money / JMSCNC (jmscnc.com).
// Licensed GPL-3.0-or-later; keep this attribution (GPLv3 section 7(b), see NOTICE.md).
//
// Field-test logic that reads the PERIMETER map, split out of the CYD's fieldOnMap so it
// can be host-tested: rising-edge trip detection per link and the calibration wizard's
// pair list. Sits above perimeter (field-test on top of the map), no Arduino.
#pragma once
#include <stdint.h>

#include "perimeter.h"

namespace csi {
namespace field {

// ---------------- trip edges ----------------
struct TripScan {
    bool anyEdge = false;    // some link started tripping this tick
    bool anyTrip = false;    // some link is tripped
    float edgeStr = 0;       // strongest new trip (eff)
    uint16_t edgeA = 0, edgeB = 0;
    int nEdges = 0;          // new trips this tick (all of them)
    static constexpr int kKeep = 4;  // the event log takes at most 4 trips per tick
    int16_t edges[kKeep] = {};       // link slots of the first kKeep new trips, slot order
};

// Remembers each link slot's (a,b) and trip state between ticks. A slot reused by a
// different pair starts untripped, so a recycled link cannot fake or hide an edge.
class TripEdges {
public:
    void scan(const perim::PerimMap& m, TripScan& out);
    void clear();

private:
    uint32_t key_[perim::kMaxLinks] = {};
    bool trip_[perim::kMaxLinks] = {};
};

// ---------------- calibration wizard pairs ----------------
// Every hearing pair (map links) first, then expected pairs with both ends live; no
// duplicates; ordered by node numbers (unnumbered last); A = the lower node number.
// Fills up to max pairs; *dropped counts pairs that did not fit. Returns the count.
int wizardPairs(const perim::PerimMap& m, uint16_t* a, uint16_t* b, uint8_t* numA, uint8_t* numB, int max,
                int* dropped);

}  // namespace field
}  // namespace csi
