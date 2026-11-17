// SPDX-License-Identifier: GPL-3.0-or-later
// CYD-CSI-SENSE by JMSCNC, Copyright (C) 2026 Rev. J. Money / JMSCNC (jmscnc.com).
// Licensed GPL-3.0-or-later; keep this attribution (GPLv3 section 7(b), see NOTICE.md).
//
// Adapted from LFD3K-SM (panel_render.c / idle_show.c) and the CRT look of Axis Micro BBS,
// both by Rev. J. Money / JMSCNC (jmscnc.com), GPL-3.0-or-later with the section 7(b)
// attribution term. The mascot is original to CYD-CSI-SENSE (a walking "bug", not a
// direction-finding sweep).
#include "node_ui.h"

#include <Arduino.h>
#include <math.h>
#include <string.h>

#include "board.h"
#include "perim_base.h"
#include "perim_node.h"
#include "proto.h"
#include "tripwire_anim.h"
#include "field.h"

using namespace csi;
using namespace csi::bitbit;
using namespace csi::perim;

namespace ui {

static constexpr int kW = 160, kH = 120;
static uint8_t s_mem[fbBytes(kW, kH)];
static uint8_t s_from[fbBytes(kW, kH)];
static uint8_t s_to[fbBytes(kW, kH)];
static uint8_t s_out[fbBytes(kW, kH)];
static BitFb s_fb, s_fa, s_fbto, s_fout;
static bool s_inited = false, s_on = true;
static BitTrans s_tr = BT_CRT;
static uint32_t s_trStart = 0;
static bool s_trOn = false;

// Boot, alerts and normal screens share the board's fixed transfer tile.
static constexpr uint16_t kAmber = 0xFD20;  // #FF8C00
static constexpr uint16_t kDim = 0x6A00;    // dark amber for scanlines / dim text
static constexpr uint16_t kBlk = 0x0000;
static constexpr uint16_t kWhite = 0xFFFF, kLGrey = 0x9CD3;  // inverted (daylight) palette
static bool s_inv = false;
void retroSetInvert(bool inv) { s_inv = inv; }

void nodeUiBegin() {
    if (s_inited) return;
    fbInit(s_fb, s_mem, kW, kH);
    fbInit(s_fa, s_from, kW, kH);
    fbInit(s_fbto, s_to, kW, kH);
    fbInit(s_fout, s_out, kW, kH);
    s_inited = true;
}

BitFb& retroFb() {
    if (!s_inited) nodeUiBegin();
    return s_fb;
}
void retroClear() { fbClear(s_fb, false); }

void nodeUiSetEnabled(bool on) {
    s_on = on;
    tft.setBrightness(on ? 255 : 0);
    if (!on) {
        tft.fillScreen(kBlk);
    }
}
bool nodeUiEnabled() { return s_on; }

void retroMascot(BitFb& f, int x, int y, uint32_t nowMs) {
    // 7x5 walking bug: body + bobbing antenna. A mascot, not a bearing sweep.
    int step = (nowMs / 180) % 4;
    int bob = (step == 1 || step == 3) ? 1 : 0;
    int foot = (step >= 2) ? 1 : 0;
    // antenna
    fbSet(f, x + 3, y - 2 + bob);
    fbSet(f, x + 3, y - 1);
    // body
    fbFill(f, x + 1, y, 5, 3, true);
    fbSet(f, x, y + 1);
    fbSet(f, x + 6, y + 1);
    // legs
    fbSet(f, x + 1, y + 3);
    fbSet(f, x + 2, y + 3 + foot);
    fbSet(f, x + 4, y + 3 + !foot);
    fbSet(f, x + 5, y + 3);
}

void retroScanlineCrawl(BitFb& f, uint32_t nowMs) {
    fbScanlines(f, (nowMs / 80) & 1);
}

static void blitFb(const BitFb& f, uint32_t nowMs,bool boot=false,bool mono=false) {
    boardCancelUiFrame();
    int phase=(nowMs/80)&1;
    uint16_t* scan=boardScanBuffer();
    tft.startWrite();
    for(int y=0;y<kH;y++) {
        bool dim=((y+phase)&1)!=0;
        uint16_t on=s_inv?kBlk:(dim?kDim:kAmber);
        uint16_t off=s_inv?(dim?kLGrey:kWhite):kBlk;
        if(boot){
            off=kBlk;on=kWhite;
            if(!mono){
                auto channel=[](int p)->uint8_t{p%=768;return 32+(p<256?p:p<512?511-p:0)*223/255;};
                int phase=(nowMs/4+y*3)%768;
                on=lgfx::LovyanGFX::color565(channel(phase),channel((phase+256)%768),channel((phase+512)%768));
            }
        }
        int offset=(y&1)*kW*4;
        if(fbExpandRow2x(f,y,on,off,scan+offset,kW*4) && ((y&1) || y==kH-1)){
            tft.pushImage(0,(y/2)*4,kW*2,(y&1)?4:2,scan);
            tft.waitDMA();
        }
    }
    tft.endWrite();
}

void retroCapture() { memcpy(s_from, s_mem, sizeof(s_mem)); }

void retroPresent(BitTrans tr) {
    memcpy(s_to, s_mem, sizeof(s_mem));
    s_tr = tr;
    s_trStart = millis();
    s_trOn = true;
}

bool retroBusy() {
    return s_trOn && (millis() - s_trStart) < transMs(s_tr);
}

void retroRelease() {
    if(s_inited && !retroBusy()) {s_inited=false;s_trOn=false;}
}

void retroBlit() {
    if (!s_inited) nodeUiBegin();
    uint32_t now = millis();
    if (s_trOn) {
        uint32_t tau = now - s_trStart;
        fbTrans(s_fout, s_fa, s_fbto, s_tr, tau);
        if (tau >= transMs(s_tr)) {
            s_trOn = false;
            memcpy(s_mem, s_to, sizeof(s_mem));
        }
        blitFb(s_fout, now);
    } else {
        blitFb(s_fb, now);
    }
}

void retroTripSeq(uint32_t tMs) {
    if (!s_inited) nodeUiBegin();
    csi::trip::seqFrame(s_fb, s_fa, s_fbto, tMs);
}

void retroBootSplash(uint32_t durMs) {
    bool was = s_inited;
    if (!s_inited) nodeUiBegin();
    uint32_t t0 = millis();
    while (millis() - t0 < durMs) {
        uint32_t elapsed=millis()-t0;
        bool mono=app::perimTheme()==app::THEME_RETRO;
        csi::trip::bootSplash(s_fb,elapsed,"v" CSI_SENSE_VERSION);
        blitFb(s_fb,elapsed,true,mono);
        if(elapsed>=2000){
            tft.setFont(&fonts::efontCN_24);
            tft.setTextDatum(textdatum_t::middle_center);
            tft.setTextColor(mono?0xffff:0x07ff,0);
            tft.drawString("感美",160,87);
        }
        delay(16);
    }
    if (!was) {  // reset the temporary boot framebuffer state
        s_inited = false;
    }
}

void retroTripSeqMix(uint32_t tMs, uint32_t seed) {
    if (!s_inited) nodeUiBegin();
    csi::trip::seqFrameMix(s_fb, s_fa, s_fbto, tMs, seed);
}

// Big per-link bars for the daylight walk test on a follower (1.0 = trip line).
static void linkBars(BitFb& f, const LinkView* lv, int nl, int y0, const LayoutCache* lc) {
    char line[24];
    for (int i = 0; i < nl && i < 5; i++) {
        int y = y0 + i * 12;
        uint8_t num = 0;
        if (lc && lc->valid)
            for (int k = 0; k < lc->n; k++) if (lc->nodes[k].id == lv[i].id) num = lc->nodes[k].nodeNum;
        if (num) snprintf(line, sizeof(line), "n%u", num);
        else snprintf(line, sizeof(line), "%02X", lv[i].id & 0xff);
        fbText(f, 2, y + 1, line, 1, true);
        int w = (int)(lv[i].score / 3.f * 100);
        if (w > 100) w = 100;
        fbFrame(f, 26, y, 102, 9);
        fbFill(f, 27, y + 1, w, 7, true);
        fbVLine(f, 26 + 34, y - 1, y + 10);  // 1.0
        snprintf(line, sizeof(line), "%.1f", lv[i].score);
        fbText(f, 132, y + 1, line, 1, true);
    }
}

// ---------------- follower node screen ----------------
// nodeUiLoop gathers one frame of inputs (NodeFrame), then draws exactly one scene:
// trip sequence, calibration wizard, walk / test mode, disarmed calm, finishing a CRT
// transition, or the rotating idle pages (status / distances / bearings).

static bool s_wasTrip = false;
static uint32_t s_tripSince = 0;
static uint32_t s_tripSeed = 1;

struct NodeFrame {
    uint32_t now;
    NodeStats st;
    LinkView lv[kMaxNbr];
    int nl;
    float peak;
    int hot;
    float rssiSum;
    int rssiN;
    StateCache sc;
    bool haveSt;
    bool walk, disarmed, trip, untrip;
    const PState& ps() const { return sc.s; }
};

// display switched off: keep the backlight at 0 (re-asserted twice a second)
static void nodeUiDark() {
    static uint32_t last = 0;
    if (millis() - last > 500) {
        last = millis();
        tft.setBrightness(0);
    }
}

static void gatherLinks(NodeFrame& f) {
    f.nl = nodeLinks(f.lv, kMaxNbr);
    f.peak = 0;
    f.hot = 0;
    f.rssiSum = 0;
    f.rssiN = 0;
    for (int i = 0; i < f.nl; i++) {
        if (f.lv[i].score > f.peak) f.peak = f.lv[i].score;
        if (f.lv[i].score > 1.0f) f.hot++;
        if (f.lv[i].rssi < 0) { f.rssiSum += f.lv[i].rssi; f.rssiN++; }
    }
}

// Master field state (arm mode, walk test, alarm, wizard, invert). Without a fresh state
// (older master / bare-node master) fall back to the local link scores, as before.
static void gatherState(NodeFrame& f) {
    f.haveSt = nodeCopyState(f.sc) && f.now - f.sc.rxMs < 6000;
    const PState& ps = f.ps();
    retroSetInvert(f.haveSt && (ps.flags & SF_INVERT));
    f.walk = f.haveSt && (ps.flags & (SF_WALK | SF_TEST));
    f.disarmed = f.haveSt && ps.mode == csi::field::ARM_DISARMED && !f.walk;
    f.trip = f.haveSt ? (ps.flags & (SF_ALARM | SF_DISPLAY_TEST)) != 0 : f.peak > 1.0f;
    f.untrip = !f.trip && s_wasTrip;
    if (f.trip && !s_wasTrip) { s_tripSince = f.now; s_tripSeed = esp_random() | 1; }
    if (f.untrip && !(f.haveSt && (f.ps().flags&SF_COLOR))) retroCapture();
    s_wasTrip = f.trip;
}

// Stick-figure walk / catch / stumble, then every alert word blinks in and out with a
// varied transition. Display stays in motion the whole time.
static void sceneTrip(const NodeFrame& f) {
    retroTripSeqMix(f.now - s_tripSince, s_tripSeed);
    csi::trip::chrome(s_fb, f.st.nodeNum);
    retroBlit();
}

// calibration wizard prompts on the two nodes of the current pair
static bool wizardForMe(const NodeFrame& f) {
    const PState& ps = f.ps();
    return f.haveSt && ps.wizStep >= 1 && ps.wizStep <= 3 && (ps.wizA == f.st.id || ps.wizB == f.st.id);
}
static void sceneWizard(const NodeFrame& f) {
    const PState& ps = f.ps();
    retroClear();
    fbText(s_fb, 2, 2, "JMSCNC  CAL WIZARD", 1, true);
    fbHLine(s_fb, 0, kW, 11);
    bool meA = ps.wizA == f.st.id;
    const char* l1 = ps.wizStep == 1 ? (meA ? "STAND" : "WAIT") : ps.wizStep == 2 ? (meA ? "WALK TO" : "WALK TO") : "TAPE +";
    const char* l2 = ps.wizStep == 1 ? (meA ? "HERE" : "") : ps.wizStep == 2 ? (meA ? "THE OTHER" : "ME") : "CAL";
    bool blink = (f.now / 400) & 1;
    if (blink || ps.wizStep != 2) { fbTextC(s_fb, 30, l1, 3); fbTextC(s_fb, 58, l2, 3); }
    char line[32];
    snprintf(line, sizeof(line), "NODE %u  (%s)", f.st.nodeNum, meA ? "A" : "B");
    fbTextC(s_fb, 92, line, 1);
    fbTextC(s_fb, 104, "distances: est. +/-", 1);
    retroBlit();
}

// daylight walk test / test mode: big node number, per-link bars, flash on a trip
static void sceneWalk(const NodeFrame& f) {
    const PState& ps = f.ps();
    static uint16_t lastSeq = 0;
    static uint32_t flashUntil = 0;
    if (ps.alertSeq != lastSeq) {
        if (ps.alertKind == csi::field::AK_WALK) flashUntil = f.now + 400;
        lastSeq = ps.alertSeq;
    }
    retroClear();
    char line[32];
    snprintf(line, sizeof(line), "N%u", f.st.nodeNum);
    fbText(s_fb, 2, 2, line, 4, true);
    fbText(s_fb, 70, 4, (ps.flags & SF_WALK) ? "WALK TEST" : "TEST MODE", 1, true);
    fbText(s_fb, 70, 14, "no alarm", 1, true);
    if (ps.linkA) {
        bool me = ps.linkA == f.st.id || ps.linkB == f.st.id;
        snprintf(line, sizeof(line), "%s x%.1f", me ? "LAST: ME" : "LAST: other", ps.strengthx10 / 10.f);
        fbText(s_fb, 70, 24, line, 1, true);
    }
    LayoutCache lc2;
    bool hl = nodeCopyLayout(lc2);
    linkBars(s_fb, f.lv, f.nl, 40, hl ? &lc2 : nullptr);
    if (ps.lostN) {
        snprintf(line, sizeof(line), "NODE LOST x%u", ps.lostN);
        fbText(s_fb, 2, 108, line, 1, true);
    }
    if (f.now < flashUntil) {  // invert the whole frame: easy to see from across a yard
        for (size_t i = 0; i < sizeof(s_mem); i++) s_mem[i] = (uint8_t)~s_mem[i];
    }
    retroBlit();
}

// disarmed: calm idle (sleeping critter, slack wire), still always moving
static void sceneCalm(const NodeFrame& f) {
    const PState& ps = f.ps();
    retroClear();
    fbText(s_fb, 2, 2, "JMSCNC", 1, true);
    char line[32];
    snprintf(line, sizeof(line), "NODE %u", f.st.nodeNum);
    fbText(s_fb, kW - 2 - textW(line, 1), 2, line, 1, true);
    fbHLine(s_fb, 0, kW, 11);
    csi::trip::calmScene(s_fb, f.now, f.st.id);
    fbTextC(s_fb, 16, "DISARMED", 2);
    if (ps.lostN) {
        snprintf(line, sizeof(line), "NODE LOST x%u", ps.lostN);
        fbTextC(s_fb, 34, line, 1);
    }
    if (f.untrip) retroPresent(BT_CRT);
    retroBlit();
}

// idle pages rotate every 5 s with a varied transition; returns the page to draw
static int idlePage(uint32_t now) {
    static int page = 0;
    static uint32_t pageAt = 0;
    static const BitTrans kPageTr[] = {BT_CRT, BT_BLINDS, BT_WIPE, BT_IRIS, BT_PIXEL, BT_GLITCH};
    if (pageAt == 0) pageAt = now;
    bool turn = now - pageAt >= 5000;
    if (turn && !retroBusy()) {
        retroCapture();
        page = (page + 1) % 3;
        pageAt = now;
        retroPresent(kPageTr[(now / 5000) % 6]);
    }
    return page;
}

// the master's compact layout flood, as seen by this node (metres, estimates)
struct LayView {
    LayoutCache lc;
    bool have = false;
    bool row(uint16_t id, float& x, float& y) const {
        if (!have) return false;
        for (int k = 0; k < lc.n; k++)
            if (lc.nodes[k].id == id) { x = lc.nodes[k].xcm / 100.f; y = lc.nodes[k].ycm / 100.f; return true; }
        return false;
    }
    uint8_t num(uint16_t id) const {
        uint8_t n = 0;
        for (int k = 0; k < lc.n; k++)
            if (lc.nodes[k].id == id) n = lc.nodes[k].nodeNum;
        return n;
    }
};

// page 0: node number, role, neighbours, signal bars, activity bar, uptime
static void pageStatus(const NodeFrame& f) {
    const NodeStats& st = f.st;
    uint32_t now = f.now;
    char line[32];
    if (st.nodeNum) snprintf(line, sizeof(line), "NODE %u", st.nodeNum);
    else snprintf(line, sizeof(line), "NODE --");
    fbText(s_fb, 2, 14, line, 2, true);

    const char* role = !st.nodeNum && now < kElectListenMs + 1000 ? "LISTENING.." : st.isMaster ? "MASTER" : "FOLLOWER";
    fbText(s_fb, 2, 32, role, 1, true);
    snprintf(line, sizeof(line), "id %04X", st.id);
    fbText(s_fb, 90, 32, line, 1, true);

    snprintf(line, sizeof(line), "NBRS %d", st.neighbors);
    fbText(s_fb, 2, 46, line, 1, true);
    snprintf(line, sizeof(line), "LINKS %d", f.nl);
    fbText(s_fb, 70, 46, line, 1, true);
    if (f.hot) {
        snprintf(line, sizeof(line), "HOT %d", f.hot);
        fbText(s_fb, 120, 46, line, 1, true);
    } else {
        fbText(s_fb, 120, 46, "QUIET", 1, true);
    }
    float r = f.rssiN ? f.rssiSum / f.rssiN : -90;
    int segs = (int)((r + 90) / 10);
    if (segs < 0) segs = 0;
    if (segs > 6) segs = 6;
    fbText(s_fb, 2, 58, "SIG", 1, true);
    for (int i = 0; i < 6; i++) {
        int bh = 3 + i * 2;
        int x = 28 + i * 8, y = 68 - bh;
        if (i < segs) fbFill(s_fb, x, y, 6, bh, true);
        else fbFrame(s_fb, x, y, 6, bh);
    }
    int breath = 20 + (int)(18 * (0.5f + 0.5f * sinf(now / 400.0f)));
    int fill = f.peak > 0 ? (int)(breath * (f.peak > 4 ? 1 : f.peak / 4)) : breath / 6;
    fbBar(s_fb, 80, 60, 70, 8, fill);

    uint32_t up = now / 1000;
    snprintf(line, sizeof(line), "UP %02u:%02u:%02u", (unsigned)(up / 3600), (unsigned)((up / 60) % 60),
             (unsigned)(up % 60));
    fbText(s_fb, 2, 96, line, 1, true);
    if ((now / 400) & 1) fbSet(s_fb, 2 + textW(line, 1) + 2, 102);
}

// page 1: estimated distance to each neighbour (layout distance when both have a row)
static void pageDist(const NodeFrame& f, const LayView& lay) {
    Units u = nodeUnits();
    const char* us = unitLenSuffix(u);
    RangeModel rm = lay.have ? lay.lc.range : RangeModel();
    float mxm = 0, mym = 0;
    bool haveMe = lay.row(f.st.id, mxm, mym);
    char line[32];
    fbText(s_fb, 2, 14, "DIST", 2, true);
    fbText(s_fb, 70, 20, rm.calibrated ? "est. +/-" : "uncal. est. +/-", 1, true);
    int row = 0;
    for (int i = 0; i < f.nl && row < 6; i++) {
        LinkRange lr = linkRange(f.st.id, f.lv[i].id, f.lv[i].rssi, rm, nullptr, 0);
        float px, py, d = 0;
        bool haveP = lay.row(f.lv[i].id, px, py);
        if (haveMe && haveP) d = sqrtf((px - mxm) * (px - mxm) + (py - mym) * (py - mym));
        else if (lr.valid) d = lr.meters;
        else continue;
        uint8_t num = lay.have ? lay.num(f.lv[i].id) : 0;
        if (num) snprintf(line, sizeof(line), "n%u  %.1f %s %s", num, toDispLen(d, u), us,
                          lr.tape ? "tape" : (lr.calibrated || (haveMe && haveP && rm.calibrated) ? "" : "+/-"));
        else snprintf(line, sizeof(line), "%04X %.1f %s", f.lv[i].id, toDispLen(d, u), us);
        fbText(s_fb, 2, 36 + row * 10, line, 1, true);
        row++;
    }
    if (!row) fbText(s_fb, 2, 36, "no ranges yet", 1, true);
}

// page 2: layout bearing to each neighbour, relative to node 1 (not a sensing direction)
static void pageBearing(const NodeFrame& f, const LayView& lay) {
    float mxm = 0, mym = 0;
    bool haveMe = lay.row(f.st.id, mxm, mym);
    char line[32];
    fbText(s_fb, 2, 14, "BRG", 2, true);
    fbText(s_fb, 60, 16, "rel n1, not sensing", 1, true);
    if (!haveMe) {
        fbText(s_fb, 2, 36, "waiting for layout", 1, true);
        return;
    }
    int row = 0;
    for (int i = 0; i < f.nl && row < 6; i++) {
        float px, py;
        if (!lay.row(f.lv[i].id, px, py)) continue;
        float ang = atan2f(py - mym, px - mxm) * 180.f / 3.14159265f - nodeOrient();
        while (ang < 0) ang += 360;
        while (ang >= 360) ang -= 360;
        uint8_t num = lay.num(f.lv[i].id);
        if (num) snprintf(line, sizeof(line), "n%u  %.0f deg", num, ang);
        else snprintf(line, sizeof(line), "%04X %.0f deg", f.lv[i].id, ang);
        fbText(s_fb, 2, 36 + row * 10, line, 1, true);
        row++;
    }
    if (!row) fbText(s_fb, 2, 36, "no neighbours yet", 1, true);
}

static void sceneIdle(const NodeFrame& f) {
    int page = idlePage(f.now);
    const PState& ps = f.ps();
    retroClear();
    fbText(s_fb, 2, 2, "JMSCNC", 1, true);
    if (f.haveSt) {
        const char* mw = csi::field::armName((csi::field::ArmMode)ps.mode);
        fbText(s_fb, kW - 2 - textW(mw, 1), 2, mw, 1, true);
    }
    fbHLine(s_fb, 0, kW, 11);

    LayView lay;
    lay.have = nodeCopyLayout(lay.lc);
    if (page == 0) pageStatus(f);
    else if (page == 1) pageDist(f, lay);
    else pageBearing(f, lay);

    int mx = 4 + (int)((f.now / 40) % (kW - 16));
    retroMascot(s_fb, mx, 110, f.now);
    if (f.haveSt && ps.lostN && ((f.now / 400) & 1)) {
        char ll[20];
        snprintf(ll, sizeof(ll), "NODE LOST x%u", ps.lostN);
        fbText(s_fb, 84, 112, ll, 1, true);
    } else fbText(s_fb, 110, 112, "CSI-SENSE", 1, true);

    if (f.untrip) retroPresent(BT_CRT);
    retroBlit();
}

// Full-color follower display, controlled by the master's continuously refreshed state.
static void sceneColor(const NodeFrame& f, bool test=false) {
    static uint32_t last=0;
    if(f.now-last<100) return;
    last=f.now;
    const uint16_t orange=0xfc60, red=0xf904, grey=0xc638, green=0x07e0;
    uiSurface().fillScreen(0);
    uiSurface().setTextDatum(textdatum_t::top_left);
    uiSurface().setFont(&fonts::Font2);
    uiSurface().setTextColor(orange,0);
    char b[64]; snprintf(b,sizeof(b),"S3NS3M31  NODE %u",f.st.nodeNum);
    uiSurface().drawString(b,8,4);
    bool trip=f.trip || test;
    uiSurface().fillRect(4,28,312,36,trip ? ((f.now/250)%2 ? red : 0x7800) : 0x1082);
    uiSurface().setTextColor(boardUiMonochrome() && trip ? 0 : 0xffff);
    uiSurface().setFont(&fonts::Font4);
    uiSurface().drawString(test ? "DISPLAY TEST" : trip ? "TRIPPED!" : "LINK HEALTH",10,32);
    uiSurface().setFont(&fonts::Font0);
    uiSurface().setTextColor(grey,0);
    snprintf(b,sizeof(b),"%s  master %04X  hops %u  CSI %u",f.st.isMaster?"CONTROL":"FOLLOWER",nodeMasterId(),f.st.hops,(unsigned)f.st.csi);
    uiSurface().drawString(b,8,70);
    int offset=f.nl>5 ? (f.now/4000)%f.nl : 0;
    for(int row=0;row<f.nl && row<5;row++) {
        const auto& l=f.lv[(row+offset)%f.nl]; int y=88+row*24;
        uiSurface().setTextColor(l.calibrated ? grey : orange,0);
        snprintf(b,sizeof(b),"%04X %4.0fdBm %4.1f/s",l.id,l.rssi,l.rate);
        uiSurface().drawString(b,8,y);
        float level=test ? 1.0f+0.8f*sinf(f.now/180.f+row) : l.score;
        int w=(int)(level*42); if(w<0)w=0; if(w>120)w=120;
        uiSurface().drawRect(190,y,122,14,grey);
        uiSurface().fillRect(191,y+1,w,12,level>1 ? red : green);
    }
    uiSurface().setTextColor(orange,0);
    uiSurface().drawString(f.haveSt ? "Display style set by control center" : "Waiting for control-center state",8,214);
    if(trip) { int x=8+(f.now/12)%290; uiSurface().fillCircle(x,231,4,red); }
}
void nodeUiDisplayTest(bool color) {
    if(!color && !s_inited) nodeUiBegin();
    NodeFrame f; f.now=millis(); f.st=nodeStats(); gatherLinks(f); gatherState(f);
    if(color) {boardBeginUiFrame(false);sceneColor(f,true);}
    else { retroTripSeqMix(f.now%25000,1); fbText(s_fb,2,110,"DISPLAY TEST",1,true); retroBlit(); }
}

void nodeUiLoop() {
    StateCache wakeState;
    bool wake=nodeCopyState(wakeState) && millis()-wakeState.rxMs<6000 && (wakeState.s.flags&SF_DISPLAY_TEST);
    if (!s_on && !wake) {boardCancelUiFrame(); nodeUiDark(); return; }
    if(wake) tft.setBrightness(255);
    NodeFrame f;
    f.now = millis();
    f.st = nodeStats();
    gatherLinks(f);
    gatherState(f);

    bool color=f.haveSt ? (f.ps().flags & SF_COLOR)!=0 : app::perimTheme()==app::THEME_COLOR;
    if(!color && !f.trip && (wizardForMe(f) || f.walk)) {
        if(!s_inited)nodeUiBegin();
        if(wizardForMe(f))sceneWizard(f);else sceneWalk(f);
        return;
    }
    if(color || !f.trip) {
        boardBeginUiFrame(!color);retroRelease();
        sceneColor(f,f.haveSt && (f.ps().flags&SF_DISPLAY_TEST));return;
    }
    if(!s_inited) nodeUiBegin();
    if (f.trip) { sceneTrip(f); return; }
    if (wizardForMe(f) && !retroBusy()) { sceneWizard(f); s_wasTrip = false; return; }
    if (f.walk && !retroBusy()) { sceneWalk(f); s_wasTrip = false; return; }
    if (f.disarmed && !retroBusy()) { sceneCalm(f); s_wasTrip = false; return; }
    // Leaving a trip: finish the CRT back to idle without overwriting the buffers.
    if (!f.trip && retroBusy() && !f.untrip) { retroBlit(); return; }
    sceneIdle(f);
}

}  // namespace ui
