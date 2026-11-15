// SPDX-License-Identifier: GPL-3.0-or-later
// CYD-CSI-SENSE by JMSCNC, Copyright (C) 2026 Rev. J. Money / JMSCNC (jmscnc.com).
// Licensed GPL-3.0-or-later; keep this attribution (GPLv3 section 7(b), see NOTICE.md).
//
// Touch UI, 320x240 landscape. Device theme (Jason's spec, overrides BRAND.md's green plots on the
// device): pure black #000000, orange frames #FF8C00, light grey text #C8C8C8, red #FF2020 for
// alerts / highlights / lock. Signals use an orange -> red ramp, grey when quiet.
// The UI is capped at 25 fps and runs at the lowest priority, so CSI processing never starves.
#include "ui.h"

#include <Arduino.h>
#include <math.h>
#include <string.h>

#include "board.h"
#include "engine.h"
#include "perim_base.h"
#include "node_ui.h"
#include "tripwire_anim.h"
#include "perimeter.h"
#include "perim_node.h"
#include "field_base.h"
#include "ui_field.h"

using namespace csi;

namespace ui {

// ---------- palette ----------
static constexpr uint16_t rgb(uint8_t r, uint8_t g, uint8_t b) { return ((r & 0xF8) << 8) | ((g & 0xFC) << 3) | (b >> 3); }
static constexpr uint16_t BG = 0x0000, PANEL = rgb(20, 20, 20), ORANGE = rgb(255, 140, 0), DORANGE = rgb(120, 66, 0),
                          TEXT = rgb(200, 200, 200), DIM = rgb(100, 100, 100), GREY = rgb(150, 150, 150),
                          RED = rgb(255, 32, 32), DKRED = rgb(110, 8, 8), WHITE = rgb(240, 240, 240);
// frames / titles / buttons are orange; the old names map onto the new palette
static constexpr uint16_t AMBER = ORANGE, GOLD = ORANGE;
static constexpr int kFrameMs = 40;  // 25 fps cap for every screen
// signal ramp: grey (quiet) -> dark orange -> orange -> orange-red -> red; r = value / threshold
static uint16_t ramp(float r) {
    return r < 0.5f ? DIM : r < 1.0f ? DORANGE : r < 2.0f ? ORANGE : r < 4.0f ? rgb(255, 90, 16) : RED;
}

enum Screen { SCR_HUD, SCR_WAVE, SCR_MOTION, SCR_ZONES, SCR_FIELD, SCR_SETUP, SCR_COUNT };
static const char* kTabs[SCR_COUNT] = {"HUD", "WAVE", "MOTION", "ZONES", "FIELD", "SETUP"};
static Screen s_scr = SCR_HUD;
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

// copy of the base map (static: too big for the loop stack; shared by HUD, SLOTS and FIELD)
perim::PerimMap s_pm;
static perim::MapMorph* s_pmDisp;  // heap: on-screen node glide for the HUD (copied with s_pm)

// setup / scan
static bool s_scanOpen, s_slotsOpen = false;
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
    tft.fillRoundRect(x, y, w, h, 3, on ? fg : BG);
    tft.drawRoundRect(x, y, w, h, 3, fg);
    tft.setTextColor(on ? BG : (fg == ORANGE ? TEXT : fg));
    tft.setTextDatum(textdatum_t::middle_center);
    tft.setFont(&fonts::Font2);
    tft.drawString(label, x + w / 2, y + h / 2 + 1);
}

static bool hit(int tx, int ty, int x, int y, int w, int h) { return tx >= x && tx < x + w && ty >= y && ty < y + h; }

static void tabs() {
    int w = 320 / SCR_COUNT;
    for (int i = 0; i < SCR_COUNT; i++) {
        bool on = i == s_scr;
        tft.fillRect(i * w, 0, w - 1, kTabH, on ? ORANGE : BG);
        if (!on) tft.drawRect(i * w, 0, w - 1, kTabH, DORANGE);
        tft.setTextColor(on ? BG : TEXT);
        tft.setTextDatum(textdatum_t::middle_center);
        tft.setFont(&fonts::Font2);
        tft.drawString(kTabs[i], i * w + w / 2, kTabH / 2 + 1);
    }
}

