// SPDX-License-Identifier: GPL-3.0-or-later
// CYD-CSI-SENSE by JMSCNC, Copyright (C) 2026 Rev. J. Money / JMSCNC (jmscnc.com).
// Licensed GPL-3.0-or-later; keep this attribution (GPLv3 section 7(b), see NOTICE.md).
//
// 1-bit framebuffer helpers and screen transitions. Portable (host-tested). Drawing
// primitives (pixel, fill, frame, bar, 5x7 text) and the CRT / blinds / pixelate /
// glitch transitions are adapted from LFD3K-SM by Rev. J. Money / JMSCNC (jmscnc.com)
// (firmware/src/panel_render.c and firmware/src/idle_show.c), GPL-3.0-or-later with
// the same section 7(b) attribution term. The 5x7 face is src/common/font5x7.h, also
// from LFD3K-SM. Scanline / phosphor presentation follows the look of Axis Micro BBS
// CRT screens (same author, GPL-3.0-or-later). Rewritten here for a packed row-major
// bitmap of any size, not the 128x64 SSD1306 page format.
#pragma once
#include <stddef.h>
#include <stdint.h>

namespace csi {
namespace bitbit {

struct BitFb {
    uint8_t* p = nullptr;
    int w = 0, h = 0, stride = 0;  // stride = bytes per row, (w+7)/8
};

constexpr int fbStride(int w) { return (w + 7) / 8; }
constexpr size_t fbBytes(int w, int h) { return (size_t)fbStride(w) * (size_t)h; }

void fbInit(BitFb& f, uint8_t* p, int w, int h);
void fbClear(BitFb& f, bool on = false);
// Expand one packed row into two RGB565 rows at 2x scale, without a full-screen sprite.
bool fbExpandRow2x(const BitFb& f, int y, uint16_t on, uint16_t off, uint16_t* out, size_t pixels);
void fbSet(BitFb& f, int x, int y, bool on = true);
bool fbGet(const BitFb& f, int x, int y);
void fbFill(BitFb& f, int x, int y, int w, int h, bool on = true);
void fbFrame(BitFb& f, int x, int y, int w, int h);
void fbHLine(BitFb& f, int x0, int x1, int y, bool on = true);
void fbVLine(BitFb& f, int x, int y0, int y1, bool on = true);
void fbLine(BitFb& f, int x0, int y0, int x1, int y1, bool on = true);
void fbCircle(BitFb& f, int cx, int cy, int r, bool fill = false);
int textW(const char* t, int sc = 1);
// on=true lights pixels; on=false clears them (inverted text on a filled box)
void fbText(BitFb& f, int x, int y, const char* t, int sc = 1, bool on = true);
void fbTextC(BitFb& f, int y, const char* t, int sc = 1);
void fbBar(BitFb& f, int x, int y, int w, int h, int filled);  // frame + fill, LFD3K-SM style
// blank every other row; phase 0 or 1 picks which, so a 1-pixel crawl is animated
void fbScanlines(BitFb& f, int phase);

enum BitTrans : uint8_t { BT_CRT = 0, BT_BLINDS = 1, BT_PIXEL = 2, BT_GLITCH = 3, BT_WIPE = 4, BT_IRIS = 5, BT_COUNT = 6 };
const char* transName(BitTrans t);
uint32_t transMs(BitTrans t);  // duration
// Blend a into b over tau milliseconds. out, a, b must be the same size.
void fbTrans(BitFb& out, const BitFb& a, const BitFb& b, BitTrans t, uint32_t tauMs);
// Same, but the native transition is compressed into durMs (word blinks, snappy cuts).
void fbTransDur(BitFb& out, const BitFb& a, const BitFb& b, BitTrans t, uint32_t tauMs, uint32_t durMs);

// Murmur-style mix, same constants as LFD3K-SM panel_render / idle_show.
uint32_t mix(uint32_t v);
int clampi(int v, int lo, int hi);
int smooth(int u);  // smoothstep, u and result in 0..1024

}  // namespace bitbit
}  // namespace csi
