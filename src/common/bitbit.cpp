// SPDX-License-Identifier: GPL-3.0-or-later
// CYD-CSI-SENSE by JMSCNC, Copyright (C) 2026 Rev. J. Money / JMSCNC (jmscnc.com).
// Licensed GPL-3.0-or-later; keep this attribution (GPLv3 section 7(b), see NOTICE.md).
//
// Adapted from LFD3K-SM by Rev. J. Money / JMSCNC (jmscnc.com): panel_render.c primitives
// and idle_show.c transitions TR_CRT, TR_BLINDS, TR_PIXEL, TR_GLITCH (GPL-3.0-or-later,
// section 7(b) attribution). Rewritten for a packed row-major bitmap of any size.
#include "bitbit.h"

#include <string.h>

#include "font5x7.h"

namespace csi {
namespace bitbit {

bool fbExpandRow2x(const BitFb& f, int y, uint16_t on, uint16_t off, uint16_t* out, size_t pixels) {
    if(!out || !f.p || f.w<=0 || y<0 || y>=f.h || pixels<(size_t)f.w*4)return false;
    for(int x=0;x<f.w;x++) {
        uint16_t color=fbGet(f,x,y)?on:off;
        out[x*2]=out[x*2+1]=color;
        out[f.w*2+x*2]=out[f.w*2+x*2+1]=color;
    }
    return true;
}

uint32_t mix(uint32_t v) {
    v ^= v >> 16;
    v *= 0x7FEB352Du;
    v ^= v >> 15;
    v *= 0x846CA68Bu;
    v ^= v >> 16;
    return v;
}

int clampi(int v, int lo, int hi) { return v < lo ? lo : (v > hi ? hi : v); }

int smooth(int u) {
    u = clampi(u, 0, 1024);
    return u * u / 1024 * (3072 - 2 * u) / 1024;
}

void fbInit(BitFb& f, uint8_t* p, int w, int h) {
    f.p = p;
    f.w = w;
    f.h = h;
    f.stride = fbStride(w);
}

void fbClear(BitFb& f, bool on) {
    if (!f.p) return;
    memset(f.p, on ? 0xff : 0, fbBytes(f.w, f.h));
}

void fbSet(BitFb& f, int x, int y, bool on) {
    if (!f.p || x < 0 || y < 0 || x >= f.w || y >= f.h) return;
    uint8_t m = (uint8_t)(0x80u >> (x & 7));
    uint8_t* b = f.p + y * f.stride + (x >> 3);
    if (on) *b |= m;
    else *b = (uint8_t)(*b & ~m);
}

bool fbGet(const BitFb& f, int x, int y) {
    if (!f.p || x < 0 || y < 0 || x >= f.w || y >= f.h) return false;
    uint8_t m = (uint8_t)(0x80u >> (x & 7));
    return (f.p[y * f.stride + (x >> 3)] & m) != 0;
}

void fbFill(BitFb& f, int x, int y, int w, int h, bool on) {
    for (int j = 0; j < h; j++)
        for (int i = 0; i < w; i++) fbSet(f, x + i, y + j, on);
}

void fbFrame(BitFb& f, int x, int y, int w, int h) {
    if (w <= 0 || h <= 0) return;
    fbHLine(f, x, x + w, y);
    fbHLine(f, x, x + w, y + h - 1);
    fbVLine(f, x, y, y + h);
    fbVLine(f, x + w - 1, y, y + h);
}

void fbHLine(BitFb& f, int x0, int x1, int y, bool on) {
    if (x0 > x1) { int t = x0; x0 = x1; x1 = t; }
    for (int x = x0; x < x1; x++) fbSet(f, x, y, on);
}

void fbVLine(BitFb& f, int x, int y0, int y1, bool on) {
    if (y0 > y1) { int t = y0; y0 = y1; y1 = t; }
    for (int y = y0; y < y1; y++) fbSet(f, x, y, on);
}

void fbLine(BitFb& f, int x0, int y0, int x1, int y1, bool on) {
    int dx = x1 - x0, dy = y1 - y0;
    int sx = dx < 0 ? -1 : 1, sy = dy < 0 ? -1 : 1;
    dx = dx < 0 ? -dx : dx;
    dy = dy < 0 ? -dy : dy;
    int err = dx - dy, x = x0, y = y0;
    for (;;) {
        fbSet(f, x, y, on);
        if (x == x1 && y == y1) break;
        int e2 = 2 * err;
        if (e2 > -dy) { err -= dy; x += sx; }
        if (e2 < dx) { err += dx; y += sy; }
    }
}

void fbCircle(BitFb& f, int cx, int cy, int r, bool fill) {
    if (r < 0) return;
    int x = r, y = 0, err = 1 - r;
    while (x >= y) {
        if (fill) {
            fbHLine(f, cx - x, cx + x + 1, cy + y);
            fbHLine(f, cx - x, cx + x + 1, cy - y);
            fbHLine(f, cx - y, cx + y + 1, cy + x);
            fbHLine(f, cx - y, cx + y + 1, cy - x);
        } else {
            fbSet(f, cx + x, cy + y);
            fbSet(f, cx - x, cy + y);
            fbSet(f, cx + x, cy - y);
            fbSet(f, cx - x, cy - y);
            fbSet(f, cx + y, cy + x);
            fbSet(f, cx - y, cy + x);
            fbSet(f, cx + y, cy - x);
            fbSet(f, cx - y, cy - x);
        }
        y++;
        if (err < 0) err += 2 * y + 1;
        else { x--; err += 2 * (y - x) + 1; }
    }
}

// Next Unicode code point in a UTF-8 string. Advances p. Returns 0 at end.
static unsigned nextCp(const char*& p) {
    if (!p) return 0;
    unsigned char c = (unsigned char)*p;
    if (!c) return 0;
    p++;
    if (c < 0x80) return c;
    if ((c & 0xE0) == 0xC0) {
        unsigned char c1 = (unsigned char)*p;
        if ((c1 & 0xC0) == 0x80) {
            p++;
            unsigned cp = ((unsigned)(c & 0x1F) << 6) | (c1 & 0x3F);
            return cp >= 0x80 ? cp : (unsigned)'?';
        }
        return (unsigned)'?';
    }
    if ((c & 0xF0) == 0xE0) {
        unsigned char c1 = (unsigned char)*p;
        unsigned char c2 = c1 ? (unsigned char)p[1] : 0;
        if (c1 && (c1 & 0xC0) == 0x80 && (c2 & 0xC0) == 0x80) {
            p += 2;
            unsigned cp = ((unsigned)(c & 0x0F) << 12) | ((unsigned)(c1 & 0x3F) << 6) | (c2 & 0x3F);
            return cp >= 0x800 ? cp : (unsigned)'?';
        }
        return (unsigned)'?';
    }
    if ((c & 0xF8) == 0xF0) {
        while (((unsigned char)*p & 0xC0) == 0x80) p++;
        return (unsigned)'?';
    }
    return (unsigned)'?';
}

static const uint8_t* glyphCols(unsigned cp) {
    if (cp >= (unsigned)FONT_FIRST && cp <= (unsigned)FONT_LAST)
        return &font5x7[(cp - FONT_FIRST) * 5];
    for (int i = 0; i < FONT_EXT_N; i++)
        if (font5x7_ext[i].cp == (uint16_t)cp) return font5x7_ext[i].col;
    return &font5x7[('?' - FONT_FIRST) * 5];
}

int textW(const char* t, int sc) {
    if (!t || sc < 1) return 0;
    int n = 0;
    const char* p = t;
    while (nextCp(p)) n++;
    return n ? n * 6 * sc - sc : 0;
}

void fbText(BitFb& f, int x, int y, const char* t, int sc, bool on) {
    if (!t || sc < 1) return;
    const char* p = t;
    while (*p) {
        unsigned cp = nextCp(p);
        if (!cp) break;
        const uint8_t* g = glyphCols(cp);
        for (int col = 0; col < 5; col++)
            for (int row = 0; row < 7; row++)
                if (g[col] & (1u << row)) fbFill(f, x + col * sc, y + row * sc, sc, sc, on);
        x += 6 * sc;
    }
}

void fbTextC(BitFb& f, int y, const char* t, int sc) {
    fbText(f, (f.w - textW(t, sc)) / 2, y, t, sc, true);
}

void fbBar(BitFb& f, int x, int y, int w, int h, int filled) {
    fbFrame(f, x, y, w, h);
    fbFill(f, x + 1, y + 1, clampi(filled, 0, w > 2 ? w - 2 : 0), h > 2 ? h - 2 : 0, true);
}

void fbScanlines(BitFb& f, int phase) {
    int row = phase & 1;
    for (int y = row; y < f.h; y += 2) fbHLine(f, 0, f.w, y, false);
}

const char* transName(BitTrans t) {
    static const char* k[] = {"CRT", "BLINDS", "PIXEL", "GLITCH", "WIPE", "IRIS"};
    return t < BT_COUNT ? k[t] : "?";
}

uint32_t transMs(BitTrans t) {
    switch (t) {
        case BT_CRT: return 2100;
        case BT_BLINDS: return 2100;
        case BT_PIXEL: return 1640;
        case BT_GLITCH: return 1500;
        case BT_WIPE: return 1200;
        case BT_IRIS: return 1400;
        default: return 1500;
    }
}

static void squashInto(BitFb& out, const BitFb& src, int mid, int sy) {
    // sy 0..1024: 1024 = full height, 0 = collapsed onto mid
    fbClear(out, false);
    if (sy <= 0) return;
    for (int y = 0; y < src.h; y++) {
        int dy = mid + (y - mid) * sy / 1024;
        for (int x = 0; x < src.w; x++)
            if (fbGet(src, x, y)) fbSet(out, x, dy, true);
    }
}

static void trCrt(BitFb& out, const BitFb& a, const BitFb& b, int tau) {
    const int mid = out.h / 2;
    if (tau < 450) {
        int e = smooth(tau * 1024 / 450);
        squashInto(out, a, mid, 1024 - e);
        if (e > 800) fbHLine(out, 0, out.w, mid);
    } else if (tau < 800) {
        int hw = (out.w / 2) * (1024 - smooth((tau - 450) * 1024 / 350)) / 1024;
        fbClear(out, false);
        fbHLine(out, out.w / 2 - hw, out.w / 2 + hw + 1, mid);
    } else if (tau < 1300) {
        fbClear(out, false);
        fbHLine(out, out.w / 2 - 1, out.w / 2 + 2, mid);
        if (tau < 1200) fbHLine(out, out.w / 2 - 1, out.w / 2 + 2, mid - 1);
    } else if (tau < 1650) {
        int hw = (out.w / 2) * smooth((tau - 1300) * 1024 / 350) / 1024;
        fbClear(out, false);
        fbHLine(out, out.w / 2 - hw, out.w / 2 + hw + 1, mid);
    } else if (tau < 2100) {
        int e = smooth((tau - 1650) * 1024 / 450);
        squashInto(out, b, mid, e);
        if (e < 224) fbHLine(out, 0, out.w, mid);
    } else {
        memcpy(out.p, b.p, fbBytes(out.w, out.h));
    }
}

static void trBlinds(BitFb& out, const BitFb& a, const BitFb& b, int tau) {
    // 2 px slats close over a, then open onto b (LFD3K-SM TR_BLINDS)
    fbClear(out, false);
    int slats = (out.h + 1) / 2;
    for (int i = 0; i < slats; i++) {
        int pc = clampi((tau - i * 70) * 1024 / 300, 0, 1024);
        int po = clampi((tau - 1400 - i * 70) * 1024 / 300, 0, 1024);
        const BitFb* m;
        int top, bot;  // 0 dark, 1 lit, 2 item
        if (po > 0) {
            m = &b;
            top = po < 683 ? 1 : 2;
            bot = po < 341 ? 0 : 2;
        } else {
            m = &a;
            top = pc < 341 ? 2 : 1;
            bot = pc < 683 ? 2 : 0;
        }
        int rt = 2 * i, rb = 2 * i + 1;
        for (int x = 0; x < out.w; x++) {
            if (top == 1 || (top == 2 && fbGet(*m, x, rt))) fbSet(out, x, rt, true);
            if (bot == 2 && fbGet(*m, x, rb)) fbSet(out, x, rb, true);
        }
    }
}

static void drawPixelated(BitFb& out, const BitFb& src, int b) {
    fbClear(out, false);
    if (b <= 1) {
        memcpy(out.p, src.p, fbBytes(out.w, out.h));
        return;
    }
    for (int bx = 0; bx < out.w / b; bx++) {
        for (int by = 0; by * b < out.h; by++) {
            int n = 0, area = 0;
            for (int i = 0; i < b; i++)
                for (int j = 0; j < b && by * b + j < out.h; j++) {
                    area++;
                    n += fbGet(src, bx * b + i, by * b + j);
                }
            if (n > 0 && n * 10 >= area * 3)
                fbFill(out, bx * b, by * b, b, b, true);
        }
    }
}

static void trPixel(BitFb& out, const BitFb& a, const BitFb& b, int tau) {
    static const int AT[8] = {180, 380, 600, 900, 1200, 1420, 1640, 1 << 30};
    static const int B[8] = {1, 2, 4, 8, 8, 4, 2, 1};
    int i = 0;
    while (tau >= AT[i]) i++;
    drawPixelated(out, i < 4 ? a : b, B[i]);
}

static void trGlitch(BitFb& out, const BitFb& a, const BitFb& b, int tau) {
    if (tau >= 1500) {
        memcpy(out.p, b.p, fbBytes(out.w, out.h));
        return;
    }
    fbClear(out, false);
    uint32_t f = (uint32_t)tau / 70u;
    int pnew = tau * 1024 / 1500;
    int r = 0;
    for (uint32_t si = 0; r < out.h; si++) {
        uint32_t hh = mix(f * 0x9E3779B9u + si * 0x85EBCA6Bu + 0x611Cu);
        int hgt = 1 + (int)(hh % 6u);
        const BitFb* src = (int)((hh >> 4) % 1024u) < pnew ? &b : &a;
        int dx = ((hh >> 14) % 4u == 0u) ? 0 : (int)((hh >> 16) % 25u) - 12;
        int inv = (hh >> 26) % 6u == 0u;
        for (int rr = r; rr < r + hgt && rr < out.h; rr++)
            for (int x = 0; x < out.w; x++) {
                int bit = fbGet(*src, x - dx, rr);
                if (bit != inv) fbSet(out, x, rr, true);
            }
        r += hgt;
    }
}

static void trWipe(BitFb& out, const BitFb& a, const BitFb& b, int tau) {
    // Vertical bar sweeps left to right: B is revealed behind it.
    const int dur = 1200;
    int e = smooth(tau * 1024 / dur);
    int xCut = e * out.w / 1024;
    const int bar = 3;
    fbClear(out, false);
    for (int y = 0; y < out.h; y++) {
        for (int x = 0; x < out.w; x++) {
            if (x >= xCut && x < xCut + bar) fbSet(out, x, y, true);
            else if (x < xCut) {
                if (fbGet(b, x, y)) fbSet(out, x, y, true);
            } else if (fbGet(a, x, y)) {
                fbSet(out, x, y, true);
            }
        }
    }
}

static void trIris(BitFb& out, const BitFb& a, const BitFb& b, int tau) {
    // Circle of B grows from the centre, with a bright ring.
    const int dur = 1400;
    int e = smooth(tau * 1024 / dur);
    int maxr = (out.w + out.h) / 2 + 2;
    int r = e * maxr / 1024;
    int cx = out.w / 2, cy = out.h / 2;
    fbClear(out, false);
    for (int y = 0; y < out.h; y++) {
        for (int x = 0; x < out.w; x++) {
            int dx = x - cx, dy = y - cy;
            bool in = dx * dx + dy * dy <= r * r;
            if (fbGet(in ? b : a, x, y)) fbSet(out, x, y, true);
        }
    }
    if (r > 0) fbCircle(out, cx, cy, r, false);
}

void fbTransDur(BitFb& out, const BitFb& a, const BitFb& b, BitTrans t, uint32_t tauMs, uint32_t durMs) {
    if (!out.p || !a.p || !b.p) return;
    uint32_t nat = transMs(t);
    if (durMs == 0) durMs = nat;
    if (tauMs >= durMs) {
        memcpy(out.p, b.p, fbBytes(out.w, out.h));
        return;
    }
    int tau = (int)(((uint64_t)tauMs * nat) / durMs);
    switch (t) {
        case BT_CRT: trCrt(out, a, b, tau); break;
        case BT_BLINDS: trBlinds(out, a, b, tau); break;
        case BT_PIXEL: trPixel(out, a, b, tau); break;
        case BT_WIPE: trWipe(out, a, b, tau); break;
        case BT_IRIS: trIris(out, a, b, tau); break;
        default: trGlitch(out, a, b, tau); break;
    }
}

void fbTrans(BitFb& out, const BitFb& a, const BitFb& b, BitTrans t, uint32_t tauMs) {
    fbTransDur(out, a, b, t, tauMs, transMs(t));
}

}  // namespace bitbit
}  // namespace csi
