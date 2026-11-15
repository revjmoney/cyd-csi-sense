// SPDX-License-Identifier: GPL-3.0-or-later
// CYD-CSI-SENSE by JMSCNC, Copyright (C) 2026 Rev. J. Money / JMSCNC (jmscnc.com).
// Licensed GPL-3.0-or-later; keep this attribution (GPLv3 section 7(b), see NOTICE.md).
// Settings shared by both boards, kept in NVS (Preferences namespace "csisense").
#pragma once
#include <stdint.h>

namespace csi {

struct Settings {
    uint8_t mode;
    uint8_t channel;
    uint8_t apBssid[6];      // router or hotspot BSSID, all zero = unknown
    uint8_t helperMac[6];    // learned
    uint8_t cydMac[6];       // learned (helper side)
    float kMove, kStill;
    uint16_t baselineSec;
    uint16_t pingHz;         // gateway / hotspot ping rate
    uint16_t txHz;           // helper ESP-NOW rate
    uint8_t csvMode;         // 0 off, 1 features + status, 2 raw CSI_DATA (+ features)
    uint32_t cfgId;
};

// Accepted ranges for the helper's serial "tx" / "ping" commands. tx matches the clamp the
// ESP-NOW sender applies; ping matches the range accepted from the CYD's CydCfg.
constexpr int kTxHzMin = 10, kTxHzMax = 200;
constexpr int kPingHzMin = 10, kPingHzMax = 100;
constexpr bool txHzValid(int hz) { return hz >= kTxHzMin && hz <= kTxHzMax; }
constexpr bool pingHzValid(int hz) { return hz >= kPingHzMin && hz <= kPingHzMax; }

void settingsDefaults(Settings& s);
void settingsLoad(Settings& s);
void settingsSave(const Settings& s);

bool macIsZero(const uint8_t* m);
bool parseMac(const char* str, uint8_t* out);
void macToStr(const uint8_t* m, char* out18);

// per-AP baseline profiles (key = AP BSSID, or helper MAC in standalone)
struct BaselineSnap;
bool profileLoad(const uint8_t* key, BaselineSnap* snaps, int n);
void profileSave(const uint8_t* key, const BaselineSnap* snaps, int n);

}  // namespace csi
