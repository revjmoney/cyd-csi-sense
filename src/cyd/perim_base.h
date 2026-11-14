// SPDX-License-Identifier: GPL-3.0-or-later
// CYD-CSI-SENSE by JMSCNC, Copyright (C) 2026 Rev. J. Money / JMSCNC (jmscnc.com).
// Licensed GPL-3.0-or-later; keep this attribution (GPLv3 section 7(b), see NOTICE.md).
// PERIMETER MODE base station on the CYD: runs a perimeter node itself and keeps the map
// when this unit is the elected master. Settings (shape, slots, theme, node displays)
// are persisted in NVS.
#pragma once
#include "perimeter.h"

namespace app {

void perimBegin();                       // WiFi must already be up on CFG_PERIM_CHANNEL
bool perimActive();
bool perimIsMaster();
void perimCopy(csi::perim::PerimMap& out);  // thread-safe copy for the UI / web
void perimPlace(uint16_t id, int x, int y); // manual freeform placement (saved)
void perimAssignSlot(uint16_t id, int slot); // slot < 0 clears; saved
void perimSetShape(csi::perim::LayoutShape s, int circleN = 0);
csi::perim::LayoutShape perimShape();
int perimCircleN();
void perimAutoLayout();                  // forget manual placement / slots (AUTO)
void perimRingLayout();                  // alias of perimAutoLayout (kept for older UI)
void perimRebaseline();
uint16_t perimSelfId();
uint32_t perimGroupId();
uint8_t perimNodeNum();
uint32_t perimJoinSeq();
uint16_t perimMasterId();

// Display / theme (persisted). Display commands are broadcast over ESP-NOW.
enum UiTheme : uint8_t { THEME_COLOR = 0, THEME_RETRO = 1 };
void perimSetTheme(UiTheme t);
UiTheme perimTheme();
void perimSetDisplays(uint16_t target, bool on);  // 0 = all
bool perimDisplaysOn();                           // last "all" command (default on)
bool perimNodeDisplayOn(uint16_t id);             // per-node, falls back to all

}  // namespace app
