// SPDX-License-Identifier: GPL-3.0-or-later
// CYD-CSI-SENSE by JMSCNC, Copyright (C) 2026 Rev. J. Money / JMSCNC (jmscnc.com).
// Licensed GPL-3.0-or-later; keep this attribution (GPLv3 section 7(b), see NOTICE.md).
// The CYD's sensing engine: radio, CSI capture, the 10 Hz pipeline, zones, settings.
// Runs in its own FreeRTOS task; the UI and web dashboard read snapshots.
#pragma once
#include <stdint.h>

#include "proto.h"
#include "radio_types.h"  // ApSeen only; keeps Arduino / ESP-NOW / esp_wifi out of UI and web
#include "sensing.h"
#include "settings.h"

namespace app {

struct Snapshot {
    csi::Presence state;
    int motionLevel;
    int calibPct;
    float ratio[csi::kNumLinks], devRatio[csi::kNumLinks];
    bool fresh[csi::kNumLinks];
    float rate[csi::kNumLinks], rssi[csi::kNumLinks];
    float bpm;            // 0 = none
    float breathSnr;
    int breathLink;
    float drift;
    bool driftWarn;       // baseline wandered / AP (phone) moved since calibration
    bool apMovedSinceLast;// this session's baseline differs from the saved one for this AP
    // CONTACT HUD (signal disturbance only: no range, no bearing)
    bool contact;
    uint32_t contactAgeMs;
    float strength;       // 1.0 = threshold
    int trend;            // +1 CLOSING (signal stronger), -1 OPENING (weaker), 0 steady
    int contactLink;      // most disturbed link (rough sector hint)
    int zone;             // -1 none
    float zoneConf;
    uint8_t mode, channel;
    bool joined, softAp, helperSeen, hunting;
    uint32_t helperAgeMs;
    uint8_t helperFlags;
    bool recording;
    int recZone, recPct, recCountdown;
    uint32_t csiSeen, csiDropped;
    uint32_t uptimeS;
};

void engineBegin();
void engineSnapshot(Snapshot& out);
// newest 52 normalised amplitudes of a link; returns a sequence number that changes per row
uint32_t engineWaveRow(int link, float* out52);
// for the web plot: last n motion levels (0..100), oldest first
int engineMotionHistory(uint8_t* out, int max);

csi::Settings& settings();
void settingsApplyLive();           // thresholds / CSV mode: save + use now
void settingsApplyRestart();        // mode / channel / AP: tell the helper, save, reboot
void engineRebaseline();
bool engineHasIp(char* out, int n); // dashboard address if any

// zones (the model is read by the UI; call zonesLock around reads)
csi::ZoneModel* zones();  // null when the zone service is inactive or unavailable
void zonesLock();
void zonesUnlock();
int zoneAdd(const char* name, uint16_t x, uint16_t y);   // -1 if full
void zoneDelete(int idx);
void zonesClear();
bool zoneRecord(int idx);           // 3 s countdown, then ~20 s of fingerprints
void zoneRecordCancel();

int engineScanAps(csi::ApSeen* out, int max);  // blocks ~3 s
void engineSerialCommand(const char* line);

}  // namespace app
