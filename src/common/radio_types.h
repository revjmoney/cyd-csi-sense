// SPDX-License-Identifier: GPL-3.0-or-later
// CYD-CSI-SENSE by JMSCNC, Copyright (C) 2026 Rev. J. Money / JMSCNC (jmscnc.com).
// Licensed GPL-3.0-or-later; keep this attribution (GPLv3 section 7(b), see NOTICE.md).
// Plain data types shared with the radio layer, with no Arduino / ESP-NOW / esp_wifi
// includes, so the UI and web can use them through engine.h without pulling in the radio.
#pragma once
#include <stdint.h>

namespace csi {

// One AP heard by the passive beacon scan (radioBeaconScan / engineScanAps).
struct ApSeen { uint8_t bssid[6]; char ssid[33]; uint8_t channel; int8_t rssi; };

}  // namespace csi