static uint16_t stateColor(Presence p) {
    switch (p) {
        case Presence::Moving: return ORANGE;
        case Presence::Still: return TEXT;
        case Presence::Empty: return DIM;
        default: return ORANGE;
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
// 16-entry palette (4-bit sprite keeps the waterfall at ~25 KB):
//   0..5  black -> grey: amplitude while the subcarrier is steady (quiet = grey)
//   6..15 orange -> red: how far it moved from its own running mean (disturbance)
static float s_wfMean[kSubcarriers];
static bool s_wfMeanOk = false;
static void heatPalette() {
    for (int i = 0; i < 6; i++) { uint8_t g = (uint8_t)(i * 30); s_wf.setPaletteColor(i, g, g, g); }
    for (int i = 6; i < 16; i++) {
        float u = (i - 6) / 9.0f;
        s_wf.setPaletteColor(i, 255, (uint8_t)(140 - 108 * u), (uint8_t)(32 * u));
    }
}

static int heat(int i, float a) {
    float& m = s_wfMean[i];
    if (!s_wfMeanOk) m = a;
    m += 0.05f * (a - m);
    float d = fabsf(a - m) / (m > 0.05f ? m : 0.05f);
    if (d < 0.08f) {
        float t = (a - 0.2f) / 1.6f;
        t = t < 0 ? 0 : t > 1 ? 1 : t;
        return 1 + (int)(t * 4 + 0.5f);
    }
    int k = 6 + (int)((d - 0.08f) / 0.04f);
    return k > 15 ? 15 : k;
}

static void drawWave(const app::Snapshot& s) {
    if (s_full) {
        tft.fillRect(0, kTabH + 16, 320, 240 - kTabH - 16, BG);
        if (s_wf.getBuffer()) s_wf.fillScreen(0);
        s_wfMeanOk = false;
        tft.drawRect(kWfX - 1, kWfY - 1, kWfW + 2, kWfH + 2, DORANGE);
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
    tft.setTextColor(s.fresh[s_wfLink] ? TEXT : RED, BG);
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
    if (q != s_wfSeq && s_wf.getBuffer()) {
        s_wfSeq = q;
        s_wf.scroll(0, 2);
        for (int i = 0; i < kSubcarriers; i++) { s_wf.setColor(heat(i, row[i])); s_wf.fillRect(i * 5, 0, 5, 2); }
        s_wfMeanOk = true;
        s_wf.pushSprite(kWfX, kWfY);
    }
}

// ---------- MOTION ----------
static void bar(int x, int y, int w, int h, float frac, uint16_t col, float mark = -1) {
    frac = frac < 0 ? 0 : frac > 1 ? 1 : frac;
    tft.fillRect(x, y, (int)(w * frac), h, col);
    tft.fillRect(x + (int)(w * frac), y, w - (int)(w * frac), h, PANEL);
    if (mark >= 0) tft.drawFastVLine(x + (int)(w * mark), y - 2, h + 4, TEXT);
}

// animated tape: tick marks scrolling left under a meter (speed follows the value)
static void tape(int x, int y, int w, float level) {
    static float ph = 0;
    ph += 1.0f + 6.0f * (level > 2 ? 2 : level);
    tft.fillRect(x, y, w, 5, BG);
    int off = (int)ph % 10;
    for (int i = -off; i < w; i += 10) {
        if (i < 0) continue;
        int big = ((i + (int)ph) / 10) % 5 == 0;
        tft.drawFastVLine(x + i, y + (big ? 0 : 2), big ? 5 : 3, big ? GREY : DIM);
    }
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
    bar(60, y + 30, 250, 12, s.motionLevel / 100.0f, ramp(s.motionLevel / 50.0f), 0.5f);
    tape(60, y + 44, 250, s.motionLevel / 50.0f);

    // per-link motion ratio + static deviation
    int ly = y + 52;
    for (int l = 0; l < kNumLinks; l++) {
        tft.setTextColor(s.fresh[l] ? TEXT : DIM, BG);
        tft.setFont(&fonts::Font0);
        snprintf(b, sizeof(b), "%-7s %3.0f/s", linkLabel(l, s.mode), s.rate[l]);
        tft.drawString(b, 6, ly + l * 22);
        bar(100, ly + l * 22, 100, 8, s.ratio[l] / 2.0f, ramp(s.ratio[l]), 0.5f);
        bar(210, ly + l * 22, 100, 8, s.devRatio[l] / 2.0f, ramp(s.devRatio[l]), 0.5f);
    }
    tft.setTextColor(DIM, BG);
    tft.drawString("motion/thr      static change", 100, ly + 66);

    // breathing + zone
    int by = ly + 82;
    tft.setFont(&fonts::Font2);
    tft.setTextColor(TEXT, BG);
    if (s.bpm > 0) snprintf(b, sizeof(b), "breathing %.1f /min (%s)     ", s.bpm, linkLabel(s.breathLink, s.mode));
    else snprintf(b, sizeof(b), "breathing --  (sit still ~25 s)     ");
    tft.drawString(b, 6, by);
    app::zonesLock();
    const char* zn = s.zone >= 0 && s.zone < app::zones().count ? app::zones().zones[s.zone].name : nullptr;
    if (zn) snprintf(b, sizeof(b), "zone %s %.0f%%          ", zn, s.zoneConf * 100);
    else snprintf(b, sizeof(b), "zone --                ");
    app::zonesUnlock();
    tft.setTextColor(TEXT, BG);
    tft.drawString(b, 6, by + 18);
    // CONTACT target box around the state + which link is disturbed (rough sector hint)
    static bool boxShown = false;
    if (s.contact) {
        int bx = 2, byy = y - 4, bw = 200, bh = 30, c = 8;
        uint16_t col = (millis() / 250) & 1 ? RED : DKRED;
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
        tft.drawRect(kMapX, kMapY, kMapW, kMapH, ORANGE);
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
                uint16_t c = cur ? RED : m.zones[z].n ? ORANGE : DIM;
                if (cur) tft.fillCircle(sx, sy, 12, DKRED);
                tft.fillCircle(sx, sy, 6, c);
                if (sel) tft.drawCircle(sx, sy, 10, TEXT);
                tft.setTextColor(cur ? RED : TEXT);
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
        else if (s.recording) { tft.setTextColor(RED); snprintf(b, sizeof(b), "REC %d%%", s.recPct); }
        else if (s_zoneSel >= 0 && s_zoneSel < m.count) { tft.setTextColor(TEXT); snprintf(b, sizeof(b), "%s: %d samples", m.zones[s_zoneSel].name, m.zones[s_zoneSel].n); }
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
    if (s_slotsOpen) {
        tft.setTextColor(AMBER);
        tft.setFont(&fonts::Font0);
        snprintf(b, sizeof(b), "%s  auto pos. approx.  tap a row to cycle slot", perim::shapeName(app::perimShape()));
        tft.drawString(b, 6, kTabH + 22);
        perim::PerimMap& pm = s_pm;  // shared copy (static RAM is tight)
        if (app::perimActive()) app::perimCopy(pm);
        int rowi = 0;
        for (int i = 0; i < perim::kMaxNodes && rowi < 7; i++) {
            if (!pm.nodes[i].used) continue;
            const perim::MapNode& n = pm.nodes[i];
            int yy = kTabH + 36 + rowi * 22;
            char slot[12];
            if (n.placed) snprintf(slot, sizeof(slot), "freeform");
            else if (n.slotLocked) snprintf(slot, sizeof(slot), "slot %d", n.slot);
            else snprintf(slot, sizeof(slot), "AUTO");
            snprintf(b, sizeof(b), "n%u  %04X  %s", n.nodeNum, n.id, slot);
            button(4, yy, 312, 20, b, n.slotLocked || n.placed ? AMBER : TEXT);
            rowi++;
        }
        button(4, 214, 90, 24, "AUTO", GREY);
        button(240, 214, 76, 24, "DONE", AMBER);
        return;
    }
    int y = kTabH + 22;
    auto row = [&](const char* label, const char* val, int yy) {
        tft.setTextColor(DIM);
        tft.setTextDatum(textdatum_t::middle_left);
        tft.drawString(label, 6, yy + 12);
        button(84, yy, 30, 24, "<");
        tft.setTextColor(TEXT);
        tft.setTextDatum(textdatum_t::middle_center);
        tft.drawString(val, 170, yy + 12);
        button(226, yy, 30, 24, ">");
    };
    bool perim = S.mode == MODE_PERIMETER;
    row("MODE", modeName(S.mode), y);
    snprintf(b, sizeof(b), "%u", S.channel);
    row("CHANNEL", b, y + 28);
    if (perim) {
        char sh[20];
        if (app::perimShape() == perim::SHAPE_CIRCLE)
            snprintf(sh, sizeof(sh), "circle %d", app::perimCircleN());
        else snprintf(sh, sizeof(sh), "%s", perim::shapeName(app::perimShape()));
        row("SHAPE", sh, y + 56);
        row("THEME", app::perimTheme() == app::THEME_RETRO ? "RETRO 1-BIT" : "COLOR", y + 84);
        tft.setTextColor(DIM);
        tft.setTextDatum(textdatum_t::middle_left);
        tft.setFont(&fonts::Font2);
        button(4, y + 112, 100, 24, app::perimDisplaysOn() ? "SCREENS ON" : "SCREENS OFF",
               app::perimDisplaysOn() ? AMBER : GREY, app::perimDisplaysOn());
        button(110, y + 112, 64, 24, "SLOTS", AMBER);
        if (app::perimShape() == perim::SHAPE_CIRCLE) {
            button(180, y + 112, 36, 24, "N-");
            button(220, y + 112, 36, 24, "N+");
        }
    } else {
        snprintf(b, sizeof(b), "%.1f", S.kMove);
        row("k MOVE", b, y + 56);
        snprintf(b, sizeof(b), "%.1f", S.kStill);
        row("k STILL", b, y + 84);
        tft.setTextColor(DIM);
        tft.setTextDatum(textdatum_t::middle_left);
        tft.drawString("AP", 6, y + 124);
        tft.setTextColor(macIsZero(S.apBssid) ? RED : TEXT);
        tft.drawString(macIsZero(S.apBssid) ? "not set" : "set", 84, y + 124);
        button(140, y + 112, 64, 24, "SCAN");
    }
    button(262, y, 54, 52, "APPLY", GOLD);
    button(262, y + 56, 54, 52, "ABOUT");
    const char* csv[] = {"CSV off", "CSV feat", "CSV raw"};
    button(4, y + 144, 100, 26, "REBASELINE", ORANGE);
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
    if (s_slotsOpen) {
        if (hit(x, y, 240, 214, 76, 24)) { s_slotsOpen = false; s_full = true; return; }
        if (hit(x, y, 4, 214, 90, 24)) { app::perimAutoLayout(); s_full = true; return; }
        if (app::perimActive()) {
            perim::PerimMap& pm = s_pm;
            app::perimCopy(pm);
            int rowi = 0, ns = pm.slotCount();
            for (int i = 0; i < perim::kMaxNodes && rowi < 7; i++) {
                if (!pm.nodes[i].used) continue;
                if (hit(x, y, 4, kTabH + 36 + rowi * 22, 312, 20)) {
                    const perim::MapNode& n = pm.nodes[i];
                    int next = n.slotLocked ? n.slot + 1 : 0;
                    if (next >= ns) app::perimAssignSlot(n.id, -1);
                    else app::perimAssignSlot(n.id, next);
                    break;
                }
                rowi++;
            }
        }
        s_full = true;
        return;
    }
    int y0 = kTabH + 22;
    if (s_pendMode == 255) { s_pendMode = S.mode; s_pendChan = S.channel; }
    bool live = false;
    bool perim = S.mode == MODE_PERIMETER;
    if (hit(x, y, 84, y0, 30, 24)) { S.mode = (S.mode + MODE_COUNT - 1) % MODE_COUNT; }
    else if (hit(x, y, 226, y0, 30, 24)) { S.mode = (S.mode + 1) % MODE_COUNT; }
    else if (hit(x, y, 84, y0 + 28, 30, 24)) { S.channel = S.channel > 1 ? S.channel - 1 : 13; }
    else if (hit(x, y, 226, y0 + 28, 30, 24)) { S.channel = S.channel < 13 ? S.channel + 1 : 1; }
    else if (perim && (hit(x, y, 84, y0 + 56, 30, 24) || hit(x, y, 226, y0 + 56, 30, 24))) {
        int dir = hit(x, y, 226, y0 + 56, 30, 24) ? 1 : -1;
        int sh = ((int)app::perimShape() + dir + perim::SHAPE_COUNT) % perim::SHAPE_COUNT;
        app::perimSetShape((perim::LayoutShape)sh, app::perimCircleN());
    } else if (perim && (hit(x, y, 84, y0 + 84, 30, 24) || hit(x, y, 226, y0 + 84, 30, 24))) {
        app::UiTheme next = app::perimTheme() == app::THEME_COLOR ? app::THEME_RETRO : app::THEME_COLOR;
        retroCapture();
        app::perimSetTheme(next);
        retroPresent(csi::bitbit::BT_CRT);
    } else if (perim && hit(x, y, 4, y0 + 112, 100, 24)) {
        app::perimSetDisplays(0, !app::perimDisplaysOn());
    } else if (perim && hit(x, y, 110, y0 + 112, 64, 24)) {
        s_slotsOpen = true;
    } else if (perim && app::perimShape() == perim::SHAPE_CIRCLE && hit(x, y, 180, y0 + 112, 36, 24)) {
        app::perimSetShape(perim::SHAPE_CIRCLE, app::perimCircleN() > 3 ? app::perimCircleN() - 1 : 3);
    } else if (perim && app::perimShape() == perim::SHAPE_CIRCLE && hit(x, y, 220, y0 + 112, 36, 24)) {
        app::perimSetShape(perim::SHAPE_CIRCLE, app::perimCircleN() < 16 ? app::perimCircleN() + 1 : 16);
    } else if (!perim && hit(x, y, 84, y0 + 56, 30, 24)) { S.kMove = S.kMove > 1.5f ? S.kMove - 0.5f : 1.0f; live = true; }
    else if (!perim && hit(x, y, 226, y0 + 56, 30, 24)) { S.kMove = S.kMove < 12 ? S.kMove + 0.5f : 12; live = true; }
    else if (!perim && hit(x, y, 84, y0 + 84, 30, 24)) { S.kStill = S.kStill > 1.0f ? S.kStill - 0.5f : 0.5f; live = true; }
    else if (!perim && hit(x, y, 226, y0 + 84, 30, 24)) { S.kStill = S.kStill < 10 ? S.kStill + 0.5f : 10; live = true; }
    else if (!perim && hit(x, y, 140, y0 + 112, 64, 24)) {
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

// ---------- HUD ----------
// Tactical map of every unit and link, black / orange / grey / red. In ROUTER / HOTSPOT /
// STANDALONE it shows the AP, CYD and helper links; in PERIMETER the chosen shape (triangle, square, circle or octagon). Links
// light amber -> orange -> red with their motion score; the contact marker is an estimate
// from the disturbed link lines (crossings / midpoints). RSSI ranges are estimates;
// layout bearing is relative to node 1, not sensing. Grid cells are approximate. Drawn into a 4-bit palette sprite (20 KB, allocated only while HUD is open).
static lgfx::LGFX_Sprite s_hud(&tft);
static constexpr int kHudX = 0, kHudY = kTabH + 16, kHudW = 200, kHudH = 200;
enum HudPal : uint8_t { H_BG, H_GRID, H_GREY2, H_GREY, H_LGREY, H_WHITE, H_DORANGE, H_AMBER, H_ORANGE, H_ORED, H_RED,
                        H_DRED, H_MRED, H_DAMBER, H_OGLOW, H_RGLOW };
static void hudPalette() {
    // black, greys, the orange frame colour, and the orange -> red ramp
    static const uint8_t p[16][3] = {{0, 0, 0},     {30, 30, 30},  {70, 70, 70},  {120, 120, 120}, {200, 200, 200}, {240, 240, 240},
                                     {120, 66, 0},  {255, 140, 0}, {255, 140, 0}, {255, 90, 16},   {255, 32, 32},   {110, 8, 8},
                                     {170, 16, 16}, {150, 82, 0},  {55, 30, 0},   {45, 4, 4}};
    for (int i = 0; i < 16; i++) s_hud.setPaletteColor(i, p[i][0], p[i][1], p[i][2]);
}

struct HudNode { int16_t x, y; uint16_t id; uint8_t kind; bool alive; uint16_t vbat; uint8_t hops; const char* label; bool lost; };
struct HudLink { uint8_t a, b; float s; };
struct Hud {
    HudNode n[perim::kMaxNodes];
    int nn = 0;
    HudLink l[perim::kMaxLinks];
    int nl = 0;
    bool contact = false;
    float cx = 0, cy = 0, strength = 0;
    int trend = 0, hot = 0;
    float trX[perim::kTrailMax], trY[perim::kTrailMax];
    int trN = 0;
    bool perimeter = false;
    int lost = 0;
};
static Hud s_h;
enum HudPlace { HP_IDLE, HP_PICK, HP_MOVE };
static HudPlace s_hp = HP_IDLE;
static uint32_t s_lockMs = 0;
static int s_hpSel = -1;

// classic modes: trail of the link-midpoint estimate, kept here
static float s_ctX[perim::kTrailMax], s_ctY[perim::kTrailMax];
static int s_ctN = 0;
static uint32_t s_ctMs = 0;
static bool s_ctWas = false;

static void buildHud(const app::Snapshot& s) {
    Hud& h = s_h;
    h = Hud();
    uint32_t now = millis();
    h.perimeter = s.mode == MODE_PERIMETER && app::perimActive();
    if (h.perimeter) {
        if (!s_pmDisp) s_pmDisp = new perim::MapMorph;
        app::perimCopy(s_pm, s_pmDisp);
        int idx[perim::kMaxNodes];
        for (int i = 0; i < perim::kMaxNodes; i++) {
            idx[i] = -1;
            const perim::MapNode& m = s_pm.nodes[i];
            if (!m.used) continue;
            idx[i] = h.nn;
            int16_t px = s_pmDisp->x(s_pm, i), py = s_pmDisp->y(s_pm, i);
            h.n[h.nn++] = {px, py, m.id, (uint8_t)(m.id == s_pm.baseId ? 1 : 0),
                           !m.lost && m.lastMs && now - m.lastMs < 10000, m.vbat, m.hops, nullptr};
            if (m.lost) { h.lost++; h.n[h.nn - 1].lost = true; }
        }
        for (auto& L : s_pm.links) {
            if (!L.used) continue;
            int a = s_pm.findNode(L.a), b = s_pm.findNode(L.b);
            if (a < 0 || b < 0 || idx[a] < 0 || idx[b] < 0) continue;
            float sc = L.eff;  // tuned score (raw x sens / thr); raw when the link is untuned
            h.l[h.nl++] = {(uint8_t)idx[a], (uint8_t)idx[b], sc};
            if (sc > 1) h.hot++;
        }
        // expected tripwire edges that have no measured score yet (grey)
        uint16_t ea[perim::kMaxLinks], eb[perim::kMaxLinks];
        int np = s_pm.expectedPairs(ea, eb, perim::kMaxLinks);
        for (int i = 0; i < np && h.nl < perim::kMaxLinks; i++) {
            if (!ea[i] || !eb[i]) continue;
            int ia = -1, ib = -1;
            for (int k = 0; k < h.nn; k++) {
                if (h.n[k].id == ea[i]) ia = k;
                if (h.n[k].id == eb[i]) ib = k;
            }
            if (ia < 0 || ib < 0) continue;
            bool have = false;
            for (int k = 0; k < h.nl; k++)
                if ((h.l[k].a == ia && h.l[k].b == ib) || (h.l[k].a == ib && h.l[k].b == ia)) have = true;
            if (!have) h.l[h.nl++] = {(uint8_t)ia, (uint8_t)ib, 0.0f};
        }
        // empty shape slots (waiting for a node)
        for (int s = 0; s < s_pm.nSlots && h.nn < perim::kMaxNodes; s++) {
            if (s_pm.occupant(s)) continue;
            h.n[h.nn++] = {s_pm.slotX[s], s_pm.slotY[s], 0, 3, false, 0, 0xff, nullptr};
        }
        const perim::ContactEst& c = s_pm.contact;
        h.contact = c.active;
        h.cx = c.x; h.cy = c.y; h.strength = c.strength; h.trend = c.trend;
        h.trN = s_pm.trailN;
        memcpy(h.trX, s_pm.trailX, sizeof(h.trX));
        memcpy(h.trY, s_pm.trailY, sizeof(h.trY));
        return;
    }
    // classic: AP / CYD / helper triangle
    bool alone = s.mode == MODE_STANDALONE;
    if (!alone) h.n[h.nn++] = {500, 130, 0, 2, s.fresh[LINK_ROUTER_CYD] || s.fresh[LINK_ROUTER_HELPER], 0, 0, "AP"};
    int cyd = h.nn;
    h.n[h.nn++] = {170, 820, 0, 1, true, 0, 0, "CYD"};
    int hlp = h.nn;
    h.n[h.nn++] = {830, 820, 0, 0, s.helperSeen, 0, 0, "HLP"};
    auto sc = [&](int l) { return s.fresh[l] ? (s.ratio[l] > s.devRatio[l] ? s.ratio[l] : s.devRatio[l]) : 0.0f; };
    if (!alone) {
        h.l[h.nl++] = {0, (uint8_t)cyd, sc(LINK_ROUTER_CYD)};
        h.l[h.nl++] = {0, (uint8_t)hlp, sc(LINK_ROUTER_HELPER)};
        h.l[h.nl++] = {(uint8_t)hlp, (uint8_t)cyd, sc(LINK_HELPER_CYD)};
    } else {
        float m = sc(LINK_ROUTER_HELPER) > sc(LINK_HELPER_CYD) ? sc(LINK_ROUTER_HELPER) : sc(LINK_HELPER_CYD);
        h.l[h.nl++] = {(uint8_t)hlp, (uint8_t)cyd, m};
    }
    float sx = 0, sy = 0, sw = 0;
    for (int i = 0; i < h.nl; i++) {
        if (h.l[i].s <= 1) continue;
        h.hot++;
        float w = (h.l[i].s > 6 ? 6 : h.l[i].s) - 1;
        sx += w * 0.5f * (h.n[h.l[i].a].x + h.n[h.l[i].b].x);
        sy += w * 0.5f * (h.n[h.l[i].a].y + h.n[h.l[i].b].y);
        sw += w;
    }
    h.contact = s.contact;
    h.strength = s.strength;
    h.trend = s.trend;
    if (s.contact && sw > 0) {
        float ex = sx / sw, ey = sy / sw;
        if (!s_ctWas) s_ctN = 0;
        if (now - s_ctMs >= 500) {
            s_ctMs = now;
            if (s_ctN == perim::kTrailMax) {
                memmove(s_ctX, s_ctX + 1, sizeof(float) * (perim::kTrailMax - 1));
                memmove(s_ctY, s_ctY + 1, sizeof(float) * (perim::kTrailMax - 1));
                s_ctN--;
            }
            s_ctX[s_ctN] = s_ctN ? s_ctX[s_ctN - 1] + 0.5f * (ex - s_ctX[s_ctN - 1]) : ex;
            s_ctY[s_ctN] = s_ctN ? s_ctY[s_ctN - 1] + 0.5f * (ey - s_ctY[s_ctN - 1]) : ey;
            s_ctN++;
        }
    }
    s_ctWas = s.contact;
    if (s.contact && s_ctN) {
        h.cx = s_ctX[s_ctN - 1];
        h.cy = s_ctY[s_ctN - 1];
        h.trN = s_ctN;
        memcpy(h.trX, s_ctX, sizeof(h.trX));
        memcpy(h.trY, s_ctY, sizeof(h.trY));
    } else if (s.contact) {
        h.cx = h.cy = 500;
    }
}

static inline int hx(float x) { return 10 + (int)(x * (kHudW - 20) / perim::kMapSize); }
static inline int hy(float y) { return 10 + (int)(y * (kHudH - 20) / perim::kMapSize); }
static uint8_t linkColor(float s) {
    return s < 0.9f ? H_GREY2 : s < 1.0f ? H_DAMBER : s < 2.0f ? H_ORANGE : s < 4.0f ? H_ORED : H_RED;
}

// ---- HUD map, drawn in layers by drawHudMap ----

// range-free reference rings around the map centre + corner ticks
static void hudBackdrop() {
    s_hud.fillScreen(H_BG);
    int cx = kHudW / 2, cy = kHudH / 2;
    s_hud.setColor(H_GRID);
    s_hud.drawCircle(cx, cy, 45);
    s_hud.drawCircle(cx, cy, 90);
    for (int x = 4; x < kHudW; x += 8) s_hud.drawPixel(x, cy);
    for (int y = 4; y < kHudH; y += 8) s_hud.drawPixel(cx, y);
    s_hud.setColor(H_GREY2);
    for (int k = 0; k < 4; k++) {
        int x0 = k & 1 ? kHudW - 1 : 0, y0 = k & 2 ? kHudH - 1 : 0, dx = k & 1 ? -1 : 1, dy = k & 2 ? -1 : 1;
        s_hud.drawFastHLine(dx > 0 ? x0 : x0 - 9, y0, 10);
        s_hud.drawFastVLine(x0, dy > 0 ? y0 : y0 - 9, 10);
    }
}

static void hudSquareCell(const perim::GridCfg& g, const perim::GridCell& c) {
    int d = g.nDiv < 1 ? 1 : (int)g.nDiv;
    while (d * d > perim::kMaxGridCells) d--;
    float x0 = g.minX, y0 = g.minY, x1 = g.maxX, y1 = g.maxY;
    if (x1 <= x0) { x0 = 0; x1 = perim::kMapSize; }
    if (y1 <= y0) { y0 = 0; y1 = perim::kMapSize; }
    float cw = (x1 - x0) / d, ch = (y1 - y0) / d;
    int rx = hx(x0 + c.a * cw), ry = hy(y0 + c.b * ch);
    int rw = hx(x0 + (c.a + 1) * cw) - rx, rh = hy(y0 + (c.b + 1) * ch) - ry;
    if (rw < 2) rw = 2;
    if (rh < 2) rh = 2;
    if (c.state == perim::CELL_IDLE) s_hud.drawRect(rx, ry, rw, rh);
    else s_hud.fillRect(rx, ry, rw, rh);
}

static void hudPieCell(const perim::GridCfg& g, const perim::GridCell& c) {
    int W = g.nWedge < 1 ? 1 : (int)g.nWedge;
    int R = g.nRing < 1 ? 1 : (int)g.nRing;
    while (W * R > perim::kMaxGridCells && R > 1) R--;
    float maxR = hypotf(fmaxf(fabsf(g.minX - g.cx), fabsf(g.maxX - g.cx)),
                        fmaxf(fabsf(g.minY - g.cy), fabsf(g.maxY - g.cy)));
    if (maxR < 1) maxR = 1;
    float r0 = (c.b / (float)R) * maxR, r1 = ((c.b + 1) / (float)R) * maxR;
    float a0 = (c.a / (float)W) * 2 * 3.14159265f;
    float a1 = ((c.a + 1) / (float)W) * 2 * 3.14159265f;
    const int S = 5;
    auto pt = [&](float rad, float ang, int& x, int& y) {
        x = hx(g.cx + rad * cosf(ang));
        y = hy(g.cy + rad * sinf(ang));
    };
    for (int s = 0; s < S; s++) {
        float t0 = a0 + (a1 - a0) * s / (float)S;
        float t1 = a0 + (a1 - a0) * (s + 1) / (float)S;
        int x0, y0, x1, y1, x2, y2, x3, y3;
        pt(r0, t0, x0, y0); pt(r0, t1, x1, y1);
        pt(r1, t1, x2, y2); pt(r1, t0, x3, y3);
        if (c.state == perim::CELL_IDLE) {
            s_hud.drawLine(x3, y3, x2, y2);
            s_hud.drawLine(x0, y0, x1, y1);
        } else {
            s_hud.fillTriangle(x0, y0, x1, y1, x2, y2);
            s_hud.fillTriangle(x0, y0, x2, y2, x3, y3);
        }
    }
}

// grid cells (PERIMETER grid / both views): moving cells blink orange-red, occupied amber
static void hudGridCells(const Hud& h, uint32_t t) {
    if (!h.perimeter || s_pm.view == perim::VIEW_LINKS || s_pm.nCells <= 0) return;
    const perim::GridCfg& g = s_pm.grid;
    uint32_t blink = (t / 220) & 1;
    for (int i = 0; i < s_pm.nCells; i++) {
        const perim::GridCell& c = s_pm.cells[i];
        uint8_t col = H_GRID;
        if (c.state == perim::CELL_MOVE) col = blink ? H_ORED : H_ORANGE;
        else if (c.state == perim::CELL_OCCUPIED) col = H_DAMBER;
        else if (s_pm.view == perim::VIEW_LINKS) continue;
        else col = H_GRID;
        s_hud.setColor(col);
        if (g.kind == perim::GRID_SQUARE) hudSquareCell(g, c);
        else hudPieCell(g, c);
    }
}

// idle pulse from the base every 2.5 s (a heartbeat, not a sweep)
static void hudBasePulse(const Hud& h, uint32_t t) {
    for (int i = 0; i < h.nn; i++) {
        if (h.n[i].kind != 1) continue;
        int r = (t % 2500) / 18;
        if (r > 4 && r < 130) { s_hud.setColor(r < 70 ? H_DORANGE : H_OGLOW); s_hud.drawCircle(hx(h.n[i].x), hy(h.n[i].y), r); }
    }
}

// links: quiet = thin grey, disturbed = thick, amber -> red, with marching dots
// every measured or expected pair is a tripwire (edges + interior chords)
static void hudLinks(const Hud& h, uint32_t t) {
    for (int i = 0; i < h.nl && !(h.perimeter && s_pm.view == perim::VIEW_GRID); i++) {
        const HudLink& L = h.l[i];
        int x0 = hx(h.n[L.a].x), y0 = hy(h.n[L.a].y), x1 = hx(h.n[L.b].x), y1 = hy(h.n[L.b].y);
        uint8_t c = linkColor(L.s);
        s_hud.setColor(c);
        s_hud.drawLine(x0, y0, x1, y1);
        if (!(L.s >= 1.0f)) continue;
        s_hud.drawLine(x0 + 1, y0, x1 + 1, y1);
        s_hud.drawLine(x0, y0 + 1, x1, y1 + 1);
        float len = sqrtf((float)(x1 - x0) * (x1 - x0) + (float)(y1 - y0) * (y1 - y0));
        int dots = (int)(len / 10);
        float ph = (t % 600) / 600.0f;
        s_hud.setColor(H_WHITE);
        for (int d = 0; d < dots; d++) {
            float u = (d + ph) / (dots ? dots : 1);
            s_hud.fillRect(x0 + (int)(u * (x1 - x0)), y0 + (int)(u * (y1 - y0)), 2, 2);
        }
    }
}

// trail (oldest = darkest) and a direction arrow at the head
static void hudTrail(const Hud& h) {
    for (int i = 1; i < h.trN; i++) {
        s_hud.setColor(i < h.trN / 3 ? H_DRED : i < 2 * h.trN / 3 ? H_MRED : H_RED);
        s_hud.drawLine(hx(h.trX[i - 1]), hy(h.trY[i - 1]), hx(h.trX[i]), hy(h.trY[i]));
        s_hud.fillCircle(hx(h.trX[i]), hy(h.trY[i]), 1);
    }
    if (!h.contact || h.trN < 4) return;
    float vx = h.trX[h.trN - 1] - h.trX[h.trN - 4], vy = h.trY[h.trN - 1] - h.trY[h.trN - 4];
    float l = sqrtf(vx * vx + vy * vy);
    if (!(l > 20)) return;
    vx /= l; vy /= l;
    int ax = hx(h.trX[h.trN - 1]) + (int)(vx * 16), ay = hy(h.trY[h.trN - 1]) + (int)(vy * 16);
    s_hud.setColor(H_RED);
    s_hud.fillTriangle(ax, ay, ax - (int)(vx * 7 - vy * 4), ay - (int)(vy * 7 + vx * 4), ax - (int)(vx * 7 + vy * 4),
                       ay - (int)(vy * 7 - vx * 4));
}

// a node's glyph by kind: base square, helper triangle, empty slot ring, node dot
static void hudNodeGlyph(const HudNode& n, int i, int x, int y, uint32_t t) {
    if (n.alive) {
        int pr = 5 + (int)((t + i * 377) % 1200) / 200;  // breathing ring
        s_hud.setColor(n.kind == 1 ? H_DORANGE : H_GREY2);
        s_hud.drawCircle(x, y, pr);
    }
    if (n.kind == 1) { s_hud.setColor(H_AMBER); s_hud.fillRect(x - 4, y - 4, 9, 9); }
    else if (n.kind == 2) { s_hud.setColor(n.alive ? H_LGREY : H_GREY2); s_hud.fillTriangle(x, y - 5, x - 5, y + 4, x + 5, y + 4); }
    else if (n.kind == 3) { s_hud.setColor(H_GREY2); s_hud.drawCircle(x, y, 4); }
    else { s_hud.setColor(n.alive ? H_LGREY : H_GREY2); s_hud.fillCircle(x, y, 3); }
    bool sel = s_hp == HP_MOVE && i == s_hpSel;
    if (sel || (s_hp == HP_PICK && (t / 300) & 1)) { s_hud.setColor(H_AMBER); s_hud.drawRect(x - 7, y - 7, 15, 15); }
    if (n.lost && ((t / 250) & 1)) {  // NODE LOST: blinking red X, never drawn as a quiet node
        s_hud.setColor(H_RED);
        s_hud.drawLine(x - 6, y - 6, x + 6, y + 6);
        s_hud.drawLine(x - 6, y + 6, x + 6, y - 6);
    }
}

// label (name / "--" / "num/id") and battery voltage under a node
static void hudNodeLabel(const HudNode& n, int x, int y) {
    char lb[12];
    if (n.label) snprintf(lb, sizeof(lb), "%s", n.label);
    else if (n.kind == 3) snprintf(lb, sizeof(lb), "--");
    else {
        int mi = s_pm.findNode(n.id);
        uint8_t nn = (mi >= 0) ? s_pm.nodes[mi].nodeNum : 0;
        if (nn) snprintf(lb, sizeof(lb), "%u/%02X", nn, n.id & 0xff);
        else snprintf(lb, sizeof(lb), "%02X", n.id & 0xff);
    }
    s_hud.setTextColor(n.alive ? H_GREY : H_GREY2);
    s_hud.drawString(lb, x, y + 7);
    if (n.vbat) {
        snprintf(lb, sizeof(lb), "%.1fV", n.vbat / 1000.0f);
        s_hud.setTextColor(n.vbat < 3400 ? H_RED : H_GREY2);
        s_hud.drawString(lb, x, y + 15);
    }
}

static void hudNodes(const Hud& h, uint32_t t) {
    s_hud.setFont(&fonts::Font0);
    s_hud.setTextDatum(textdatum_t::top_center);
    for (int i = 0; i < h.nn; i++) {
        const HudNode& n = h.n[i];
        int x = hx(n.x), y = hy(n.y);
        hudNodeGlyph(n, i, x, y, t);
        hudNodeLabel(n, x, y);
    }
}

// contact: lock-on reticle (brackets close in over 0.6 s), then a pulsing locked target + ping
static void hudContact(const Hud& h, uint32_t t) {
    static bool was = false;
    if (h.contact && !was) s_lockMs = t;
    was = h.contact;
    if (!h.contact) return;
    int x = hx(h.cx), y = hy(h.cy);
    uint32_t age = t - s_lockMs;
    bool locked = age >= 600;
    int b, c = 5;
    if (!locked) {
        b = 10 + (int)(34 * (1.0f - age / 600.0f));
        s_hud.setColor(H_ORANGE);
        s_hud.drawFastHLine(x - b - 6, y, b - 4); s_hud.drawFastHLine(x + 10, y, b - 4);
        s_hud.drawFastVLine(x, y - b - 6, b - 4); s_hud.drawFastVLine(x, y + 10, b - 4);
        c = 8;
    } else {
        int r = (t % 1000) / 25;
        s_hud.setColor(r < 20 ? H_MRED : H_RGLOW);
        s_hud.drawCircle(x, y, 6 + r);
        b = 10 + (int)(3 * sinf(t / 120.0f));
    }
    s_hud.setColor(!locked || ((t / 250) & 1) ? H_RED : H_MRED);
    s_hud.drawFastHLine(x - b, y - b, c); s_hud.drawFastVLine(x - b, y - b, c);
    s_hud.drawFastHLine(x + b - c + 1, y - b, c); s_hud.drawFastVLine(x + b, y - b, c);
    s_hud.drawFastHLine(x - b, y + b, c); s_hud.drawFastVLine(x - b, y + b - c + 1, c);
    s_hud.drawFastHLine(x + b - c + 1, y + b, c); s_hud.drawFastVLine(x + b, y + b - c + 1, c);
    s_hud.fillCircle(x, y, 2);
    s_hud.setTextColor(H_RED);
    s_hud.setTextDatum(textdatum_t::bottom_center);
    if (!locked) s_hud.drawString("ACQUIRING", x, y - b - 3);
    else if ((t / 300) & 1) s_hud.drawString("LOCK  est.", x, y - b - 3);
}

static void drawHudMap() {
    const Hud& h = s_h;
    uint32_t t = millis();
    hudBackdrop();
    hudGridCells(h, t);
    hudBasePulse(h, t);
    hudLinks(h, t);
    hudTrail(h);
    hudNodes(h, t);
    hudContact(h, t);
    s_hud.pushSprite(kHudX, kHudY);
}

static void drawHudPanel(const app::Snapshot& s) {
    const Hud& h = s_h;
    const int x = 204, w = 116;
    char b[40];
    tft.fillRect(x, kHudY, w, 240 - kHudY, BG);
    tft.setFont(&fonts::Font2);
    tft.setTextDatum(textdatum_t::top_left);
    tft.setTextColor(AMBER, BG);
    tft.drawString(h.perimeter ? "PERIMETER" : modeName(s.mode), x, kHudY + 2);
    tft.setFont(&fonts::Font0);
    tft.setTextColor(GREY, BG);
    int alive = 0;
    for (int i = 0; i < h.nn; i++) alive += h.n[i].alive;
    snprintf(b, sizeof(b), "units %d/%d links %d", alive, h.nn, h.nl);
    tft.drawString(b, x, kHudY + 20);
    snprintf(b, sizeof(b), "hot links %d", h.hot);
    tft.setTextColor(h.hot ? ORANGE : GREY, BG);
    tft.drawString(b, x, kHudY + 31);
    app::FieldView fv;
    if (h.perimeter) app::fieldView(fv);
    else memset(&fv, 0, sizeof(fv));
    if (s.state == Presence::Calibrating) {
        snprintf(b, sizeof(b), "CALIBRATING %d%%", s.calibPct);
        tft.setTextColor(AMBER, BG);
        tft.drawString(b, x, kHudY + 44);
    } else if (h.perimeter) {
        const char* mn = fv.walk ? "WALK TEST" : fv.learning ? "LEARNING.." : csi::field::armName(fv.eff);
        tft.setTextColor(fv.walk || fv.learning ? AMBER : fv.eff == csi::field::ARM_ARMED ? RED
                         : fv.eff == csi::field::ARM_QUIET ? ORANGE : GREY, BG);
        snprintf(b, sizeof(b), "%-10s%s", mn, fv.schedMatch >= 0 && !fv.overrideOn ? " sched" : "      ");
        tft.drawString(b, x, kHudY + 44);
    }
    // contact block — also reflects grid cell hits so a lit grid is not shown as CLEAR
    int y = kHudY + 58;
    int nMove = 0, nOcc = 0;
    if (h.perimeter) {
        for (int i = 0; i < s_pm.nCells; i++) {
            if (s_pm.cells[i].state == perim::CELL_MOVE) nMove++;
            else if (s_pm.cells[i].state == perim::CELL_OCCUPIED) nOcc++;
        }
    }
    if (h.contact) {
        bool blink = (millis() / 300) & 1;
        tft.fillRect(x, y, w - 2, 44, blink ? RED : DKRED);
        tft.setFont(&fonts::Font2);
        tft.setTextColor(WHITE);
        tft.setTextDatum(textdatum_t::top_center);
        tft.drawString("CONTACT", x + w / 2 - 1, y + 2);
        tft.setFont(&fonts::Font0);
        if (h.perimeter && fv.eff == csi::field::ARM_DISARMED && !fv.walk) snprintf(b, sizeof(b), "disarmed: no alarm");
        else if (h.perimeter) snprintf(b, sizeof(b), "%s", h.trend > 0 ? "est. -> BASE" : h.trend < 0 ? "est. AWAY" : "est. on links");
        else snprintf(b, sizeof(b), "sig %s", h.trend > 0 ? "CLOSING" : h.trend < 0 ? "OPENING" : "STEADY");
        tft.drawString(b, x + w / 2 - 1, y + 20);
        bool locked = millis() - s_lockMs >= 600;
        if (nMove) snprintf(b, sizeof(b), "%s x%.1f MOVE", locked ? "LOCK" : "ACQ.", h.strength);
        else snprintf(b, sizeof(b), "%s x%.1f", locked ? "LOCK" : "ACQ.", h.strength);
        tft.drawString(b, x + w / 2 - 1, y + 31);
    } else if (h.lost) {  // a silent node is never shown as CLEAR
        bool blink = (millis() / 300) & 1;
        tft.fillRect(x, y, w - 2, 44, blink ? RED : DKRED);
        tft.setFont(&fonts::Font2);
        tft.setTextColor(WHITE);
        tft.setTextDatum(textdatum_t::top_center);
        tft.drawString("NODE LOST", x + w / 2 - 1, y + 2);
        tft.setFont(&fonts::Font0);
        snprintf(b, sizeof(b), "%d silent > %us", h.lost, (unsigned)(perim::kLostMs / 1000));
        tft.drawString(b, x + w / 2 - 1, y + 22);
    } else if (nMove || h.hot) {
        bool blink = (millis() / 220) & 1;
        tft.fillRect(x, y, w - 2, 44, blink ? ORANGE : DORANGE);
        tft.setFont(&fonts::Font2);
        tft.setTextColor(BG);
        tft.setTextDatum(textdatum_t::top_center);
        tft.drawString("MOVEMENT", x + w / 2 - 1, y + 2);
        tft.setFont(&fonts::Font0);
        snprintf(b, sizeof(b), "%s", nMove ? "grid cells lit" : "hot links");
        tft.drawString(b, x + w / 2 - 1, y + 22);
    } else if (nOcc) {
        tft.fillRect(x, y, w - 2, 44, DORANGE);
        tft.setFont(&fonts::Font2);
        tft.setTextColor(WHITE);
        tft.setTextDatum(textdatum_t::top_center);
        tft.drawString("OCCUPIED", x + w / 2 - 1, y + 2);
        tft.setFont(&fonts::Font0);
        tft.drawString("low motion est.", x + w / 2 - 1, y + 22);
    } else {
        tft.drawRect(x, y, w - 2, 44, GREY);
        tft.setFont(&fonts::Font2);
        tft.setTextColor(GREY, BG);
        tft.setTextDatum(textdatum_t::top_center);
        tft.drawString("CLEAR", x + w / 2 - 1, y + 12);
    }

    tft.setFont(&fonts::Font0);
    tft.setTextDatum(textdatum_t::top_left);
    tft.setTextColor(GREY, BG);
    if (h.perimeter) {
        const char* us = perim::unitLenSuffix(s_pm.units);
        const char* ua = perim::unitAreaSuffix(s_pm.units);
        if (s_pm.metricReady) {
            snprintf(b, sizeof(b), "A %.1f %s  P %.1f %s",
                     perim::toDispArea(s_pm.areaM2, s_pm.units), ua,
                     perim::toDispLen(s_pm.perimM, s_pm.units), us);
            tft.drawString(b, x, y + 56);
            tft.drawString(s_pm.metricCalibrated ? "est. +/- (RSSI/tape)" : "uncal. est. +/-", x, y + 66);
        } else {
            tft.drawString("range uncal. est.", x, y + 56);
            tft.drawString("CAL at a known dist", x, y + 66);
        }
        const char* vn = s_pm.view == perim::VIEW_LINKS ? "links" : s_pm.view == perim::VIEW_GRID ? "grid" : "both";
        snprintf(b, sizeof(b), "%s %s", s_pm.shape == perim::SHAPE_AUTO ? "auto" : perim::shapeName(s_pm.shape), vn);
        tft.drawString(b, x, y + 77);
        tft.drawString("grid approx./density", x, y + 87);
        tft.drawString("brg rel n1, not sense", x, y + 97);
        if (s_pm.waiting()) {
            tft.setTextColor(AMBER, BG);
            snprintf(b, sizeof(b), "waiting %d live", s_pm.liveCount());
            tft.drawString(b, x, y + 107);
            tft.setTextColor(GREY, BG);
        }
        const char* pl = s_hp == HP_IDLE ? "PLACE" : s_hp == HP_PICK ? "PICK.." : "TAP MAP";
        button(x, 156, 56, 22, s_pm.units == perim::UNIT_FT ? "FT" : "M", GREY);
        button(x + 60, 156, 54, 22, "VIEW", GREY);
        button(x, 184, 56, 24, pl, s_hp == HP_IDLE ? AMBER : RED, s_hp != HP_IDLE);
        button(x + 60, 184, 54, 24, "AUTO", GREY);
        button(x, 212, 114, 24, s_pm.liveCount()==1 ? "SOLO WIFI" : "REBASELINE", AMBER);
    } else {
        button(x, 212, 114, 24, "REBASELINE", AMBER);
    }
}

static void drawHud(const app::Snapshot& s) {
    static uint32_t lastMap = 0, lastPanel = 0;
    if (!s_hud.getBuffer()) {
        s_hud.setColorDepth(4);
        if (!s_hud.createSprite(kHudW, kHudH)) {
            tft.setTextColor(RED, BG);
            tft.drawString("HUD: out of memory", 10, 120);
            return;
        }
        s_hud.createPalette();
        hudPalette();
    }
    uint32_t now = millis();
    if (s_full || now - lastMap >= (uint32_t)kFrameMs) {
        lastMap = now;
        buildHud(s);
        drawHudMap();
    }
    if (s_full || now - lastPanel >= 300) {
        lastPanel = now;
        drawHudPanel(s);
    }
    tape(206, kHudY + 58 + 47, 110, s_h.strength);  // animated tape under the CONTACT/CLEAR block
}

static void touchHud(int x, int y) {
    const int px = 204;
    if (s_h.perimeter && hit(x, y, px, 156, 56, 22)) {
        app::perimSetUnits(app::perimUnits() == perim::UNIT_M ? perim::UNIT_FT : perim::UNIT_M);
    } else if (s_h.perimeter && hit(x, y, px + 60, 156, 54, 22)) {
        int v = ((int)app::perimView() + 1) % 3;
        app::perimSetView((perim::MapView)v);
    } else if (s_h.perimeter && hit(x, y, px, 184, 56, 24)) { s_hp = s_hp == HP_IDLE ? HP_PICK : HP_IDLE; s_hpSel = -1; }
    else if (s_h.perimeter && hit(x, y, px + 60, 184, 54, 24)) { app::perimRingLayout(); s_hp = HP_IDLE; }
    else if (hit(x, y, px, 212, 114, 24)) {
        if (s_h.perimeter && s_pm.liveCount()==1) {
            app::settings().mode=MODE_ROUTER;
            app::settingsApplyRestart();
        } else app::engineRebaseline();
    }
    else if (hit(x, y, kHudX, kHudY, kHudW, kHudH) && s_hp != HP_IDLE) {
        int mx = x - kHudX, my = y - kHudY;
        if (s_hp == HP_PICK) {
            int best = -1, bd = 18 * 18;
            for (int i = 0; i < s_h.nn; i++) {
                int dx = hx(s_h.n[i].x) - mx, dy = hy(s_h.n[i].y) - my;
                if (dx * dx + dy * dy < bd) { bd = dx * dx + dy * dy; best = i; }
            }
            if (best >= 0) { s_hpSel = best; s_hp = HP_MOVE; }
        } else if (s_hpSel >= 0 && s_hpSel < s_h.nn) {
            int ux = (mx - 10) * perim::kMapSize / (kHudW - 20), uy = (my - 10) * perim::kMapSize / (kHudH - 20);
            app::perimPlace(s_h.n[s_hpSel].id, ux, uy);
            s_hp = HP_PICK;  // pick the next one; tap PICK.. to finish
            s_hpSel = -1;
        }
    }
    s_full = true;
}

// ---------- public ----------
static void splashContent() {
    wordmark(8, 8, 2);
    tft.setFont(&fonts::Font0);
    tft.setTextColor(DIM);
    tft.setTextDatum(textdatum_t::top_right);
    tft.drawString("v" CSI_SENSE_VERSION, 312, 10);
    tft.drawRect(4, 34, 312, 152, DORANGE);  // frame with orange corner brackets
    for (int k = 0; k < 4; k++) {
        int x = k & 1 ? 315 : 4, y = k & 2 ? 185 : 34, dx = k & 1 ? -1 : 1, dy = k & 2 ? -1 : 1;
        tft.drawFastHLine(dx > 0 ? x : x - 13, y, 14, ORANGE);
        tft.drawFastVLine(x, dy > 0 ? y : y - 13, 14, ORANGE);
    }
    tft.setTextDatum(textdatum_t::middle_center);
    tft.setFont(&fonts::Font4);
    tft.setTextColor(ORANGE);
    tft.drawString("CYD-CSI-SENSE", 160, 74);
    tft.setFont(&fonts::Font2);
    tft.setTextColor(TEXT);
    tft.drawString("by JMSCNC", 160, 100);
    tft.setTextColor(RED);
    tft.drawString("Spin the stock. Read the signal.", 160, 124);
    // the "signal": grey where quiet, orange -> red where it swings
    for (int x = 40; x < 280; x++) {
        float t = (x - 40) / 240.0f, a = sinf(t * 3.14f);
        int y = 150 + (int)(8 * sinf(t * 18) * a);
        uint16_t c = ramp(a * 2.6f);
        tft.drawPixel(x, y, c);
        tft.drawPixel(x, y + 1, c);
    }
    tft.setFont(&fonts::Font0);
    tft.setTextColor(TEXT);
    tft.drawString("Copyright (C) 2026 Rev. J. Money / JMSCNC (jmscnc.com)", 160, 176);
    tft.setTextColor(GREY);
    tft.drawString("GPL-3.0-or-later, keep this attribution (see NOTICE.md)", 160, 196);
    tft.drawString("jmscnc.com  patreon.com/cw/jmscnc  x.com/stungod", 160, 208);
    tft.drawString("youtube.com/@revjmoney  buymeacoffee.com/revjmoney", 160, 220);
    tft.setTextColor(DIM);
    tft.drawString("for use in your own home only", 160, 232);
}

// boot / about screen with a scanline sweep: each 6 px band is revealed under an orange line
void splash() {
    static bool booted = false;
    if (!booted) {  // first call (boot): 1-bit animated wordmark, then the colour card
        booted = true;
        tft.setBrightness(255);
        retroBootSplash(csi::trip::kBootSplashMs + 400);
    }
    tft.fillScreen(BG);
    for (int y = 0; y < 240; y += 6) {
        tft.fillRect(0, y, 320, 6, BG);
        tft.setClipRect(0, y, 320, 6);
        splashContent();
        tft.clearClipRect();
        if (y + 6 < 240) {
            tft.drawFastHLine(0, y + 6, 320, ORANGE);
            if (y + 7 < 240) tft.drawFastHLine(0, y + 7, 320, DORANGE);
        }
        delay(12);  // ~0.5 s sweep
    }
    tft.fillRect(0, 234, 320, 6, BG);
    tft.setClipRect(0, 234, 320, 6);
    splashContent();
    tft.clearClipRect();
    s_full = true;
}

// only the open screen's sprite is allocated (waterfall 25 KB, HUD 20 KB)
static void spritesFor(Screen scr) {
    if (scr != SCR_WAVE && s_wf.getBuffer()) s_wf.deleteSprite();
    if (scr != SCR_HUD && s_hud.getBuffer()) s_hud.deleteSprite();
    if (scr == SCR_WAVE && !s_wf.getBuffer()) {
        s_wf.setColorDepth(4);
        if (s_wf.createSprite(kWfW, kWfH)) {
            s_wf.createPalette();
            heatPalette();
            s_wf.fillScreen(0);
        }
    }
}

void begin() {
    s_full = true;
    nodeUiBegin();
}

// ---- ui::loop helpers ----

// a new touch (pen down edge) on the colour UI: tabs, then the open screen
static void loopTouch(int tx, int ty, const app::Snapshot& s) {
    if (ty < kTabH) {
        int t = tx / (320 / SCR_COUNT);
        if (t >= 0 && t < SCR_COUNT && t != s_scr) { s_scr = (Screen)t; s_zu = ZU_IDLE; s_scanOpen = false; s_slotsOpen = false; s_hp = HP_IDLE; }
        s_full = true;
    } else if (s_scr == SCR_WAVE) {
        s_wfLink = (s_wfLink + 1) % kNumLinks;
        s_wfSeq = 0;
        s_full = true;
    } else if (s_scr == SCR_HUD) touchHud(tx, ty);
    else if (s_scr == SCR_ZONES) touchZones(tx, ty, s);
    else if (s_scr == SCR_FIELD) { if (fieldUiTouch(tx, ty)) s_full = true; }
    else if (s_scr == SCR_SETUP) touchSetup(tx, ty);
}

// retro (1-bit) HUD: 100 x 90 map area inside the 160 x 120 frame
static inline int retroX(float u) { return 4 + (int)(u * 100 / perim::kMapSize); }
static inline int retroY(float u) { return 22 + (int)(u * 90 / perim::kMapSize); }

// title + shape / perimeter line (or "waiting")
static void retroHudHeader(csi::bitbit::BitFb& f) {
    using namespace csi::bitbit;
    retroClear();
    fbFrame(f, 0, 0, 160, 120);
    fbText(f, 2, 2, "JMSCNC  PERIMETER", 1, true);
    if (s_pm.waiting()) {
        char wt[24];
        snprintf(wt, sizeof(wt), "waiting %d live", s_pm.liveCount());
        fbText(f, 2, 12, wt, 1, true);
        return;
    }
    char wt[28];
    const char* sh = s_pm.shape == perim::SHAPE_AUTO ? "auto" : perim::shapeName(s_pm.shape);
    if (s_pm.metricReady)
        snprintf(wt, sizeof(wt), "%s P%.1f%s", sh, perim::toDispLen(s_pm.perimM, s_pm.units), perim::unitLenSuffix(s_pm.units));
    else
        snprintf(wt, sizeof(wt), "%s uncal. est.", sh);
    fbText(f, 2, 12, wt, 1, true);
}

static void retroGridSquare(csi::bitbit::BitFb& f, uint32_t blink) {
    using namespace csi::bitbit;
    const perim::GridCfg& g = s_pm.grid;
    for (int i = 0; i < s_pm.nCells; i++) {
        const perim::GridCell& c = s_pm.cells[i];
        bool lit = c.state == perim::CELL_OCCUPIED || (c.state == perim::CELL_MOVE && blink);
        if (!lit && c.state != perim::CELL_IDLE) continue;
        if (g.kind != perim::GRID_SQUARE) continue;  // pie filled below
        int d = g.nDiv < 1 ? 1 : (int)g.nDiv;
        float x0 = g.minX, y0 = g.minY, x1 = g.maxX, y1 = g.maxY;
        if (x1 <= x0) { x0 = 0; x1 = perim::kMapSize; }
        if (y1 <= y0) { y0 = 0; y1 = perim::kMapSize; }
        float cw = (x1 - x0) / d, ch = (y1 - y0) / d;
        int rx = retroX(x0 + c.a * cw), ry = retroY(y0 + c.b * ch);
        int rw = retroX(x0 + (c.a + 1) * cw) - rx, rh = retroY(y0 + (c.b + 1) * ch) - ry;
        if (rw < 2) rw = 2;
        if (rh < 2) rh = 2;
        if (c.state == perim::CELL_IDLE) fbFrame(f, rx, ry, rw, rh);
        else if (lit) fbFill(f, rx, ry, rw, rh, true);
    }
}

static void retroGridPie(csi::bitbit::BitFb& f, uint32_t blink) {
    using namespace csi::bitbit;
    const perim::GridCfg& g = s_pm.grid;
    if (g.kind != perim::GRID_PIE) return;
    for (int i = 0; i < s_pm.nCells; i++) {
        const perim::GridCell& c = s_pm.cells[i];
        bool lit = c.state == perim::CELL_OCCUPIED || (c.state == perim::CELL_MOVE && blink);
        int W = g.nWedge < 1 ? 1 : (int)g.nWedge;
        int R = g.nRing < 1 ? 1 : (int)g.nRing;
        float maxR = hypotf(fmaxf(fabsf(g.minX - g.cx), fabsf(g.maxX - g.cx)),
                            fmaxf(fabsf(g.minY - g.cy), fabsf(g.maxY - g.cy)));
        if (maxR < 1) maxR = 1;
        float r0 = (c.b / (float)R) * maxR, r1 = ((c.b + 1) / (float)R) * maxR;
        float a0 = (c.a / (float)W) * 2 * 3.14159265f;
        float a1 = ((c.a + 1) / (float)W) * 2 * 3.14159265f;
        int ox = retroX(g.cx + r1 * cosf((a0 + a1) * 0.5f));
        int oy = retroY(g.cy + r1 * sinf((a0 + a1) * 0.5f));
        int ix = retroX(g.cx + r0 * cosf((a0 + a1) * 0.5f));
        int iy = retroY(g.cy + r0 * sinf((a0 + a1) * 0.5f));
        if (c.state == perim::CELL_IDLE) fbSet(f, ox, oy);
        else if (lit) fbLine(f, ix, iy, ox, oy, true);
    }
}

static void retroLinksNodes(csi::bitbit::BitFb& f) {
    using namespace csi::bitbit;
    for (int i = 0; i < s_h.nl && s_pm.view != perim::VIEW_GRID; i++) {
        int x0 = retroX(s_h.n[s_h.l[i].a].x), y0 = retroY(s_h.n[s_h.l[i].a].y);
        int x1 = retroX(s_h.n[s_h.l[i].b].x), y1 = retroY(s_h.n[s_h.l[i].b].y);
        fbLine(f, x0, y0, x1, y1, true);
    }
    for (int i = 0; i < s_h.nn; i++) {
        int x = retroX(s_h.n[i].x), y = retroY(s_h.n[i].y);
        if (s_h.n[i].kind == 1) fbFill(f, x - 2, y - 2, 5, 5, true);
        else if (s_h.n[i].kind == 3) fbFrame(f, x - 2, y - 2, 5, 5);
        else fbFill(f, x - 1, y - 1, 3, 3, true);
    }
}

// calm retro map frame: header, grid, links, nodes, mascot
static void retroHudMap(csi::bitbit::BitFb& f, bool lost) {
    using namespace csi::bitbit;
    retroHudHeader(f);
    if (s_pm.view != perim::VIEW_LINKS) {
        uint32_t blink = (millis() / 220) & 1;
        retroGridSquare(f, blink);
        retroGridPie(f, blink);
    }
    retroLinksNodes(f);
    retroMascot(f, 4 + (int)((millis() / 40) % 140), 112, millis());
    if (lost) retroPresent(BT_CRT);
    retroBlit();
}

// PERIMETER retro theme on the HUD tab: colour HUD underneath (same touch targets), then
// the 1-bit overlay: alert sequence on a real alarm / walk-test trip, else the calm map
static void drawRetroHud(const app::Snapshot& s) {
    drawHud(s);  // keep PLACE/AUTO hit targets in the same coordinates (color underlay)
    // 1-bit overlay of the same map, phosphor + scanlines, still animated
    using namespace csi::bitbit;
    BitFb& f = retroFb();
    static bool wasContact = false;
    static uint32_t contactSince = 0;
    static uint32_t critterSeed = 0;
    app::FieldView fv;
    app::fieldView(fv);
    // The full stick-figure / critter alert only plays for a real alarm (ARMED) or a
    // walk-test trip; DISARMED / QUIET keep the calm retro map.
    bool contact = s_h.contact && (fv.alarm || (fv.walk && fv.lastTripAgeMs < 4000));
    if (contact && !wasContact) critterSeed = esp_random() | 1;
    if (contact && !wasContact) contactSince = millis();
    bool lost = !contact && wasContact;
    if (lost) retroCapture();
    wasContact = contact;

    if (contact) {
        // Same stick-figure / alert-word sequence as a follower CYD node.
        retroTripSeqMix(millis() - contactSince, critterSeed);
        fbFill(f, 0, 0, 160, 12, false);
        fbText(f, 2, 2, "JMSCNC  PERIMETER", 1, true);
        fbHLine(f, 0, 160, 11);
        retroBlit();
    } else if (retroBusy() && !lost) {
        retroBlit();
    } else {
        retroHudMap(f, lost);
    }
}

static void drawScreen(const app::Snapshot& s) {
    switch (s_scr) {
        case SCR_HUD: drawHud(s); break;
        case SCR_WAVE: drawWave(s); break;
        case SCR_MOTION: drawMotion(s); break;
        case SCR_ZONES: drawZones(s); break;
        case SCR_FIELD: fieldUiDraw(s_full); break;
        case SCR_SETUP: drawSetup(s); break;
        default: break;
    }
    if (retroBusy()) retroBlit();
}

void loop() {
    static uint32_t lastDraw = 0;
    static bool wasDown = false;
    app::Snapshot s;
    app::engineSnapshot(s);
    app::fieldLoop();  // queued output config (PC_OUT / web) applied off the WiFi task

    // A CYD that is a perimeter follower (or still electing) shows the 1-bit node screen.
    if (s.mode == MODE_PERIMETER && app::perimActive() && !app::perimIsMaster()) {
        nodeUiSetEnabled(csi::perim::nodeDisplayOn());
        nodeUiLoop();
        return;
    }

    int tx, ty;
    bool down = boardTouch(tx, ty);
    if (fieldUiFullscreen()) {  // daylight test mode owns the panel
        fieldUiFullscreenLoop(down && !wasDown, tx, ty);
        wasDown = down;
        if (!fieldUiFullscreen()) s_full = true;
        else return;
    }
    if (down && !wasDown) loopTouch(tx, ty, s);
    wasDown = down;

    if (millis() - lastDraw < (uint32_t)kFrameMs && !s_full) return;
    lastDraw = millis();
    if (s_full) { spritesFor(s_scr); tft.fillScreen(BG); tabs(); }
    statusLine(s);
    if (s.mode == MODE_PERIMETER && app::perimTheme() == app::THEME_RETRO && s_scr == SCR_HUD) drawRetroHud(s);
    else drawScreen(s);
    s_full = false;
}

}  // namespace ui
