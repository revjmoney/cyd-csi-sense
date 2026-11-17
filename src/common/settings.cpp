// SPDX-License-Identifier: GPL-3.0-or-later
// CYD-CSI-SENSE by JMSCNC, Copyright (C) 2026 Rev. J. Money / JMSCNC (jmscnc.com).
// Licensed GPL-3.0-or-later; keep this attribution (GPLv3 section 7(b), see NOTICE.md).
#include "settings.h"

#include <Arduino.h>
#include <Preferences.h>
#include <string.h>

#include "app_config.h"
#include "proto.h"
#include "sensing.h"

namespace csi {

static const char* kNs = "csisense";
static constexpr uint32_t kSettingsVer = 2;

static Credentials s_credentials = {};
static bool s_credentialsLoaded = false;
void credentialsDefaults(Credentials& c) {
    memset(&c,0,sizeof(c));
    snprintf(c.wifiSsid, sizeof(c.wifiSsid), "%s", CFG_WIFI_SSID);
    snprintf(c.wifiPass, sizeof(c.wifiPass), "%s", CFG_WIFI_PASS);
    snprintf(c.hotspotSsid, sizeof(c.hotspotSsid), "%s", CFG_HOTSPOT_SSID);
    snprintf(c.hotspotPass, sizeof(c.hotspotPass), "%s", CFG_HOTSPOT_PASS);
    snprintf(c.apPass, sizeof(c.apPass), "%s", CFG_STANDALONE_AP_PASS);
    snprintf(c.group, sizeof(c.group), "%s", CFG_PERIM_GROUP);
}
const Credentials& credentials() {
    if (!s_credentialsLoaded) {
        credentialsDefaults(s_credentials);
        Preferences p;
        if (p.begin("sense-secrets", true)) {
            Credentials saved;
            if (p.getBytesLength("data") == sizeof(saved) && p.getBytes("data", &saved, sizeof(saved)) == sizeof(saved)
                && !credentialsProblem(saved)) s_credentials = saved;
            p.end();
        }
        s_credentialsLoaded = true;
    }
    return s_credentials;
}
bool credentialsSave(const Credentials& c) {
    if (credentialsProblem(c)) return false;
    Preferences p;
    if (!p.begin("sense-secrets",false)) return false;
    bool ok=p.putBytes("data",&c,sizeof(c))==sizeof(c);
    p.end();
    if(ok) { s_credentials=c; s_credentialsLoaded=true; }
    return ok;
}

bool macIsZero(const uint8_t* m) {
    for (int i = 0; i < 6; i++) if (m[i]) return false;
    return true;
}

bool parseMac(const char* s, uint8_t* out) {
    if (!s || !*s) return false;
    unsigned v[6];
    if (sscanf(s, "%x:%x:%x:%x:%x:%x", &v[0], &v[1], &v[2], &v[3], &v[4], &v[5]) != 6) return false;
    for (int i = 0; i < 6; i++) out[i] = (uint8_t)v[i];
    return true;
}

void macToStr(const uint8_t* m, char* out) {
    snprintf(out, 18, "%02x:%02x:%02x:%02x:%02x:%02x", m[0], m[1], m[2], m[3], m[4], m[5]);
}

void settingsDefaults(Settings& s) {
    memset(&s, 0, sizeof(s));
    s.mode = CFG_FIELD_MODE < MODE_COUNT ? CFG_FIELD_MODE : 0;
    s.channel = s.mode == MODE_STANDALONE ? CFG_STANDALONE_CHANNEL : s.mode == MODE_PERIMETER ? CFG_PERIM_CHANNEL : CFG_WIFI_CHANNEL;
    parseMac(CFG_ROUTER_BSSID, s.apBssid);
    parseMac(CFG_HELPER_MAC, s.helperMac);
    s.kMove = CFG_K_MOVE;
    s.kStill = CFG_K_STILL;
    s.baselineSec = CFG_BASELINE_SEC;
    s.pingHz = s.mode == MODE_HOTSPOT ? CFG_HOTSPOT_PING_HZ : CFG_HELPER_PING_HZ;
    s.txHz = CFG_HELPER_TX_HZ;
    s.csvMode = 1;
    s.cfgId = 1;
}

void settingsLoad(Settings& s) {
    settingsDefaults(s);
    Preferences p;
    if (!p.begin(kNs, true)) return;
    if (p.getUInt("ver", 0) == kSettingsVer && p.getBytesLength("s") == sizeof(Settings)) p.getBytes("s", &s, sizeof(Settings));
    p.end();
    if (s.mode >= MODE_COUNT) s.mode = 0;
    if (s.channel < 1 || s.channel > 13) s.channel = CFG_WIFI_CHANNEL;
}

void settingsSave(const Settings& s) {
    Preferences p;
    if (!p.begin(kNs, false)) return;
    p.putUInt("ver", kSettingsVer);
    p.putBytes("s", &s, sizeof(Settings));
    p.end();
}

static void profileKey(const uint8_t* k, char* out) {  // NVS keys are max 15 chars
    snprintf(out, 16, "p%02x%02x%02x%02x%02x%02x", k[0], k[1], k[2], k[3], k[4], k[5]);
}

bool profileLoad(const uint8_t* key, BaselineSnap* snaps, int n) {
    if (macIsZero(key)) return false;
    char k[16];
    profileKey(key, k);
    Preferences p;
    if (!p.begin(kNs, true)) return false;
    bool ok = p.getBytesLength(k) == sizeof(BaselineSnap) * n && p.getBytes(k, snaps, sizeof(BaselineSnap) * n) > 0;
    p.end();
    return ok;
}

void profileSave(const uint8_t* key, const BaselineSnap* snaps, int n) {
    if (macIsZero(key)) return;
    char k[16];
    profileKey(key, k);
    Preferences p;
    if (!p.begin(kNs, false)) return;
    p.putBytes(k, snaps, sizeof(BaselineSnap) * n);
    p.end();
}

}  // namespace csi
