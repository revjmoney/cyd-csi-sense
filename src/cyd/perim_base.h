// SPDX-License-Identifier: GPL-3.0-or-later
// CYD-CSI-SENSE by JMSCNC, Copyright (C) 2026 Rev. J. Money / JMSCNC (jmscnc.com).
// Licensed GPL-3.0-or-later; keep this attribution (GPLv3 section 7(b), see NOTICE.md).
// PERIMETER MODE base station on the CYD: runs a perimeter node itself and keeps the map
// when this unit is the elected master. Settings (shape, slots, theme, node displays)
// are persisted in NVS.
#pragma once
#include "map_morph.h"
#include "perimeter.h"

namespace app {

void perimLoadUi();
void perimBegin();                       // WiFi must already be up on CFG_PERIM_CHANNEL
bool perimActive();
bool perimIsMaster();
// Thread-safe copy for the UI / web. disp (optional) gets the on-screen node positions
// (the 1 s glide when the layout moves a node), copied under the same lock.
// Main-controller services share these views; workers keep using locked perimCopy.
csi::perim::PerimMap& perimViewMap();
csi::perim::MapMorph& perimViewMorph();
void perimCopy(csi::perim::PerimMap& out, csi::perim::MapMorph* disp = nullptr);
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

// Ranging, grid and units (persisted). RSSI figures are estimates.
void perimSetUnits(csi::perim::Units u);
csi::perim::Units perimUnits();
void perimSetBearing(float deg);
float perimBearing();
void perimCalibrate(float dMeters, float rssiAtD);
void perimSetTape(uint16_t a, uint16_t b, float meters);
void perimClearTape(uint16_t a, uint16_t b);
void perimSetGrid(csi::perim::GridKind k, uint8_t nDiv, uint8_t nWedge, uint8_t nRing);
void perimSetView(csi::perim::MapView v);
csi::perim::MapView perimView();
csi::perim::GridKind perimGridKind();

// Per-link tuning (persisted, NVS "perimtune"). sens 0.25..4, thr 1..12, clearMs 0..30000.
void perimSetTune(uint16_t a, uint16_t b, float sens, float thr, int clearMs);
void perimClearTunes();
void perimLearn(uint32_t durMs);          // "learn empty area": timed quiet window sets thresholds
void perimLearnCancel();
// Range model from the calibration wizard fit (estimate, persisted with the layout).
void perimSetRange(float rssi0At1m, float pathN, bool calibrated);
// Lock-free-ish peek for the field module: runs fn under the map mutex.
void perimWithMap(void (*fn)(csi::perim::PerimMap& m, void* ctx), void* ctx);

// Field-test hooks. The field coordinator (field_base) sits on top of the map runtime and
// registers these before perimBegin(), so perim_base never includes field_base (one-way
// dependency, same pattern as perim_node's SummarySink / AlertSink). Any hook may be null.
struct PerimFieldHooks {
    void (*begin)();                                   // during perimBegin, before nodeBegin
    // map task, every 500 ms while master, under the map mutex, after update() and the
    // display glide tick; fills a PT_STATE and returns true when it should be flooded now
    bool (*onMap)(csi::perim::PerimMap& m, const csi::perim::MapMorph& disp, uint32_t nowMs,
                  csi::perim::PState& out);
    void (*onLearnDone)(int nLinks);                   // map task, after a learn window ends
    void (*queueOut)(int pin, uint8_t kind, bool activeLow, uint16_t mask);  // PC_OUT for this CYD
};
void perimSetFieldHooks(const PerimFieldHooks& h);

}  // namespace app
