// SPDX-License-Identifier: GPL-3.0-or-later
// CYD-CSI-SENSE by JMSCNC, Copyright (C) 2026 Rev. J. Money / JMSCNC (jmscnc.com).
// Licensed GPL-3.0-or-later; keep this attribution (GPLv3 section 7(b), see NOTICE.md).
//
// FIELD tab (master CYD). Same device theme as ui.cpp: black, orange frames, light grey
// text, red for alerts. Test mode can flip to an inverted (white background) theme for
// direct sunlight. Every distance / RSSI figure shown here is an estimate ("est. ±").
#include "ui_field.h"

#include <Arduino.h>
#include <math.h>
#include <string.h>

#include "board.h"
#include "field_base.h"
#include "out_gpio.h"
#include "perim_base.h"
#include "perim_node.h"
#include "perimeter.h"

using namespace csi;
using namespace csi::field;

namespace ui {

extern perim::PerimMap& s_pm;  // ui.cpp's shared copy of the base map

static constexpr uint16_t rgb(uint8_t r, uint8_t g, uint8_t b) { return ((r & 0xF8) << 8) | ((g & 0xFC) << 3) | (b >> 3); }
static constexpr uint16_t BLK = 0x0000, ORANGE = rgb(255, 140, 0), DORANGE = rgb(120, 66, 0), TEXT = rgb(200, 200, 200),
                          DIM = rgb(100, 100, 100), GREY = rgb(150, 150, 150), RED = rgb(255, 32, 32),
                          DKRED = rgb(110, 8, 8), WHITE = rgb(255, 255, 255);
static constexpr int kTop = 40;  // below tabs (24) + status line (16)

enum FPage { FP_ARM, FP_TEST, FP_HEALTH, FP_CAL, FP_LOG, FP_COUNT };
static const char* kPages[FP_COUNT] = {"ARM", "TEST", "HEALTH", "CAL", "LOG"};
static FPage s_page = FP_ARM;
static bool s_full = false;      // daylight test mode
static bool s_inv = false;       // mirrors FieldView.invert while in test mode
static float s_dist = 0;         // wizard distance being edited (metres)
static int s_distPair = -1;
static uint32_t s_learnMs[] = {30000, 60000, 120000};
static int s_learnSel = 0;
static uint32_t s_flashUntil = 0;
static uint32_t s_lastSeenTrip = 0xffffffff;

static void button(int x, int y, int w, int h, const char* label, uint16_t fg = ORANGE, bool on = false,
                   const lgfx::IFont* font = &fonts::Font2, uint16_t bg = BLK) {
    uiSurface().fillRoundRect(x, y, w, h, 3, on ? fg : bg);
    uiSurface().drawRoundRect(x, y, w, h, 3, fg);
    uiSurface().setTextColor(on ? bg : (fg == ORANGE ? (bg == BLK ? TEXT : BLK) : fg));
    uiSurface().setTextDatum(textdatum_t::middle_center);
    uiSurface().setFont(font);
    uiSurface().drawString(label, x + w / 2, y + h / 2 + 1);
}
static bool hit(int tx, int ty, int x, int y, int w, int h) { return tx >= x && tx < x + w && ty >= y && ty < y + h; }

static void subTabs() {
    int w = 320 / FP_COUNT;
    for (int i = 0; i < FP_COUNT; i++) {
        bool on = i == s_page;
        uiSurface().fillRect(i * w, kTop, w - 2, 20, on ? DORANGE : BLK);
        uiSurface().drawRect(i * w, kTop, w - 2, 20, on ? ORANGE : DORANGE);
        uiSurface().setTextColor(on ? (boardUiMonochrome() ? BLK : WHITE) : GREY);
        uiSurface().setTextDatum(textdatum_t::middle_center);
        uiSurface().setFont(&fonts::Font2);
        uiSurface().drawString(kPages[i], i * w + w / 2 - 1, kTop + 11);
    }
}

static uint16_t modeColor(ArmMode m) { return m == ARM_ARMED ? RED : m == ARM_QUIET ? ORANGE : GREY; }

static void fmtAge(char* b, size_t n, uint32_t ms) {
    uint32_t s = ms / 1000;
    if (s < 100) snprintf(b, n, "%us", (unsigned)s);
    else if (s < 6000) snprintf(b, n, "%um", (unsigned)(s / 60));
    else snprintf(b, n, "%uh", (unsigned)(s / 3600));
}

static const char* numId(char* b, size_t n, uint8_t num, uint16_t id) {
    if (num) snprintf(b, n, "n%u", num);
    else snprintf(b, n, "%04X", id);
    return b;
}

// ---------------- ARM ----------------
static void drawArm(const app::FieldView& v) {
    const int y0 = kTop + 24;
    char b[64];
    uiSurface().setFont(&fonts::Font4);
    uiSurface().setTextDatum(textdatum_t::top_left);
    uiSurface().setTextColor(v.walk ? ORANGE : modeColor(v.eff), BLK);
    const char* big = v.walk ? "WALK TEST" : v.learning ? "LEARNING" : armName(v.eff);
    uiSurface().fillRect(0, y0, 320, 26, BLK);
    uiSurface().drawString(big, 6, y0);
    uiSurface().setFont(&fonts::Font0);
    uiSurface().setTextColor(GREY, BLK);
    if (v.schedMatch >= 0) snprintf(b, sizeof(b), "sched window %d%s", v.schedMatch + 1, v.overrideOn ? " (override)" : "");
    else snprintf(b, sizeof(b), v.schedOn ? (v.timeValid ? "outside windows" : "sched needs a clock") : "no schedule");
    uiSurface().drawString(b, 190, y0 + 2);
    if (v.timeValid) {
        char t[32];
        fmtTime(t, sizeof(t), v.epoch, v.tzMin, millis());
        snprintf(b, sizeof(b), "%s %s", t + 11, v.timeSrc);
    } else snprintf(b, sizeof(b), "clock: uptime only");
    uiSurface().drawString(b, 190, y0 + 13);

    bool d = v.manual == ARM_DISARMED, a = v.manual == ARM_ARMED, q = v.manual == ARM_QUIET;
    button(4, y0 + 30, 100, 40, "DISARM", GREY, d, &fonts::Font2);
    button(110, y0 + 30, 100, 40, "ARM", RED, a, &fonts::Font2);
    button(216, y0 + 30, 100, 40, "QUIET", ORANGE, q, &fonts::Font2);

    if (v.learning) snprintf(b, sizeof(b), "LEARN %us", (unsigned)(v.learnLeftMs / 1000 + 1));
    else snprintf(b, sizeof(b), "LEARN %us", (unsigned)(s_learnMs[s_learnSel] / 1000));
    button(4, y0 + 76, 100, 30, b, ORANGE, v.learning);
    button(110, y0 + 76, 30, 30, "T", GREY);  // cycle the learn window
    button(146, y0 + 76, 82, 30, v.walk ? "WALK ON" : "WALK", ORANGE, v.walk);
    button(234, y0 + 76, 82, 30, "CHIRP", GREY);

    uiSurface().fillRect(0, y0 + 112, 320, 240 - (y0 + 112), BLK);
    uiSurface().setFont(&fonts::Font0);
    uiSurface().setTextDatum(textdatum_t::top_left);
    uiSurface().setTextColor(GREY, BLK);
    if (v.learnedLinks >= 0) snprintf(b, sizeof(b), "learned %d links (keep the area empty while learning)", v.learnedLinks);
    else snprintf(b, sizeof(b), "LEARN: keep the area empty; sets per-link thresholds");
    uiSurface().drawString(b, 6, y0 + 114);
    OutCfg oc = outConfig();
    if (oc.pin >= 0) snprintf(b, sizeof(b), "output: GPIO %d %s%s (set on web / serial)", oc.pin, outKindName(oc.kind), oc.activeLow ? " low" : "");
    else snprintf(b, sizeof(b), "output: none (web: Outputs, or serial: out <pin> <kind>)");
    uiSurface().drawString(b, 6, y0 + 126);
    if (v.lastTripAgeMs != 0xffffffffu) {
        char na[8], nb[8], age[8];
        fmtAge(age, sizeof(age), v.lastTripAgeMs);
        snprintf(b, sizeof(b), "last trip %s-%s x%.1f  %s ago  events %u", numId(na, sizeof(na), v.lastNumA, v.lastA),
                 numId(nb, sizeof(nb), v.lastNumB, v.lastB), v.lastStrength, age, (unsigned)v.evTotal);
        uiSurface().setTextColor(v.alarm ? RED : TEXT, BLK);
        uiSurface().drawString(b, 6, y0 + 138);
    }
    if (v.lostN) {
        uiSurface().setTextColor((millis() / 300) & 1 ? RED : DKRED, BLK);
        snprintf(b, sizeof(b), "NODE LOST: %d unit(s) silent - see HEALTH", v.lostN);
        uiSurface().drawString(b, 6, y0 + 150);
    }
    if (v.alarm) {
        bool bl = (millis() / 300) & 1;
        uiSurface().fillRect(0, 226, 320, 14, bl ? RED : DKRED);
        uiSurface().setTextColor(boardUiMonochrome() ? BLK : WHITE);
        uiSurface().setTextDatum(textdatum_t::middle_center);
        uiSurface().drawString("ALARM: INTRUDER (tap DISARM to silence)", 160, 233);
    }
}

static bool touchArm(int x, int y, const app::FieldView& v) {
    const int y0 = kTop + 24;
    if (hit(x, y, 4, y0 + 30, 100, 40)) app::fieldArm(ARM_DISARMED);
    else if (hit(x, y, 110, y0 + 30, 100, 40)) app::fieldArm(ARM_ARMED);
    else if (hit(x, y, 216, y0 + 30, 100, 40)) app::fieldArm(ARM_QUIET);
    else if (hit(x, y, 4, y0 + 76, 100, 30)) {
        if (v.learning) app::perimLearnCancel();
        else app::perimLearn(s_learnMs[s_learnSel]);
    } else if (hit(x, y, 110, y0 + 76, 30, 30)) s_learnSel = (s_learnSel + 1) % 3;
    else if (hit(x, y, 146, y0 + 76, 82, 30)) app::fieldWalk(!v.walk);
    else if (hit(x, y, 234, y0 + 76, 82, 30)) app::fieldChirp(AK_TEST);
    else return false;
    return true;
}

// ---------------- HEALTH ----------------
static void drawHealth(const app::FieldView& v) {
    (void)v;
    if (app::perimActive()) app::perimCopy(s_pm);
    uint32_t now = millis();
    char b[64];
    int y = kTop + 24;
    uiSurface().fillRect(0, y, 320, 240 - y, BLK);
    uiSurface().setFont(&fonts::Font0);
    uiSurface().setTextDatum(textdatum_t::top_left);
    uiSurface().setTextColor(ORANGE, BLK);
    uiSurface().drawString("node  id    supply  rssi  seen  uptime    status", 4, y);
    y += 12;
    int row = 0;
    for (auto& n : s_pm.nodes) {
        if (!n.used || row >= 13) continue;
        char sup[10], rs[8], seen[8], up[12], st[12];
        if (n.vbat) snprintf(sup, sizeof(sup), "%.2fV", n.vbat / 1000.f);
        else snprintf(sup, sizeof(sup), "n/a");
        int r = n.id == s_pm.baseId ? 0 : s_pm.bestRssiOf(n.id);
        if (!r && n.rssiBest) r = n.rssiBest;
        if (r) snprintf(rs, sizeof(rs), "%d", r);
        else snprintf(rs, sizeof(rs), "--");
        bool self = n.id == s_pm.baseId;
        uint32_t ageMs = self ? 0 : (n.lastMs ? now - n.lastMs : 0xffffffff);
        if (!n.heard && !self) snprintf(seen, sizeof(seen), "--");
        else fmtAge(seen, sizeof(seen), ageMs);
        uint32_t us = self ? now / 1000 : n.hasHealth ? n.upS + (now - n.upAtMs) / 1000 : 0;
        if (self || n.hasHealth) snprintf(up, sizeof(up), "%02u:%02u:%02u", (unsigned)(us / 3600), (unsigned)(us / 60 % 60), (unsigned)(us % 60));
        else snprintf(up, sizeof(up), "n/a");
        uint16_t col = TEXT;
        if (n.lost) { snprintf(st, sizeof(st), "LOST"); col = (now / 300) & 1 ? RED : DKRED; }
        else if (!n.heard && !self) { snprintf(st, sizeof(st), "waiting"); col = DIM; }
        else if (!self && ageMs > 3000) { snprintf(st, sizeof(st), "stale"); col = ORANGE; }
        else snprintf(st, sizeof(st), self ? "master" : "ok");
        snprintf(b, sizeof(b), "%-5s %04X  %-6s  %-4s  %-4s  %-8s  %s", n.nodeNum ? (String("n") + n.nodeNum).c_str() : "--",
                 n.id, sup, rs, seen, up, st);
        uiSurface().setTextColor(col, BLK);
        uiSurface().drawString(b, 4, y + row * 12);
        row++;
    }
    uiSurface().setTextColor(DIM, BLK);
    snprintf(b, sizeof(b), "NODE LOST after %us silent. supply n/a = no divider wired.", (unsigned)(perim::kLostMs / 1000));
    uiSurface().drawString(b, 4, 228);
}

// ---------------- LOG ----------------
static void drawLog(const app::FieldView& v) {
    static Event ev[14];
    int n = app::fieldEvents(ev, 14);
    char b[64], t[32];
    int y = kTop + 24;
    uiSurface().fillRect(0, y, 320, 240 - y, BLK);
    uiSurface().setFont(&fonts::Font0);
    uiSurface().setTextDatum(textdatum_t::top_left);
    uiSurface().setTextColor(ORANGE, BLK);
    snprintf(b, sizeof(b), "events %u (newest first)  CSV + replay on the web", (unsigned)v.evTotal);
    uiSurface().drawString(b, 4, y);
    for (int i = 0; i < n; i++) {
        const Event& e = ev[i];
        if (e.epoch) {
            fmtTime(t, sizeof(t), e.epoch, v.tzMin, e.upMs);
            memmove(t, t + 11, 9);
        } else snprintf(t, sizeof(t), "+%lus", (unsigned long)(e.upMs / 1000));
        char na[8], nb[8];
        if (e.type == EV_TRIP || e.type == EV_WALK)
            snprintf(b, sizeof(b), "%-8.8s %-9s %s-%s x%.2f %s", t, evName(e.type), numId(na, sizeof(na), e.numA, e.a),
                     numId(nb, sizeof(nb), e.numB, e.b), e.x100 / 100.f, armName((ArmMode)e.mode));
        else if (e.type == EV_LOST || e.type == EV_BACK)
            snprintf(b, sizeof(b), "%-8.8s %-9s %s", t, evName(e.type), numId(na, sizeof(na), e.numA, e.a));
        else snprintf(b, sizeof(b), "%-8.8s %-9s", t, evName(e.type));
        uiSurface().setTextColor(e.type == EV_TRIP ? RED : e.type == EV_LOST ? ORANGE : TEXT, BLK);
        uiSurface().drawString(b, 4, y + 12 + i * 12);
    }
    if (!n) { uiSurface().setTextColor(DIM, BLK); uiSurface().drawString("no events yet", 4, y + 12); }
}

// ---------------- CAL wizard ----------------
static void drawCal(const app::FieldView& v) {
    int y = kTop + 24;
    char b[72];
    uiSurface().fillRect(0, y, 320, 240 - y, BLK);
    uiSurface().setTextDatum(textdatum_t::top_left);
    if (v.wiz == app::WZ_OFF || v.wiz == app::WZ_DONE) {
        uiSurface().setFont(&fonts::Font2);
        uiSurface().setTextColor(ORANGE, BLK);
        uiSurface().drawString(v.wiz == app::WZ_DONE ? "CALIBRATION WIZARD: all pairs done" : "CALIBRATION WIZARD", 6, y);
        uiSurface().setFont(&fonts::Font0);
        uiSurface().setTextColor(TEXT, BLK);
        uiSurface().drawString("Per pair: stand at node A, walk the line to B (checks", 6, y + 20);
        uiSurface().drawString("the tripwire), step aside, enter the tape distance, CAL.", 6, y + 31);
        uiSurface().drawString("CAL saves a tape override for the pair + one RSSI sample.", 6, y + 42);
        if (v.fitValid)
            snprintf(b, sizeof(b), "fit: %.1f dBm @1m  n %.2f  rms %.1f dB  (%d samples, est.)", v.fitRssi0, v.fitN, v.fitRms, v.calSamples);
        else snprintf(b, sizeof(b), "no CAL samples yet: ranges are uncal. est. +/-");
        uiSurface().setTextColor(GREY, BLK);
        uiSurface().drawString(b, 6, y + 58);
        button(6, y + 76, 150, 34, "START WIZARD", ORANGE);
        button(164, y + 76, 150, 34, "CLEAR SAMPLES", GREY);
        uiSurface().setTextColor(DIM, BLK);
        uiSurface().setFont(&fonts::Font0);
        uiSurface().drawString("Tape overrides per pair are also editable on the web.", 6, y + 120);
        return;
    }
    if (s_distPair != v.wizIdx) {
        s_distPair = v.wizIdx;
        s_dist = v.wizSuggestM > 0.1f ? roundf(v.wizSuggestM * 10.f) / 10.f : 3.0f;
    }
    char na[8], nb[8];
    numId(na, sizeof(na), v.wizNumA, v.wizA);
    numId(nb, sizeof(nb), v.wizNumB, v.wizB);
    uiSurface().setFont(&fonts::Font4);
    uiSurface().setTextColor(WHITE, BLK);
    snprintf(b, sizeof(b), "%s <-> %s", na, nb);
    uiSurface().drawString(b, 6, y);
    uiSurface().setFont(&fonts::Font2);
    uiSurface().setTextColor(GREY, BLK);
    if (v.wizDropped) snprintf(b, sizeof(b), "pair %d/%d +%d skipped", v.wizIdx + 1, v.wizN, v.wizDropped);
    else snprintf(b, sizeof(b), "pair %d/%d", v.wizIdx + 1, v.wizN);
    uiSurface().setTextDatum(textdatum_t::top_right);
    uiSurface().drawString(b, 314, y + 4);
    uiSurface().setTextDatum(textdatum_t::top_left);
    uiSurface().setTextColor(ORANGE, BLK);
    const char* step = v.wiz == app::WZ_STAND_A ? "1 STAND AT A" : v.wiz == app::WZ_WALK ? "2 WALK TO B" : "3 AT B: CAL";
    uiSurface().drawString(step, 6, y + 28);
    uiSurface().setFont(&fonts::Font0);
    uiSurface().setTextColor(TEXT, BLK);
    if (v.wiz == app::WZ_STAND_A) snprintf(b, sizeof(b), "Stand next to %s (its screen says STAND HERE). NEXT.", na);
    else if (v.wiz == app::WZ_WALK) snprintf(b, sizeof(b), "Walk the straight line to %s. NEXT when there.", nb);
    else snprintf(b, sizeof(b), "Step 1 m aside, tape %s-%s, set it, tap CAL.", na, nb);
    uiSurface().drawString(b, 6, y + 46);
    if (v.wiz == app::WZ_WALK)
        snprintf(b, sizeof(b), "link peak x%.2f  %s", v.wizPeak, v.wizTripped ? "TRIPPED - tripwire ok" : "not tripped yet");
    else if (v.wiz == app::WZ_AT_B)
        snprintf(b, sizeof(b), "RSSI %.1f dBm (%d samples, need 3)", v.wizRssi, v.wizSamples);
    else snprintf(b, sizeof(b), "%s", v.wizMsg);
    uiSurface().setTextColor(v.wiz == app::WZ_WALK && v.wizTripped ? ORANGE : GREY, BLK);
    uiSurface().drawString(b, 6, y + 58);
    // distance editor
    perim::Units u = app::perimUnits();
    snprintf(b, sizeof(b), "%.1f %s", perim::toDispLen(s_dist, u), perim::unitLenSuffix(u));
    button(6, y + 72, 40, 30, "-1");
    button(50, y + 72, 40, 30, "-.1");
    uiSurface().fillRect(94, y + 72, 130, 30, BLK);
    uiSurface().setFont(&fonts::Font4);
    uiSurface().setTextColor(WHITE, BLK);
    uiSurface().setTextDatum(textdatum_t::middle_center);
    uiSurface().drawString(b, 159, y + 88);
    button(228, y + 72, 40, 30, "+.1");
    button(272, y + 72, 40, 30, "+1");
    uiSurface().setFont(&fonts::Font0);
    uiSurface().setTextDatum(textdatum_t::top_left);
    uiSurface().setTextColor(DIM, BLK);
    snprintf(b, sizeof(b), "start value: %s", v.wizSuggestTape ? "tape" : v.wizSuggestM > 0 ? "RSSI est. +/-" : "default");
    uiSurface().drawString(b, 6, y + 106);
    button(6, y + 120, 70, 32, "BACK", GREY);
    button(82, y + 120, 70, 32, "SKIP", GREY);
    if (v.wiz == app::WZ_AT_B) button(158, y + 120, 82, 32, "CAL", RED);
    else button(158, y + 120, 82, 32, "NEXT", ORANGE);
    button(246, y + 120, 68, 32, "STOP", GREY);
}

static bool touchCal(int x, int y, const app::FieldView& v) {
    int y0 = kTop + 24;
    if (v.wiz == app::WZ_OFF || v.wiz == app::WZ_DONE) {
        if (hit(x, y, 6, y0 + 76, 150, 34)) { app::fieldWizStart(); s_distPair = -1; }
        else if (hit(x, y, 164, y0 + 76, 150, 34)) app::fieldCalClear();
        else return false;
        return true;
    }
    float step = app::perimUnits() == perim::UNIT_FT ? 0.3048f : 1.0f;
    if (hit(x, y, 6, y0 + 72, 40, 30)) s_dist -= step;
    else if (hit(x, y, 50, y0 + 72, 40, 30)) s_dist -= step / 10;
    else if (hit(x, y, 228, y0 + 72, 40, 30)) s_dist += step / 10;
    else if (hit(x, y, 272, y0 + 72, 40, 30)) s_dist += step;
    else if (hit(x, y, 6, y0 + 120, 70, 32)) app::fieldWizBack();
    else if (hit(x, y, 82, y0 + 120, 70, 32)) app::fieldWizSkip();
    else if (hit(x, y, 158, y0 + 120, 82, 32)) {
        if (v.wiz == app::WZ_AT_B) { if (app::fieldWizCal(s_dist)) s_distPair = -1; }
        else app::fieldWizNext();
    } else if (hit(x, y, 246, y0 + 120, 68, 32)) app::fieldWizStop();
    else return false;
    if (s_dist < 0.2f) s_dist = 0.2f;
    if (s_dist > 150.f) s_dist = 150.f;
    return true;
}

// ---------------- TEST (entry page) ----------------
static void drawTestEntry(const app::FieldView& v) {
    int y = kTop + 24;
    uiSurface().fillRect(0, y, 320, 240 - y, BLK);
    uiSurface().setFont(&fonts::Font2);
    uiSurface().setTextDatum(textdatum_t::top_left);
    uiSurface().setTextColor(ORANGE, BLK);
    uiSurface().drawString("DAYLIGHT TEST MODE", 6, y);
    uiSurface().setFont(&fonts::Font0);
    uiSurface().setTextColor(TEXT, BLK);
    uiSurface().drawString("Full screen, backlight 100%, big readouts, a bar per", 6, y + 20);
    uiSurface().drawString("link, flash + chirp on every trip in WALK (no alarm).", 6, y + 31);
    uiSurface().drawString("INVERT = black on white for direct sun (all CYD nodes).", 6, y + 42);
    button(6, y + 60, 148, 40, "START TEST", ORANGE);
    button(164, y + 60, 148, 40, v.invert ? "INVERT ON" : "INVERT OFF", GREY, v.invert);
    button(6, y + 108, 148, 34, v.walk ? "WALK ON" : "WALK OFF", ORANGE, v.walk);
    uiSurface().setTextColor(DIM, BLK);
    button(164,y+108,148,34,"TEST DISPLAYS",ORANGE);
    button(6,y+148,148,24,"TEST ALERTS",RED);
}
static bool touchTestEntry(int x, int y, const app::FieldView& v) {
    int y0 = kTop + 24;
    if (hit(x, y, 6, y0 + 60, 148, 40)) {
        s_full = true;
        app::fieldTest(true);
        tft.setBrightness(255);
    } else if (hit(x, y, 164, y0 + 60, 148, 40)) app::fieldInvert(!v.invert);
    else if (hit(x, y, 6, y0 + 108, 148, 34)) app::fieldWalk(!v.walk);
    else if (hit(x,y,164,y0+108,148,34)) app::fieldDisplayTest(false);
    else if (hit(x,y,6,y0+148,148,24)) app::fieldDisplayTest(true);
    else return false;
    return true;
}

// ---------------- full-screen daylight test ----------------
bool fieldUiFullscreen() { return s_full; }

void fieldUiFullscreenLoop(bool tapped, int tx, int ty) {
    static uint32_t lastDraw = 0;
    app::FieldView v;
    app::fieldView(v);
    uint32_t now = millis();
    s_inv = v.invert;
    uint16_t bg = s_inv ? WHITE : BLK, fg = s_inv ? BLK : WHITE, acc = s_inv ? rgb(170, 70, 0) : ORANGE,
             dim = s_inv ? rgb(90, 90, 90) : GREY, alarm = s_inv ? rgb(200, 0, 0) : RED;
    if (tapped) {
        if (ty < 44) { s_full = false; app::fieldTest(false); uiSurface().fillScreen(BLK); return; }
        if (hit(tx, ty, 4, 206, 100, 32)) app::fieldWalk(!v.walk);
        else if (hit(tx, ty, 110, 206, 100, 32)) app::fieldInvert(!v.invert);
        else if (hit(tx, ty, 216, 206, 100, 32)) app::fieldChirp(AK_TEST);
        lastDraw = 0;
    }
    // flash on each new trip edge (walk test) - the whole panel inverts for 350 ms
    if (v.lastTripAgeMs != 0xffffffffu) {
        uint32_t tripAt = now - v.lastTripAgeMs;
        if (s_lastSeenTrip != 0xffffffff && tripAt > s_lastSeenTrip + 200) s_flashUntil = now + 350;
        s_lastSeenTrip = tripAt;
    }
    bool flash = now < s_flashUntil && (v.walk || v.alarm);
    if (now - lastDraw < 120 && !flash) return;
    lastDraw = now;
    tft.setBrightness(255);  // daylight: max backlight while in test mode
    if (flash) { bg = v.walk ? acc : alarm; fg = s_inv ? BLK : WHITE; }
    uiSurface().fillScreen(bg);
    char b[64];
    // top bar: mode, big
    uiSurface().setTextDatum(textdatum_t::top_left);
    uiSurface().setFont(&fonts::Font4);
    uiSurface().setTextSize(1);
    uiSurface().setTextColor(v.alarm ? alarm : fg, bg);
    const char* big = v.alarm ? "INTRUDER" : v.walk ? "WALK TEST" : v.learning ? "LEARNING" : armName(v.eff);
    uiSurface().drawString(big, 6, 4);
    uiSurface().setFont(&fonts::Font2);
    uiSurface().setTextColor(dim, bg);
    uiSurface().setTextDatum(textdatum_t::top_right);
    uiSurface().drawString("tap here to exit", 314, 2);
    snprintf(b, sizeof(b), "%s", v.lostN ? "" : "all nodes heard");
    if (v.lostN) {
        uiSurface().setTextColor(alarm, bg);
        snprintf(b, sizeof(b), "NODE LOST x%d", v.lostN);
    }
    uiSurface().drawString(b, 314, 20);
    uiSurface().drawFastHLine(0, 42, 320, acc);
    // per-link bars (tuned score; 1.0 = trip line)
    if (app::perimActive()) app::perimCopy(s_pm);
    int row = 0;
    uiSurface().setTextDatum(textdatum_t::middle_left);
    for (auto& l : s_pm.links) {
        if (!l.used || row >= 6) continue;  // 6 rows: the LAST line sits at y 186
        int ia = s_pm.findNode(l.a), ib = s_pm.findNode(l.b);
        char na[8], nb[8];
        numId(na, sizeof(na), ia >= 0 ? s_pm.nodes[ia].nodeNum : 0, l.a);
        numId(nb, sizeof(nb), ib >= 0 ? s_pm.nodes[ib].nodeNum : 0, l.b);
        int y = 48 + row * 22;
        snprintf(b, sizeof(b), "%s-%s", na, nb);
        uiSurface().setFont(&fonts::Font2);
        uiSurface().setTextColor(fg, bg);
        uiSurface().drawString(b, 4, y + 9);
        const int bx = 70, bw = 196;
        float e = l.eff;
        int w = (int)(e / 3.f * bw);
        if (w > bw) w = bw;
        uiSurface().drawRect(bx, y + 1, bw, 17, dim);
        uiSurface().fillRect(bx + 1, y + 2, w > 1 ? w - 1 : 0, 15, l.trip ? alarm : acc);
        int tx1 = bx + bw / 3;  // the 1.0 trip line
        uiSurface().drawFastVLine(tx1, y - 1, 21, fg);
        snprintf(b, sizeof(b), "x%.1f", e);
        uiSurface().setTextColor(l.trip ? alarm : fg, bg);
        uiSurface().drawString(b, 272, y + 9);
        row++;
    }
    if (!row) {
        uiSurface().setFont(&fonts::Font4);
        uiSurface().setTextColor(dim, bg);
        uiSurface().setTextDatum(textdatum_t::middle_center);
        uiSurface().drawString("waiting for links", 160, 110);
    }
    // last trip, big
    uiSurface().setTextDatum(textdatum_t::top_left);
    uiSurface().setFont(&fonts::Font2);
    if (v.lastTripAgeMs != 0xffffffffu) {
        char na[8], nb[8], age[8];
        fmtAge(age, sizeof(age), v.lastTripAgeMs);
        snprintf(b, sizeof(b), "LAST %s-%s x%.1f  %s ago", numId(na, sizeof(na), v.lastNumA, v.lastA),
                 numId(nb, sizeof(nb), v.lastNumB, v.lastB), v.lastStrength, age);
        uiSurface().setTextColor(fg, bg);
        uiSurface().drawString(b, 4, 186);
    } else {
        uiSurface().setTextColor(dim, bg);
        uiSurface().drawString("no trips yet", 4, 186);
    }
    button(4, 206, 100, 32, v.walk ? "WALK ON" : "WALK", acc, v.walk, &fonts::Font2, bg);
    button(110, 206, 100, 32, v.invert ? "INV ON" : "INVERT", dim, v.invert, &fonts::Font2, bg);
    button(216, 206, 100, 32, "CHIRP", dim, false, &fonts::Font2, bg);
}

// ---------------- tab entry points ----------------
void fieldUiDraw(bool full) {
    static uint32_t last = 0;
    uint32_t now = millis();
    if (!full && now - last < 250) return;
    last = now;
    if (!app::perimActive()) {
        if (!full) return;
        uiSurface().fillRect(0, kTop, 320, 240 - kTop, BLK);
        uiSurface().setFont(&fonts::Font2);
        uiSurface().setTextColor(ORANGE, BLK);
        uiSurface().setTextDatum(textdatum_t::middle_center);
        uiSurface().drawString("FIELD tools need PERIMETER mode", 160, 120);
        uiSurface().setFont(&fonts::Font0);
        uiSurface().setTextColor(GREY, BLK);
        uiSurface().drawString("SETUP > MODE > PERIMETER > APPLY", 160, 140);
        return;
    }
    app::FieldView v;
    app::fieldView(v);
    if (full) { uiSurface().fillRect(0, kTop, 320, 240 - kTop, BLK); subTabs(); }
    switch (s_page) {
        case FP_ARM: drawArm(v); break;
        case FP_TEST: if (full) drawTestEntry(v); break;
        case FP_HEALTH: drawHealth(v); break;
        case FP_CAL: drawCal(v); break;
        case FP_LOG: if (full || now % 2000 < 250) drawLog(v); break;
        default: break;
    }
}

bool fieldUiTouch(int x, int y) {
    if (!app::perimActive()) return false;
    if (y >= kTop && y < kTop + 20) {
        int p = x / (320 / FP_COUNT);
        if (p >= 0 && p < FP_COUNT) s_page = (FPage)p;
        return true;
    }
    app::FieldView v;
    app::fieldView(v);
    switch (s_page) {
        case FP_ARM: return touchArm(x, y, v);
        case FP_TEST: return touchTestEntry(x, y, v);
        case FP_CAL: return touchCal(x, y, v);
        default: return false;
    }
}

}  // namespace ui
