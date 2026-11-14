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

void retroTripSeq(uint32_t tMs) {
    if (!s_inited) nodeUiBegin();
    csi::trip::seqFrame(s_fb, s_fa, s_fbto, tMs);
}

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
    static uint32_t tripSince = 0;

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
    bool untrip = !trip && wasTrip;
    if (trip && !wasTrip) tripSince = now;
    if (untrip) retroCapture();
    wasTrip = trip;

    char line[32];

    if (trip) {
        // Stick-figure walk / catch / stumble, then every alert word blinks in
        // and out with a varied transition. Display stays in motion the whole time.
        retroTripSeq(now - tripSince);
        csi::trip::chrome(s_fb, st.nodeNum);
        retroBlit();
        return;
    }

    // Leaving a trip: finish the CRT back to idle without overwriting the buffers.
    if (!trip && retroBusy() && !untrip) {
        retroBlit();
        return;
    }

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

    retroClear();
    fbText(s_fb, 2, 2, "JMSCNC", 1, true);
    fbHLine(s_fb, 0, kW, 11);

    LayoutCache lc;
    bool haveLay = nodeCopyLayout(lc);
    Units u = nodeUnits();
    const char* us = unitLenSuffix(u);
    auto findRow = [&](uint16_t id, float& x, float& y) -> bool {
        if (!haveLay) return false;
        for (int k = 0; k < lc.n; k++)
            if (lc.nodes[k].id == id) { x = lc.nodes[k].xcm / 100.f; y = lc.nodes[k].ycm / 100.f; return true; }
        return false;
    };
    float mxm = 0, mym = 0;
    bool haveMe = findRow(st.id, mxm, mym);
    RangeModel rm = haveLay ? lc.range : RangeModel();

    if (page == 0) {
        if (st.nodeNum) snprintf(line, sizeof(line), "NODE %u", st.nodeNum);
        else snprintf(line, sizeof(line), "NODE --");
        fbText(s_fb, 2, 14, line, 2, true);

        const char* role = !st.nodeNum && now < kElectListenMs + 1000 ? "LISTENING.." : st.isMaster ? "MASTER" : "FOLLOWER";
        fbText(s_fb, 2, 32, role, 1, true);
        snprintf(line, sizeof(line), "id %04X", st.id);
        fbText(s_fb, 90, 32, line, 1, true);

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
        int breath = 20 + (int)(18 * (0.5f + 0.5f * sinf(now / 400.0f)));
        int fill = peak > 0 ? (int)(breath * (peak > 4 ? 1 : peak / 4)) : breath / 6;
        fbBar(s_fb, 80, 60, 70, 8, fill);

        uint32_t up = now / 1000;
        snprintf(line, sizeof(line), "UP %02u:%02u:%02u", (unsigned)(up / 3600), (unsigned)((up / 60) % 60),
                 (unsigned)(up % 60));
        fbText(s_fb, 2, 96, line, 1, true);
        if ((now / 400) & 1) fbSet(s_fb, 2 + textW(line, 1) + 2, 102);
    } else if (page == 1) {
        fbText(s_fb, 2, 14, "DIST", 2, true);
        fbText(s_fb, 70, 20, rm.calibrated ? "est. +/-" : "uncal. est. +/-", 1, true);
        int row = 0;
        for (int i = 0; i < nl && row < 6; i++) {
            LinkRange lr = linkRange(st.id, lv[i].id, lv[i].rssi, rm, nullptr, 0);
            float px, py, d = 0;
            bool haveP = findRow(lv[i].id, px, py);
            if (haveMe && haveP) d = sqrtf((px - mxm) * (px - mxm) + (py - mym) * (py - mym));
            else if (lr.valid) d = lr.meters;
            else continue;
            uint8_t num = 0;
            if (haveLay) {
                for (int k = 0; k < lc.n; k++)
                    if (lc.nodes[k].id == lv[i].id) num = lc.nodes[k].nodeNum;
            }
            if (num) snprintf(line, sizeof(line), "n%u  %.1f %s %s", num, toDispLen(d, u), us,
                              lr.tape ? "tape" : (lr.calibrated || (haveMe && haveP && rm.calibrated) ? "" : "+/-"));
            else snprintf(line, sizeof(line), "%04X %.1f %s", lv[i].id, toDispLen(d, u), us);
            fbText(s_fb, 2, 36 + row * 10, line, 1, true);
            row++;
        }
        if (!row) fbText(s_fb, 2, 36, "no ranges yet", 1, true);
    } else {
        fbText(s_fb, 2, 14, "BRG", 2, true);
        fbText(s_fb, 60, 16, "rel n1, not sensing", 1, true);
        int row = 0;
        if (!haveMe) {
            fbText(s_fb, 2, 36, "waiting for layout", 1, true);
        } else {
            for (int i = 0; i < nl && row < 6; i++) {
                float px, py;
                if (!findRow(lv[i].id, px, py)) continue;
                float ang = atan2f(py - mym, px - mxm) * 180.f / 3.14159265f - nodeOrient();
                while (ang < 0) ang += 360;
                while (ang >= 360) ang -= 360;
                uint8_t num = 0;
                for (int k = 0; k < lc.n; k++)
                    if (lc.nodes[k].id == lv[i].id) num = lc.nodes[k].nodeNum;
                if (num) snprintf(line, sizeof(line), "n%u  %.0f deg", num, ang);
                else snprintf(line, sizeof(line), "%04X %.0f deg", lv[i].id, ang);
                fbText(s_fb, 2, 36 + row * 10, line, 1, true);
                row++;
            }
            if (!row) fbText(s_fb, 2, 36, "no neighbours yet", 1, true);
        }
    }

    int mx = 4 + (int)((now / 40) % (kW - 16));
    retroMascot(s_fb, mx, 110, now);
    fbText(s_fb, 110, 112, "CSI-SENSE", 1, true);

    if (untrip) retroPresent(BT_CRT);
    retroBlit();
}

}  // namespace ui
