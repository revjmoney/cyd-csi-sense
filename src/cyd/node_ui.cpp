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

// 4-bit 320x240 would be 38 KB; a 160x120 16-colour sprite is 9.6 KB and we scale in software.
static lgfx::LGFX_Sprite s_spr(&tft);
static constexpr uint16_t kAmber = 0xFD20;  // #FF8C00
static constexpr uint16_t kDim = 0x6A00;    // dark amber for scanlines / dim text
static constexpr uint16_t kBlk = 0x0000;

void nodeUiBegin() {
    if (s_inited) return;
    fbInit(s_fb, s_mem, kW, kH);
    fbInit(s_fa, s_from, kW, kH);
    fbInit(s_fbto, s_to, kW, kH);
    fbInit(s_fout, s_out, kW, kH);
    s_spr.setColorDepth(16);
    s_spr.createSprite(kW, kH);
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

static void blitFb(const BitFb& f, uint32_t nowMs) {
    if (!s_spr.getBuffer()) return;
    int phase = (nowMs / 80) & 1;
    for (int y = 0; y < kH; y++) {
        bool dim = ((y + phase) & 1) != 0;
        for (int x = 0; x < kW; x++) {
            bool on = fbGet(f, x, y);
            s_spr.drawPixel(x, y, on ? (dim ? kDim : kAmber) : kBlk);
        }
    }
    s_spr.pushRotateZoom(&tft, 160, 120, 0, 2.0f, 2.0f);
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

static const char* kAlert[3] = {"TRIPPED", "INTRUDER", "ALERT!!!"};

void nodeUiLoop() {
    if (!s_inited) nodeUiBegin();
    if (!s_on) {
        static uint32_t last = 0;
        if (millis() - last > 500) {
            last = millis();
            tft.setBrightness(0);
        }
        return;
    }
    uint32_t now = millis();
    static bool wasTrip = false;
    static uint32_t tripSince = 0, alertFlip = 0;
    static int alertI = 0;
    static BitTrans lastTr = BT_GLITCH;

    NodeStats st = nodeStats();
    LinkView lv[kMaxNbr];
    int nl = nodeLinks(lv, kMaxNbr);
    float peak = 0;
    int hot = 0;
    float rssiSum = 0;
    int rssiN = 0;
    for (int i = 0; i < nl; i++) {
        if (lv[i].score > peak) peak = lv[i].score;
        if (lv[i].score > 1.0f) hot++;
        if (lv[i].rssi < 0) { rssiSum += lv[i].rssi; rssiN++; }
    }
    bool trip = peak > 1.0f;
    if (trip && !wasTrip) {
        retroCapture();
        tripSince = now;
        lastTr = (BitTrans)((lastTr + 1) % BT_COUNT);
        // draw the alert frame into s_fb below, then present
    }
    if (!trip && wasTrip) {
        retroCapture();
        lastTr = BT_CRT;
    }
    wasTrip = trip;

    retroClear();
    // top brand
    fbText(s_fb, 2, 2, "JMSCNC", 1, true);
    fbHLine(s_fb, 0, kW, 11);
    char line[32];
    if (st.nodeNum) snprintf(line, sizeof(line), "NODE %u", st.nodeNum);
    else snprintf(line, sizeof(line), "NODE --");
    fbText(s_fb, 2, 14, line, 2, true);

    const char* role = !st.nodeNum && now < kElectListenMs + 1000 ? "LISTENING.." : st.isMaster ? "MASTER" : "FOLLOWER";
    fbText(s_fb, 2, 32, role, 1, true);
    snprintf(line, sizeof(line), "id %04X", st.id);
    fbText(s_fb, 90, 32, line, 1, true);

    if (trip) {
        if (now - alertFlip > 400) { alertFlip = now; alertI = (alertI + 1) % 3; }
        bool blink = (now / 200) & 1;
        fbFill(s_fb, 8, 44, 144, 28, blink);
        fbText(s_fb, (kW - textW(kAlert[alertI], 2)) / 2, 50, kAlert[alertI], 2, !blink);
    } else {
        snprintf(line, sizeof(line), "NBRS %d", st.neighbors);
        fbText(s_fb, 2, 46, line, 1, true);
        snprintf(line, sizeof(line), "LINKS %d", nl);
        fbText(s_fb, 70, 46, line, 1, true);
        if (hot) {
            snprintf(line, sizeof(line), "HOT %d", hot);
            fbText(s_fb, 120, 46, line, 1, true);
        } else {
            fbText(s_fb, 120, 46, "QUIET", 1, true);
        }
        // signal bars from mean RSSI (-90..-30)
        float r = rssiN ? rssiSum / rssiN : -90;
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
        // breathing "scope" of the peak score, LFD3K-SM style
        int breath = 20 + (int)(18 * (0.5f + 0.5f * sinf(now / 400.0f)));
        int fill = peak > 0 ? (int)(breath * (peak > 4 ? 1 : peak / 4)) : breath / 6;
        fbBar(s_fb, 80, 60, 70, 8, fill);
    }

    uint32_t up = now / 1000;
    snprintf(line, sizeof(line), "UP %02u:%02u:%02u", (unsigned)(up / 3600), (unsigned)((up / 60) % 60),
             (unsigned)(up % 60));
    fbText(s_fb, 2, 96, line, 1, true);
    if ((now / 400) & 1) fbSet(s_fb, 2 + textW(line, 1) + 2, 102);  // blinking cursor

    int mx = 4 + (int)((now / 40) % (kW - 16));
    retroMascot(s_fb, mx, 110, now);
    fbText(s_fb, 110, 112, "CSI-SENSE", 1, true);

    if (trip && tripSince == now) retroPresent(lastTr);
    else if (!trip && lastTr == BT_CRT && !retroBusy() && s_trOn == false) {
        // already handled
    }
    // crawl is built into the blit (dim alternate rows)
    retroBlit();
}

}  // namespace ui
