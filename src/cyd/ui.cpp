// SPDX-License-Identifier: GPL-3.0-or-later
// CYD-CSI-SENSE by JMSCNC, Copyright (C) 2026 Rev. J. Money / JMSCNC (jmscnc.com).
// Licensed GPL-3.0-or-later; keep this attribution (GPLv3 section 7(b), see NOTICE.md).
//
// Touch UI, 320x240 landscape. JMSCNC palette: amber #FFB800 on near-black, green #7FFFB0
// for signals, gold #F2B52E accents.
#include "ui.h"

#include <Arduino.h>
#include <string.h>

#include "board.h"
#include "engine.h"

using namespace csi;

namespace ui {

// ---------- palette ----------
static constexpr uint16_t rgb(uint8_t r, uint8_t g, uint8_t b) { return ((r & 0xF8) << 8) | ((g & 0xFC) << 3) | (b >> 3); }
static constexpr uint16_t BG = rgb(10, 10, 10), PANEL = rgb(24, 22, 18), AMBER = rgb(255, 184, 0), GOLD = rgb(242, 181, 46),
                          GREEN = rgb(127, 255, 176), DIM = rgb(110, 100, 80), RED = rgb(255, 70, 60), WHITE = rgb(235, 235, 225),
                          BLUE = rgb(80, 160, 255);

enum Screen { SCR_WAVE, SCR_MOTION, SCR_ZONES, SCR_SETUP, SCR_COUNT };
static const char* kTabs[SCR_COUNT] = {"WAVE", "MOTION", "ZONES", "SETUP"};
static Screen s_scr = SCR_MOTION;
static bool s_full = true;  // full redraw pending
static constexpr int kTabH = 24;

static lgfx::LGFX_Sprite s_wf(&tft);
static constexpr int kWfX = 56, kWfY = kTabH + 18, kWfW = 260, kWfH = 196;
static int s_wfLink = LINK_ROUTER_CYD;
static uint32_t s_wfSeq = 0;

// zones UI state
enum ZoneUi { ZU_IDLE, ZU_PICK_NAME, ZU_PLACE };
static ZoneUi s_zu = ZU_IDLE;
static int s_zoneSel = -1;
static char s_newName[kZoneNameLen];
static const char* kNames[8] = {"COUCH", "DESK", "DOOR", "BED", "KITCHEN", "CHAIR", "TABLE", "HALL"};
static constexpr int kMapX = 4, kMapY = kTabH + 20, kMapW = 228, kMapH = 240 - kTabH - 24;
static uint32_t s_clrArmMs = 0;

// setup / scan
static bool s_scanOpen = false;
static ApSeen s_aps[12];
static int s_apN = 0;

// ---------- helpers ----------
static void wordmark(int x, int y, float size) {
    tft.setTextDatum(textdatum_t::top_left);
    tft.setTextColor(AMBER);
    tft.setFont(&fonts::Font0);
    tft.setTextSize(size);
    tft.drawString("JMSCNC", x, y);
    tft.setTextSize(1);
}

static void button(int x, int y, int w, int h, const char* label, uint16_t fg = AMBER, bool on = false) {
    tft.fillRoundRect(x, y, w, h, 4, on ? fg : PANEL);
    tft.drawRoundRect(x, y, w, h, 4, fg);
    tft.setTextColor(on ? BG : fg);
    tft.setTextDatum(textdatum_t::middle_center);
    tft.setFont(&fonts::Font2);
    tft.drawString(label, x + w / 2, y + h / 2 + 1);
}

static bool hit(int tx, int ty, int x, int y, int w, int h) { return tx >= x && tx < x + w && ty >= y && ty < y + h; }

static void tabs() {
    int w = 320 / SCR_COUNT;
    for (int i = 0; i < SCR_COUNT; i++) {
        bool on = i == s_scr;
        tft.fillRect(i * w, 0, w - 1, kTabH, on ? AMBER : PANEL);
        tft.setTextColor(on ? BG : AMBER);
        tft.setTextDatum(textdatum_t::middle_center);
        tft.setFont(&fonts::Font2);
        tft.drawString(kTabs[i], i * w + w / 2, kTabH / 2 + 1);
    }
}

static uint16_t stateColor(Presence p) {
    switch (p) {
        case Presence::Moving: return AMBER;
        case Presence::Still: return GREEN;
        case Presence::Empty: return DIM;
        default: return BLUE;
    }
}

static const char* trendName(int t) { return t > 0 ? "CLOSING" : t < 0 ? "OPENING" : "STEADY"; }

// CONTACT HUD strip (every screen): red bar with the signal-strength trend and the busiest link.
// Strength = disturbance vs the empty-room baseline. It is not range and not bearing.
static bool contactStrip(const app::Snapshot& s) {
    if (!s.contact) return false;
    bool blink = (millis() / 300) & 1;
    tft.fillRect(0, kTabH, 320, 16, blink || s.contactAgeMs > 3000 ? RED : rgb(140, 20, 15));
    tft.setFont(&fonts::Font0);
    tft.setTextColor(WHITE);
    tft.setTextDatum(textdatum_t::middle_left);
    char b[64];
    snprintf(b, sizeof(b), "CONTACT  sig %s %s", trendName(s.trend), s.trend > 0 ? "^" : s.trend < 0 ? "v" : "-");
    tft.drawString(b, 4, kTabH + 8);
    tft.setTextDatum(textdatum_t::middle_right);
    snprintf(b, sizeof(b), "%s x%.1f", s.contactLink >= 0 ? linkLabel(s.contactLink, s.mode) : "--", s.strength);
    tft.drawString(b, 316, kTabH + 8);
    return true;
}

static void statusLine(const app::Snapshot& s) {
    static bool wasContact = false;
    if (contactStrip(s)) { wasContact = true; return; }
    if (wasContact) { wasContact = false; s_full = true; }
    tft.fillRect(0, kTabH, 320, 16, BG);
    tft.setFont(&fonts::Font0);
    tft.setTextDatum(textdatum_t::top_left);
    tft.setTextColor(DIM, BG);
    char b[80];
    snprintf(b, sizeof(b), "%s ch%u %s%s%s", modeName(s.mode), s.channel, s.helperSeen ? "HLP ok" : "HLP --",
             s.hunting ? " HUNT" : "", s.joined ? " NET" : s.softAp ? " AP" : "");
    tft.drawString(b, 4, kTabH + 4);
    tft.setTextColor(stateColor(s.state), BG);
    tft.setTextDatum(textdatum_t::top_right);
    tft.drawString(presenceName(s.state), 316, kTabH + 4);
}

// ---------- WAVE ----------
// 16-entry palette (4-bit sprite keeps the waterfall at ~25 KB): dark -> green -> amber
static void heatPalette() {
    for (int i = 0; i < 16; i++) {
        float t = i / 15.0f;
        uint8_t r, g, b;
        if (t < 0.5f) { float u = t * 2; r = 0; g = (uint8_t)(255 * u); b = (uint8_t)(80 * (1 - u)); }
        else { float u = (t - 0.5f) * 2; r = (uint8_t)(255 * u); g = (uint8_t)(255 - 71 * u); b = 0; }
        s_wf.setPaletteColor(i, r, g, b);
    }
}

static int heat(float a) {  // palette index for a normalised amplitude (1.0 = packet mean)
    float t = (a - 0.2f) / 1.6f;
    t = t < 0 ? 0 : t > 1 ? 1 : t;
    return (int)(t * 15 + 0.5f);
}

static void drawWave(const app::Snapshot& s) {
    if (s_full) {
        tft.fillRect(0, kTabH + 16, 320, 240 - kTabH - 16, BG);
        s_wf.fillScreen(0);
        tft.setFont(&fonts::Font0);
        tft.setTextColor(DIM, BG);
        tft.setTextDatum(textdatum_t::top_left);
        tft.drawString("-26", kWfX, 232);
        tft.drawString("+26", kWfX + kWfW - 18, 232);
        tft.drawString("subcarrier", kWfX + 100, 232);
    }
    // side panel: selected link stats
    tft.setFont(&fonts::Font0);
    tft.setTextDatum(textdatum_t::top_left);
    tft.setTextColor(AMBER, BG);
    tft.fillRect(0, kWfY, kWfX - 2, 120, BG);
    tft.drawString(linkLabel(s_wfLink, s.mode), 2, kWfY);
    tft.setTextColor(s.fresh[s_wfLink] ? GREEN : RED, BG);
    char b[24];
    snprintf(b, sizeof(b), "%.0f/s", s.rate[s_wfLink]);
    tft.drawString(b, 2, kWfY + 14);
    snprintf(b, sizeof(b), "%.0fdBm", s.rssi[s_wfLink]);
    tft.drawString(b, 2, kWfY + 26);
    tft.setTextColor(DIM, BG);
    tft.drawString("tap to", 2, kWfY + 50);
    tft.drawString("switch", 2, kWfY + 60);
    tft.drawString("link", 2, kWfY + 70);

    float row[kSubcarriers];
    uint32_t q = app::engineWaveRow(s_wfLink, row);
    if (q != s_wfSeq) {
        s_wfSeq = q;
        s_wf.scroll(0, 2);
        for (int i = 0; i < kSubcarriers; i++) { s_wf.setColor(heat(row[i])); s_wf.fillRect(i * 5, 0, 5, 2); }
        s_wf.pushSprite(kWfX, kWfY);
    }
}

// ---------- MOTION ----------
static void bar(int x, int y, int w, int h, float frac, uint16_t col, float mark = -1) {
    frac = frac < 0 ? 0 : frac > 1 ? 1 : frac;
    tft.fillRect(x, y, (int)(w * frac), h, col);
    tft.fillRect(x + (int)(w * frac), y, w - (int)(w * frac), h, PANEL);
    if (mark >= 0) tft.drawFastVLine(x + (int)(w * mark), y - 2, h + 4, WHITE);
}

static void drawMotion(const app::Snapshot& s) {
    if (s_full) tft.fillRect(0, kTabH + 16, 320, 240 - kTabH - 16, BG);
    int y = kTabH + 22;
    tft.setTextDatum(textdatum_t::top_left);
    tft.setFont(&fonts::Font4);
    tft.setTextColor(stateColor(s.state), BG);
    char b[48];
    if (s.state == Presence::Calibrating) snprintf(b, sizeof(b), "CALIBRATING %d%%   ", s.calibPct);
    else snprintf(b, sizeof(b), "%-12s", presenceName(s.state));
    tft.drawString(b, 6, y);
    tft.setFont(&fonts::Font2);
    tft.setTextColor(DIM, BG);
    if (s.state == Presence::Calibrating) tft.drawString("leave the room for the baseline   ", 6, y + 28);
    else tft.drawString("motion                              ", 6, y + 28);
    bar(60, y + 30, 250, 12, s.motionLevel / 100.0f, s.motionLevel >= 50 ? AMBER : GREEN, 0.5f);

    // per-link motion ratio + static deviation
    int ly = y + 52;
    for (int l = 0; l < kNumLinks; l++) {
        tft.setTextColor(s.fresh[l] ? AMBER : DIM, BG);
        tft.setFont(&fonts::Font0);
        snprintf(b, sizeof(b), "%-7s %3.0f/s", linkLabel(l, s.mode), s.rate[l]);
        tft.drawString(b, 6, ly + l * 22);
        bar(100, ly + l * 22, 100, 8, s.ratio[l] / 2.0f, s.ratio[l] >= 1 ? AMBER : GREEN, 0.5f);
        bar(210, ly + l * 22, 100, 8, s.devRatio[l] / 2.0f, s.devRatio[l] >= 1 ? GOLD : DIM, 0.5f);
    }
    tft.setTextColor(DIM, BG);
    tft.drawString("motion/thr      static change", 100, ly + 66);

    // breathing + zone
    int by = ly + 82;
    tft.setFont(&fonts::Font2);
    tft.setTextColor(GREEN, BG);
    if (s.bpm > 0) snprintf(b, sizeof(b), "breathing %.1f /min (%s)     ", s.bpm, linkLabel(s.breathLink, s.mode));
    else snprintf(b, sizeof(b), "breathing --  (sit still ~25 s)     ");
    tft.drawString(b, 6, by);
    app::zonesLock();
    const char* zn = s.zone >= 0 && s.zone < app::zones().count ? app::zones().zones[s.zone].name : nullptr;
    if (zn) snprintf(b, sizeof(b), "zone %s %.0f%%          ", zn, s.zoneConf * 100);
    else snprintf(b, sizeof(b), "zone --                ");
    app::zonesUnlock();
    tft.setTextColor(AMBER, BG);
    tft.drawString(b, 6, by + 18);
    // CONTACT target box around the state + which link is disturbed (rough sector hint)
    static bool boxShown = false;
    if (s.contact) {
        int bx = 2, byy = y - 4, bw = 200, bh = 30, c = 8;
        uint16_t col = RED;
        tft.drawFastHLine(bx, byy, c, col); tft.drawFastVLine(bx, byy, c, col);
        tft.drawFastHLine(bx + bw - c, byy, c, col); tft.drawFastVLine(bx + bw - 1, byy, c, col);
        tft.drawFastHLine(bx, byy + bh - 1, c, col); tft.drawFastVLine(bx, byy + bh - c, c, col);
        tft.drawFastHLine(bx + bw - c, byy + bh - 1, c, col); tft.drawFastVLine(bx + bw - 1, byy + bh - c, c, col);
        tft.setFont(&fonts::Font2);
        tft.setTextDatum(textdatum_t::top_right);
        tft.setTextColor(RED, BG);
        snprintf(b, sizeof(b), "CONTACT %s", s.trend > 0 ? "CLOSING" : s.trend < 0 ? "OPENING" : "       ");
        tft.drawString(b, 316, y + 4);
        for (int l = 0; l < kNumLinks; l++)
            if (l == s.contactLink) tft.drawRect(4, ly + l * 22 - 2, 92, 12, RED);
        boxShown = true;
    } else if (boxShown) {
        boxShown = false;
        s_full = true;
    }
    if (s.driftWarn || s.apMovedSinceLast) {
        tft.fillRect(0, 222, 320, 18, RED);
        tft.setTextColor(WHITE);
        tft.setTextDatum(textdatum_t::middle_center);
        tft.drawString(s.mode == MODE_HOTSPOT ? "BASELINE DRIFT: phone moved? REBASELINE" : "BASELINE DRIFT: tap SETUP > REBASELINE", 160, 231);
    } else {
        tft.fillRect(0, 222, 320, 18, BG);
    }
}

// ---------- ZONES ----------
static void mapToScreen(uint16_t x, uint16_t y, int& sx, int& sy) {
    sx = kMapX + 8 + (int)x * (kMapW - 16) / 1000;
    sy = kMapY + 8 + (int)y * (kMapH - 16) / 1000;
}

static void drawZones(const app::Snapshot& s) {
    static int lastZone = -2, lastRec = -1, lastCount = -1, lastPct = -1;
    app::zonesLock();
    ZoneModel& m = app::zones();
    bool changed = s_full || lastZone != s.zone || lastRec != s.recPct + s.recCountdown * 1000 || lastCount != m.count;
    if (changed) {
        lastZone = s.zone;
        lastRec = s.recPct + s.recCountdown * 1000;
        lastCount = m.count;
        tft.fillRect(0, kTabH + 16, 320, 240 - kTabH - 16, BG);
        tft.drawRect(kMapX, kMapY, kMapW, kMapH, GOLD);
        tft.setFont(&fonts::Font0);
        if (s_zu == ZU_PICK_NAME) {
            tft.setTextColor(AMBER);
            tft.setTextDatum(textdatum_t::top_left);
            tft.drawString("pick a name:", kMapX + 6, kMapY + 4);
            for (int i = 0; i < 8; i++) button(kMapX + 8 + (i % 2) * 108, kMapY + 18 + (i / 2) * 40, 100, 32, kNames[i]);
        } else {
            for (int z = 0; z < m.count; z++) {
                int sx, sy;
                mapToScreen(m.zones[z].x, m.zones[z].y, sx, sy);
                bool cur = z == s.zone, sel = z == s_zoneSel;
                uint16_t c = cur ? GREEN : m.zones[z].n ? AMBER : DIM;
                if (cur) tft.fillCircle(sx, sy, 12, rgb(20, 70, 45));
                tft.fillCircle(sx, sy, 6, c);
                if (sel) tft.drawCircle(sx, sy, 10, WHITE);
                tft.setTextColor(c);
                tft.setTextDatum(textdatum_t::top_center);
                tft.drawString(m.zones[z].name, sx, sy + 9);
            }
            tft.setTextColor(DIM);
            tft.setTextDatum(textdatum_t::bottom_left);
            if (s_zu == ZU_PLACE) { tft.setTextColor(AMBER); tft.drawString("tap the map to place it", kMapX + 4, kMapY + kMapH - 3); }
            else if (m.count == 0) tft.drawString("+ZONE to add couch, desk...", kMapX + 4, kMapY + kMapH - 3);
            else tft.drawString("tap a dot to select", kMapX + 4, kMapY + kMapH - 3);
        }
        int bx = 238;
        button(bx, kMapY, 78, 30, "+ZONE");
        button(bx, kMapY + 36, 78, 30, s.recording ? "STOP" : "REC", s_zoneSel >= 0 ? AMBER : DIM, s.recording);
        button(bx, kMapY + 72, 78, 30, "DEL", s_zoneSel >= 0 ? AMBER : DIM);
        button(bx, kMapY + 108, 78, 30, millis() - s_clrArmMs < 3000 ? "SURE?" : "CLEAR", RED);
        tft.setTextDatum(textdatum_t::top_left);
        tft.setFont(&fonts::Font0);
        char b[40];
        if (s.recording && s.recCountdown) { tft.setTextColor(GOLD); snprintf(b, sizeof(b), "stand there.. %d", s.recCountdown); }
        else if (s.recording) { tft.setTextColor(GREEN); snprintf(b, sizeof(b), "REC %d%%", s.recPct); }
        else if (s_zoneSel >= 0 && s_zoneSel < m.count) { tft.setTextColor(AMBER); snprintf(b, sizeof(b), "%s: %d samples", m.zones[s_zoneSel].name, m.zones[s_zoneSel].n); }
        else b[0] = 0;
        tft.drawString(b, bx - 2, kMapY + 146);
    }
    (void)lastPct;
    app::zonesUnlock();
}

// ---------- SETUP ----------
static void drawSetup(const app::Snapshot& s) {
    if (!s_full) return;
    tft.fillRect(0, kTabH + 16, 320, 240 - kTabH - 16, BG);
    Settings& S = app::settings();
    char b[48];
    tft.setFont(&fonts::Font2);
    tft.setTextDatum(textdatum_t::middle_left);
    if (s_scanOpen) {
        tft.setTextColor(AMBER);
        tft.drawString(s_apN ? "tap your router / hotspot:" : "no APs heard", 6, kTabH + 26);
        for (int i = 0; i < s_apN && i < 8; i++) {
            snprintf(b, sizeof(b), "%-18.18s ch%-2u %4d", s_aps[i].ssid, s_aps[i].channel, s_aps[i].rssi);
            button(4, kTabH + 38 + i * 22, 312, 20, b, AMBER);
        }
        button(240, 214, 76, 24, "CANCEL", RED);
        return;
    }
    int y = kTabH + 22;
    auto row = [&](const char* label, const char* val, int yy) {
        tft.setTextColor(DIM);
        tft.setTextDatum(textdatum_t::middle_left);
        tft.drawString(label, 6, yy + 12);
        button(84, yy, 30, 24, "<");
        tft.setTextColor(AMBER);
        tft.setTextDatum(textdatum_t::middle_center);
        tft.drawString(val, 170, yy + 12);
        button(226, yy, 30, 24, ">");
    };
    row("MODE", modeName(S.mode), y);
    snprintf(b, sizeof(b), "%u", S.channel);
    row("CHANNEL", b, y + 28);
    snprintf(b, sizeof(b), "%.1f", S.kMove);
    row("k MOVE", b, y + 56);
    snprintf(b, sizeof(b), "%.1f", S.kStill);
    row("k STILL", b, y + 84);
    tft.setTextColor(DIM);
    tft.setTextDatum(textdatum_t::middle_left);
    tft.drawString("AP", 6, y + 124);
    tft.setTextColor(macIsZero(S.apBssid) ? RED : GREEN);
    tft.drawString(macIsZero(S.apBssid) ? "not set" : "set", 84, y + 124);
    button(140, y + 112, 64, 24, "SCAN");
    button(262, y, 54, 52, "APPLY", GOLD);
    button(262, y + 56, 54, 52, "ABOUT");
    const char* csv[] = {"CSV off", "CSV feat", "CSV raw"};
    button(4, y + 144, 100, 26, "REBASELINE", GREEN);
    button(110, y + 144, 94, 26, csv[S.csvMode % 3]);
    char ip[20];
    tft.setFont(&fonts::Font0);
    tft.setTextColor(DIM);
    tft.setTextDatum(textdatum_t::top_left);
    if (app::engineHasIp(ip, sizeof(ip))) snprintf(b, sizeof(b), "web: cyd-csi.local");
    else snprintf(b, sizeof(b), "web: offline");
    tft.drawString(b, 212, y + 150);
    snprintf(b, sizeof(b), "csi %u drop %u", (unsigned)s.csiSeen, (unsigned)s.csiDropped);
    tft.drawString(b, 212, y + 162);
}

// pending mode/channel edits are applied (reboot) with APPLY
static uint8_t s_pendMode = 255, s_pendChan = 0;

static void touchSetup(int x, int y) {
    Settings& S = app::settings();
    if (s_scanOpen) {
        if (hit(x, y, 240, 214, 76, 24)) { s_scanOpen = false; s_full = true; return; }
        for (int i = 0; i < s_apN && i < 8; i++) {
            if (hit(x, y, 4, kTabH + 38 + i * 22, 312, 20)) {
                memcpy(S.apBssid, s_aps[i].bssid, 6);
                S.channel = s_aps[i].channel;
                s_scanOpen = false;
                app::settingsApplyRestart();
            }
        }
        return;
    }
    int y0 = kTabH + 22;
    if (s_pendMode == 255) { s_pendMode = S.mode; s_pendChan = S.channel; }
    bool live = false;
    if (hit(x, y, 84, y0, 30, 24)) { S.mode = (S.mode + MODE_COUNT - 1) % MODE_COUNT; }
    else if (hit(x, y, 226, y0, 30, 24)) { S.mode = (S.mode + 1) % MODE_COUNT; }
    else if (hit(x, y, 84, y0 + 28, 30, 24)) { S.channel = S.channel > 1 ? S.channel - 1 : 13; }
    else if (hit(x, y, 226, y0 + 28, 30, 24)) { S.channel = S.channel < 13 ? S.channel + 1 : 1; }
    else if (hit(x, y, 84, y0 + 56, 30, 24)) { S.kMove = S.kMove > 1.5f ? S.kMove - 0.5f : 1.0f; live = true; }
    else if (hit(x, y, 226, y0 + 56, 30, 24)) { S.kMove = S.kMove < 12 ? S.kMove + 0.5f : 12; live = true; }
    else if (hit(x, y, 84, y0 + 84, 30, 24)) { S.kStill = S.kStill > 1.0f ? S.kStill - 0.5f : 0.5f; live = true; }
    else if (hit(x, y, 226, y0 + 84, 30, 24)) { S.kStill = S.kStill < 10 ? S.kStill + 0.5f : 10; live = true; }
    else if (hit(x, y, 140, y0 + 112, 64, 24)) {
        tft.fillRect(0, kTabH + 16, 320, 240 - kTabH - 16, BG);
        tft.setTextColor(AMBER);
        tft.setTextDatum(textdatum_t::middle_center);
        tft.setFont(&fonts::Font2);
        tft.drawString("listening for beacons, ch 1-13...", 160, 130);
        s_apN = app::engineScanAps(s_aps, 12);
        s_scanOpen = true;
    }
    else if (hit(x, y, 262, y0, 54, 52)) {
        if (S.mode == MODE_STANDALONE && s_pendMode != MODE_STANDALONE && S.channel == s_pendChan) S.channel = 6;
        app::settingsApplyRestart();
    }
    else if (hit(x, y, 262, y0 + 56, 54, 52)) { splash(); delay(4000); }
    else if (hit(x, y, 4, y0 + 144, 100, 26)) { app::engineRebaseline(); s_scr = SCR_MOTION; }
    else if (hit(x, y, 110, y0 + 144, 94, 26)) { S.csvMode = (S.csvMode + 1) % 3; live = true; }
    if (live) app::settingsApplyLive();
    s_full = true;
}

static void touchZones(int x, int y, const app::Snapshot& s) {
    ZoneModel& m = app::zones();
    int bx = 238;
    if (s_zu == ZU_PICK_NAME) {
        for (int i = 0; i < 8; i++) {
            if (hit(x, y, kMapX + 8 + (i % 2) * 108, kMapY + 18 + (i / 2) * 40, 100, 32)) {
                strncpy(s_newName, kNames[i], kZoneNameLen - 1);
                s_newName[kZoneNameLen - 1] = 0;
                s_zu = ZU_PLACE;
            }
        }
        s_full = true;
        return;
    }
    if (s_zu == ZU_PLACE && hit(x, y, kMapX, kMapY, kMapW, kMapH)) {
        int mx = (x - kMapX - 8) * 1000 / (kMapW - 16), my = (y - kMapY - 8) * 1000 / (kMapH - 16);
        mx = mx < 0 ? 0 : mx > 1000 ? 1000 : mx;
        my = my < 0 ? 0 : my > 1000 ? 1000 : my;
        s_zoneSel = app::zoneAdd(s_newName, mx, my);
        s_zu = ZU_IDLE;
        s_full = true;
        return;
    }
    if (hit(x, y, bx, kMapY, 78, 30)) { s_zu = m.count < kMaxZones ? ZU_PICK_NAME : ZU_IDLE; }
    else if (hit(x, y, bx, kMapY + 36, 78, 30)) {
        if (s.recording) app::zoneRecordCancel();
        else if (s_zoneSel >= 0) app::zoneRecord(s_zoneSel);
    } else if (hit(x, y, bx, kMapY + 72, 78, 30)) {
        if (s_zoneSel >= 0) { app::zoneDelete(s_zoneSel); s_zoneSel = -1; }
    } else if (hit(x, y, bx, kMapY + 108, 78, 30)) {
        if (millis() - s_clrArmMs < 3000) { app::zonesClear(); s_zoneSel = -1; s_clrArmMs = 0; }
        else s_clrArmMs = millis();
    } else if (hit(x, y, kMapX, kMapY, kMapW, kMapH)) {
        app::zonesLock();
        int best = -1, bd = 26 * 26;
        for (int z = 0; z < m.count; z++) {
            int sx, sy;
            mapToScreen(m.zones[z].x, m.zones[z].y, sx, sy);
            int d = (sx - x) * (sx - x) + (sy - y) * (sy - y);
            if (d < bd) { bd = d; best = z; }
        }
        app::zonesUnlock();
        s_zoneSel = best;
    }
    s_full = true;
}

// ---------- public ----------
void splash() {
    tft.fillScreen(BG);
    // corner wordmark + series tag
    wordmark(8, 8, 2);
    tft.setFont(&fonts::Font0);
    tft.setTextColor(DIM);
    tft.setTextDatum(textdatum_t::top_right);
    tft.drawString("v" CSI_SENSE_VERSION, 312, 10);
    tft.setTextDatum(textdatum_t::middle_center);
    tft.setFont(&fonts::Font4);
    tft.setTextColor(AMBER);
    tft.drawString("CYD-CSI-SENSE", 160, 74);
    tft.setFont(&fonts::Font2);
    tft.setTextColor(GOLD);
    tft.drawString("by JMSCNC", 160, 100);
    tft.setTextColor(GREEN);
    tft.drawString("Spin the stock. Read the signal.", 160, 124);
    // a little green "signal" squiggle
    for (int x = 40; x < 280; x++) {
        float t = (x - 40) / 240.0f;
        int y = 150 + (int)(8 * sinf(t * 18) * sinf(t * 3.14f));
        tft.drawPixel(x, y, GREEN);
        tft.drawPixel(x, y + 1, rgb(40, 110, 70));
    }
    tft.setFont(&fonts::Font0);
    tft.setTextColor(WHITE);
    tft.drawString("Copyright (C) 2026 Rev. J. Money / JMSCNC (jmscnc.com)", 160, 176);
    tft.setTextColor(DIM);
    tft.drawString("GPL-3.0-or-later, keep this attribution (see NOTICE.md)", 160, 190);
    tft.drawString("jmscnc.com  patreon.com/cw/jmscnc  x.com/stungod", 160, 206);
    tft.drawString("youtube.com/@revjmoney  buymeacoffee.com/revjmoney", 160, 218);
    tft.drawString("for use in your own home only", 160, 231);
    s_full = true;
}

void begin() {
    s_wf.setColorDepth(4);
    s_wf.createSprite(kWfW, kWfH);
    s_wf.createPalette();
    heatPalette();
    s_wf.fillScreen(0);
    s_full = true;
}

void loop() {
    static uint32_t lastDraw = 0;
    static bool wasDown = false;
    app::Snapshot s;
    app::engineSnapshot(s);

    int tx, ty;
    bool down = boardTouch(tx, ty);
    if (down && !wasDown) {
        if (ty < kTabH) {
            int t = tx / (320 / SCR_COUNT);
            if (t >= 0 && t < SCR_COUNT && t != s_scr) { s_scr = (Screen)t; s_zu = ZU_IDLE; s_scanOpen = false; }
            s_full = true;
        } else if (s_scr == SCR_WAVE) {
            s_wfLink = (s_wfLink + 1) % kNumLinks;
            s_wfSeq = 0;
            s_full = true;
        } else if (s_scr == SCR_ZONES) touchZones(tx, ty, s);
        else if (s_scr == SCR_SETUP) touchSetup(tx, ty);
    }
    wasDown = down;

    if (millis() - lastDraw < 50 && !s_full) return;
    lastDraw = millis();
    if (s_full) { tft.fillScreen(BG); tabs(); }
    statusLine(s);
    switch (s_scr) {
        case SCR_WAVE: drawWave(s); break;
        case SCR_MOTION: drawMotion(s); break;
        case SCR_ZONES: drawZones(s); break;
        case SCR_SETUP: drawSetup(s); break;
        default: break;
    }
    s_full = false;
}

}  // namespace ui
