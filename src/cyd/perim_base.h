// SPDX-License-Identifier: GPL-3.0-or-later
// CYD-CSI-SENSE by JMSCNC, Copyright (C) 2026 Rev. J. Money / JMSCNC (jmscnc.com).
// Licensed GPL-3.0-or-later; keep this attribution (GPLv3 section 7(b), see NOTICE.md).
// PERIMETER MODE base station on the CYD: runs a perimeter node itself and keeps the map.
#pragma once
#include "perimeter.h"

namespace app {

void perimBegin();                       // WiFi must already be up on CFG_PERIM_CHANNEL
bool perimActive();
void perimCopy(csi::perim::PerimMap& out);  // thread-safe copy for the UI / web
void perimPlace(uint16_t id, int x, int y); // manual placement (saved)
void perimRingLayout();                  // forget manual placement
void perimRebaseline();
uint16_t perimSelfId();
uint32_t perimGroupId();

}  // namespace app
