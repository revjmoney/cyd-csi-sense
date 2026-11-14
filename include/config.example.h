// SPDX-License-Identifier: GPL-3.0-or-later
// CYD-CSI-SENSE by JMSCNC, Copyright (C) 2026 Rev. J. Money / JMSCNC (jmscnc.com).
// Licensed GPL-3.0-or-later; keep this attribution (GPLv3 section 7(b), see NOTICE.md).
// cyd-csi-sense local configuration.
//
// Copy this file to include/config.h and edit it. config.h is gitignored, so your
// WiFi password never ends up in git. If config.h is missing, the build falls back
// to these defaults (no WiFi credentials: the helper then can't ping the router and
// only uses router beacons plus its own ESP-NOW packets).
#pragma once

// ---- Radio ---------------------------------------------------------------
// The channel your router is LOCKED to (set a fixed channel in the router; "auto"
// makes it hop and every link goes quiet until you change this). 1..13.
#define CFG_WIFI_CHANNEL 6

// Router BSSID (the MAC of the AP radio), e.g. "aa:bb:cc:dd:ee:ff".
// Leave "" to pick it on the CYD SETUP screen (SCAN) or let the CYD learn it
// from the helper once the helper has joined your WiFi.
#define CFG_ROUTER_BSSID ""

// Helper MAC, "" = the CYD learns it from the first helper packet it hears.
#define CFG_HELPER_MAC ""

// ---- Helper only ---------------------------------------------------------
// Joining the router lets the helper ping the gateway ~100x/s so the router sends
// steady reply frames: that lifts router->helper AND router->CYD from ~10 Hz beacons
// to ~100 Hz. Leave the SSID empty to skip joining.
#define CFG_WIFI_SSID ""
#define CFG_WIFI_PASS ""

#define CFG_HELPER_TX_HZ 100    // ESP-NOW broadcast rate (helper->CYD link). 10..200
#define CFG_HELPER_PING_HZ 100  // gateway ping rate when joined. 0 = off, max 100

// ---- Sensing defaults (all editable on the CYD SETUP screen, kept in NVS) --
#define CFG_BASELINE_SEC 30     // empty-room baseline captured at boot
#define CFG_K_MOVE 4.0f         // moving threshold = baseline mean + k * baseline std
#define CFG_K_STILL 3.0f        // still threshold on the static-profile deviation (RMS z-score vs empty room)
