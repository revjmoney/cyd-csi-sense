// SPDX-License-Identifier: GPL-3.0-or-later
// CYD-CSI-SENSE by JMSCNC, Copyright (C) 2026 Rev. J. Money / JMSCNC (jmscnc.com).
// Licensed GPL-3.0-or-later; keep this attribution (GPLv3 section 7(b), see NOTICE.md).
//
// Field-test features on the master CYD: arm / disarm / quiet + schedule, walk test,
// test-mode flags, NODE LOST, event log + CSV + heatmap replay, the calibration wizard
// and the PT_STATE flood that tells every node (screens, buzzers, relays) what to do.
// Logic that can run on a PC lives in src/common/field.*. Not run on hardware yet.
#pragma once
#include <stdint.h>

#include "field.h"
#include "map_morph.h"
#include "perimeter.h"

namespace app {

// Registers fieldBegin / fieldOnMap / fieldOnLearnDone / fieldQueueOut as the map runtime's
// PerimFieldHooks (perim_base.h). Call before perimBegin(); perimBegin then calls fieldBegin.
void fieldInstall();
void fieldBegin();  // loads NVS ("field", "fieldcal"), logs BOOT
// Called by the map task every 500 ms while master, under the map mutex. Fills a PT_STATE
// to flood and returns true when it should go out now.
bool fieldOnMap(csi::perim::PerimMap& m, const csi::perim::MapMorph& disp, uint32_t nowMs, csi::perim::PState& out);
void fieldOnLearnDone(int nLinks);
void fieldQueueOut(int pin, uint8_t kind, bool activeLow, uint16_t mask);  // PC_OUT for this CYD
void fieldDisplayTest(bool outputs = false);
void fieldLoop();  // UI thread: applies queued output config (NVS writes off the WiFi task)

enum WizStep : uint8_t { WZ_OFF = 0, WZ_STAND_A = 1, WZ_WALK = 2, WZ_AT_B = 3, WZ_DONE = 4 };
const char* wizStepName(WizStep s);

struct FieldView {
    csi::field::ArmMode manual, eff;
    bool overrideOn;
    int schedMatch;          // -1 none
    bool schedOn;            // any window used
    bool walk, test, invert;
    bool displayTest;
    bool learning;
    uint32_t learnLeftMs;
    int learnedLinks;        // -1 = never learned this boot
    bool alarm;
    uint32_t alarmAgeMs;
    csi::field::AlertKind lastKind;
    uint16_t lastA, lastB;
    uint8_t lastNumA, lastNumB;
    float lastStrength;
    uint32_t lastTripAgeMs;  // 0xffffffff = none
    int lostN;
    bool timeValid;
    uint32_t epoch;
    int tzMin;
    const char* timeSrc;     // "ntp" / "browser" / "uptime"
    uint32_t evTotal;
    // calibration wizard
    WizStep wiz;
    int wizIdx, wizN;
    uint16_t wizA, wizB;
    uint8_t wizNumA, wizNumB;
    float wizPeak;           // walk: peak raw link score (1.0 = node threshold)
    bool wizTripped;
    int wizSamples;
    float wizRssi;           // mean of the AT_B samples
    float wizSuggestM;       // suggested distance (tape if set, else est.)
    bool wizSuggestTape;
    char wizMsg[48];
    int wizDropped;          // pairs that did not fit the wizard list (0 normally; shown + logged)
    int calSamples;
    float fitRssi0, fitN, fitRms;
    bool fitValid;
};
void fieldView(FieldView& v);

void fieldArm(csi::field::ArmMode m);  // manual press (overrides the schedule until a boundary)
void fieldWalk(bool on);
void fieldTest(bool on);               // test-mode screens (high contrast) on all CYDs
void fieldInvert(bool on);             // sunlight-friendly inverted 1-bit theme
void fieldSetSched(int i, const csi::field::SchedWindow& w);
void fieldSched(csi::field::SchedWindow* out);  // kMaxWindows
void fieldSyncTime(uint32_t epoch, int tzMin);
void fieldChirp(csi::field::AlertKind k);       // test a pattern on every output
void fieldClearLog();
int fieldEvents(csi::field::Event* out, int max);  // newest first
int fieldTz();

// heatmap replay of the last TRIP / WALK event
struct ReplayGeom {
    csi::perim::GridCfg grid;
    int nNodes;
    struct N { uint16_t id; int16_t x, y; uint8_t num; } nodes[csi::perim::kMaxNodes];
    int nLinks;
    struct L { uint16_t a, b; } links[csi::perim::kMaxLinks];  // every map link (was 64)
    uint32_t eventUpMs;
    uint32_t eventEpoch;
    uint16_t a, b;
};
static_assert(sizeof(ReplayGeom::links) / sizeof(ReplayGeom::links[0]) >= csi::perim::kMaxLinks,
              "replay geometry must hold every map link");
static_assert(sizeof(ReplayGeom::nodes) / sizeof(ReplayGeom::nodes[0]) >= csi::perim::kMaxNodes,
              "replay geometry must hold every map node");
// copies the frames (oldest first); returns frame count, 0 if none
int fieldReplay(csi::field::HeatFrame* frames, int max, ReplayGeom& g, int* nCells);

// calibration wizard
void fieldWizStart();
void fieldWizStop();
void fieldWizNext();   // STAND_A -> WALK -> AT_B
void fieldWizBack();
void fieldWizSkip();   // next pair
bool fieldWizCal(float meters);  // AT_B: tape + RSSI sample + refit; advances
void fieldCalClear();

}  // namespace app
