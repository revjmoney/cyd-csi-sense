// SPDX-License-Identifier: GPL-3.0-or-later
// CYD-CSI-SENSE by JMSCNC, Copyright (C) 2026 Rev. J. Money / JMSCNC (jmscnc.com).
// Licensed GPL-3.0-or-later; keep this attribution (GPLv3 section 7(b), see NOTICE.md).
//
// Procedural 1-bit tripwire stick-figure + alert-word sequence. Line primitives
// and transitions from bitbit (LFD3K-SM, same author).
#include "tripwire_anim.h"

#include <math.h>
#include <stdio.h>
#include <string.h>

using namespace csi::bitbit;

namespace csi {
namespace trip {

static constexpr int kGround = 106;
static constexpr int kPostL = 52, kPostR = 132, kPostTop = 68;
static constexpr int kStringY = 94;
static constexpr int kStartX = -18, kHitX = 70;
static constexpr float kPi = 3.14159265f;

// Scene timeline (ms).
static constexpr uint32_t kContactMs = 1400;
static constexpr uint32_t kCatchMs = 700;     // 1400-2100: string bows with the shin
static constexpr uint32_t kStumbleMs = 700;   // 2100-2800: figure stumbles
static constexpr uint32_t kHoldMs = 200;      // 2800-3000: hold the stumble
static constexpr uint32_t kAnimMs = kContactMs + kCatchMs + kStumbleMs + kHoldMs;  // 3000
static constexpr uint32_t kSnapMs = 500;      // after the last word, string snaps back

// Word blink timing: in, hold, out. Snappy so the whole cycle stays watchable.
static constexpr uint32_t kWordIn = 420;
static constexpr uint32_t kWordHold = 240;
static constexpr uint32_t kWordOut = 420;
static constexpr uint32_t kFigToWord = 600;   // stick figure -> first word
static constexpr uint32_t kWordToSnap = 600;  // last word -> snap / reset

static const char* kAlerts[] = {
    "TRIPPED",                 // English
    "INTRUDER",                // English
    "ALERT!!!",                // English
    "ALARM!!!",                // German
    "ACHTUNG!",                // German
    "EINDRING\nLING!",        // German (wrapped: 13 glyphs won't fit at 2x)
    "ALERTA!!!",               // Spanish
    "\xC2\xA1INTRUSO!",      // Spanish ¡INTRUSO!
    "ACTIVO",                  // Spanish
    "EL WARNO",
    "DE LA ALARMO\nNO QUIETO!",
};
static constexpr int kNAlert = (int)(sizeof(kAlerts) / sizeof(kAlerts[0]));

// Varied transitions; adjacent edges never share a type.
static const BitTrans kEdgeTr[] = {
    BT_GLITCH,  // figure -> TRIPPED
    BT_BLINDS,  // TRIPPED out
    BT_CRT,     // INTRUDER in
    BT_PIXEL,   // INTRUDER out
    BT_WIPE,    // ALERT!!! in
    BT_IRIS,    // ALERT!!! out
    BT_GLITCH,  // ALARM!!! in
    BT_WIPE,    // ALARM!!! out
    BT_CRT,     // ACHTUNG! in
    BT_BLINDS,  // ACHTUNG! out
    BT_PIXEL,   // EINDRINGLING in
    BT_IRIS,    // EINDRINGLING out
    BT_GLITCH,  // ALERTA!!! in
    BT_WIPE,    // ALERTA!!! out
    BT_CRT,     // ¡INTRUSO! in
    BT_BLINDS,  // ¡INTRUSO! out
    BT_IRIS,    // ACTIVO in
    BT_PIXEL,   // ACTIVO out
    BT_WIPE,    // EL WARNO in
    BT_GLITCH,  // EL WARNO out
    BT_CRT,     // DE LA ALARMO in
    BT_IRIS,    // last word -> snap
};
static constexpr int kNEdge = (int)(sizeof(kEdgeTr) / sizeof(kEdgeTr[0]));

int alertCount() { return kNAlert; }
const char* alertWord(int i) { return (i >= 0 && i < kNAlert) ? kAlerts[i] : ""; }
uint32_t animSceneMs() { return kAnimMs; }

// Walk cycle keyframes. Angles are degrees from straight down, + toward +x
// (walking right). 8 poses, phase 0..256, last wraps to the first.
struct Key {
    int16_t lean, lThigh, lShin, rThigh, rShin, lArm, lFore, rArm, rFore, hipYoff;
};

static const Key kWalk[8] = {
    // 0: left foot contact, right toe-off
    {  2,  28,  16, -32,   8, -40, -22,  36,  58,  0 },
    // 32: left stance, right swinging through (knee bent)
    {  0,   8,   4, -10,  42, -22,  -8,  18,  46, -2 },
    // 64: passing, highest hip
    {  0,  -8,   0,  16,  50,  -4,   8,   4,  28, -3 },
    // 96: right about to land
    {  2, -28,   6,  30,  20,  30,  50, -28, -12, -1 },
    // 128: right contact (mirror of 0)
    {  2, -32,   8,  28,  16,  36,  58, -40, -22,  0 },
    // 160
    {  0, -10,  42,   8,   4,  18,  46, -22,  -8, -2 },
    // 192
    {  0,  16,  50,  -8,   0,   4,  28,  -4,   8, -3 },
    // 224: left about to land
    {  2,  30,  20, -28,   6, -28, -12,  30,  50, -1 },
};

// Catch / stumble keys, time in ms after contact.
struct TimedKey {
    uint16_t t;
    Key k;
};

static const TimedKey kHit[] = {
    {   0, {  4, -24,   8,  32,  14,  30,  48, -36, -16,  0 } },
    { 180, { 12, -12,   6,  30,   4,  55,  80, -30, -18,  1 } },
    { 360, { 22,   4,   8,  28,   0,  90, 120, -46, -28,  2 } },
    { 560, { 34,  28,  16,  26,  -2, 120, 150, -62, -40,  3 } },
    { 800, { 40,  36,  18,  24,  -4, 130, 155, -70, -48,  4 } },
    {1400, { 38,  34,  16,  24,  -2, 124, 148, -66, -44,  4 } },
};
static constexpr int kNHit = (int)(sizeof(kHit) / sizeof(kHit[0]));

struct Pose {
    float hx, hy, lean;
    float lThigh, lShin, rThigh, rShin;
    float lArm, lFore, rArm, rFore;
};

static float d2r(float d) { return d * (kPi / 180.f); }

static Key lerpKey(const Key& a, const Key& b, int u) {
    auto L = [&](int16_t x, int16_t y) -> int16_t {
        return (int16_t)(x + ((int)y - (int)x) * u / 1024);
    };
    Key o;
    o.lean = L(a.lean, b.lean);
    o.lThigh = L(a.lThigh, b.lThigh);
    o.lShin = L(a.lShin, b.lShin);
    o.rThigh = L(a.rThigh, b.rThigh);
    o.rShin = L(a.rShin, b.rShin);
    o.lArm = L(a.lArm, b.lArm);
    o.lFore = L(a.lFore, b.lFore);
    o.rArm = L(a.rArm, b.rArm);
    o.rFore = L(a.rFore, b.rFore);
    o.hipYoff = L(a.hipYoff, b.hipYoff);
    return o;
}

static Key walkKey(int phase /* 0..255 */) {
    phase &= 255;
    int slot = phase / 32, u = smooth((phase % 32) * 1024 / 32);
    return lerpKey(kWalk[slot], kWalk[(slot + 1) & 7], u);
}

static Key hitKey(uint32_t after) {
    if (after <= kHit[0].t) return kHit[0].k;
    for (int i = 0; i < kNHit - 1; i++) {
        if (after <= kHit[i + 1].t) {
            int span = kHit[i + 1].t - kHit[i].t;
            int u = span > 0 ? smooth((int)(after - kHit[i].t) * 1024 / span) : 1024;
            return lerpKey(kHit[i].k, kHit[i + 1].k, u);
        }
    }
    return kHit[kNHit - 1].k;
}

static Pose poseFromKey(const Key& k, float hx) {
    Pose p;
    p.hx = hx;
    p.hy = (float)(kGround - 24 + k.hipYoff);
    p.lean = d2r((float)k.lean);
    p.lThigh = d2r((float)k.lThigh);
    p.lShin = d2r((float)k.lShin);
    p.rThigh = d2r((float)k.rThigh);
    p.rShin = d2r((float)k.rShin);
    p.lArm = d2r((float)k.lArm);
    p.lFore = d2r((float)k.lFore);
    p.rArm = d2r((float)k.rArm);
    p.rFore = d2r((float)k.rFore);
    return p;
}

// Limb: angle 0 is straight down (+y), +angle swings toward +x.
static void limb(float x, float y, float ang, float len, float& ox, float& oy) {
    ox = x + sinf(ang) * len;
    oy = y + cosf(ang) * len;
}

static void lineF(BitFb& f, float x0, float y0, float x1, float y1) {
    fbLine(f, (int)lroundf(x0), (int)lroundf(y0), (int)lroundf(x1), (int)lroundf(y1), true);
}

struct FigPts {
    float hipX, hipY, neckX, neckY, headX, headY;
    float lKneeX, lKneeY, lAnkX, lAnkY, rKneeX, rKneeY, rAnkX, rAnkY;
    float lElbX, lElbY, lHndX, lHndY, rElbX, rElbY, rHndX, rHndY;
    float rShinMX, rShinMY;  // mid right shin (the trip contact)
};

static void figurePts(const Pose& p, FigPts& o) {
    const float torso = 18.f, thigh = 12.f, shin = 12.f, uarm = 10.f, farm = 10.f, head = 7.f;
    o.hipX = p.hx;
    o.hipY = p.hy;
    limb(p.hx, p.hy, kPi - p.lean, torso, o.neckX, o.neckY);  // up, +lean toward +x
    o.headX = o.neckX + sinf(p.lean) * 1.5f;
    o.headY = o.neckY - head;
    limb(p.hx, p.hy, p.lThigh, thigh, o.lKneeX, o.lKneeY);
    limb(o.lKneeX, o.lKneeY, p.lShin, shin, o.lAnkX, o.lAnkY);
    limb(p.hx, p.hy, p.rThigh, thigh, o.rKneeX, o.rKneeY);
    limb(o.rKneeX, o.rKneeY, p.rShin, shin, o.rAnkX, o.rAnkY);
    o.rShinMX = (o.rKneeX + o.rAnkX) * 0.5f;
    o.rShinMY = (o.rKneeY + o.rAnkY) * 0.5f;
    limb(o.neckX, o.neckY, p.lArm, uarm, o.lElbX, o.lElbY);
    limb(o.lElbX, o.lElbY, p.lFore, farm, o.lHndX, o.lHndY);
    limb(o.neckX, o.neckY, p.rArm, uarm, o.rElbX, o.rElbY);
    limb(o.rElbX, o.rElbY, p.rFore, farm, o.rHndX, o.rHndY);
}

static void drawFigure(BitFb& f, const FigPts& o) {
    // Head
    int hr = 5;
    fbCircle(f, (int)lroundf(o.headX), (int)lroundf(o.headY), hr, false);
    // a one-pixel "nose" in the walk direction
    fbSet(f, (int)lroundf(o.headX) + 5, (int)lroundf(o.headY), true);
    // torso, arms, legs
    lineF(f, o.hipX, o.hipY, o.neckX, o.neckY);
    lineF(f, o.neckX, o.neckY, o.lElbX, o.lElbY);
    lineF(f, o.lElbX, o.lElbY, o.lHndX, o.lHndY);
    lineF(f, o.neckX, o.neckY, o.rElbX, o.rElbY);
    lineF(f, o.rElbX, o.rElbY, o.rHndX, o.rHndY);
    lineF(f, o.hipX, o.hipY, o.lKneeX, o.lKneeY);
    lineF(f, o.lKneeX, o.lKneeY, o.lAnkX, o.lAnkY);
    lineF(f, o.hipX, o.hipY, o.rKneeX, o.rKneeY);
    lineF(f, o.rKneeX, o.rKneeY, o.rAnkX, o.rAnkY);
    // simple feet: a short forward dash at each ankle
    int lfx = (int)lroundf(o.lAnkX), lfy = (int)lroundf(o.lAnkY);
    int rfx = (int)lroundf(o.rAnkX), rfy = (int)lroundf(o.rAnkY);
    fbHLine(f, lfx, lfx + 4, lfy);
    fbHLine(f, rfx, rfx + 4, rfy);
}

static void drawPosts(BitFb& f) {
    // Left / right posts with a little base and insulator cap.
    fbVLine(f, kPostL, kPostTop, kGround + 1);
    fbVLine(f, kPostL - 1, kPostTop + 2, kGround + 1);
    fbHLine(f, kPostL - 4, kPostL + 4, kGround);
    fbFill(f, kPostL - 2, kPostTop, 5, 3, true);

    fbVLine(f, kPostR, kPostTop, kGround + 1);
    fbVLine(f, kPostR + 1, kPostTop + 2, kGround + 1);
    fbHLine(f, kPostR - 3, kPostR + 5, kGround);
    fbFill(f, kPostR - 2, kPostTop, 5, 3, true);

    // dashed ground
    for (int x = 0; x < f.w; x += 4) fbSet(f, x, kGround, true);
}

// Quadratic bezier polyline, 12 segments, plus a sine vibration along the normal.
static void drawString(BitFb& f, int x0, int y0, float cx, float cy, int x1, int y1, float vib) {
    const int N = 12;
    float px = (float)x0, py = (float)y0;
    for (int i = 1; i <= N; i++) {
        float t = (float)i / (float)N;
        float u = 1.f - t;
        float x = u * u * (float)x0 + 2.f * u * t * cx + t * t * (float)x1;
        float y = u * u * (float)y0 + 2.f * u * t * cy + t * t * (float)y1;
        // perpendicular offset for vibration, stronger in the middle
        if (vib != 0.f) {
            float dx = (float)x1 - (float)x0, dy = (float)y1 - (float)y0;
            float len = sqrtf(dx * dx + dy * dy);
            if (len < 1.f) len = 1.f;
            float nx = -dy / len, ny = dx / len;
            float env = sinf(t * kPi);  // 0 at posts, 1 in the middle
            x += nx * vib * env;
            y += ny * vib * env;
        }
        lineF(f, px, py, x, y);
        px = x;
        py = y;
    }
}

// Evaluate hip X / pose / string control at scene time (0..kAnimMs, or snap with
// t >= kAnimMs interpreted by the snap drawer).
static void evalAnim(uint32_t t, Pose& pose, FigPts& pts, bool& hasFig,
                     float& cx, float& cy, float& vib) {
    hasFig = true;
    float hx;
    Key key;
    if (t <= kContactMs) {
        float u = (float)t / (float)kContactMs;
        hx = (float)kStartX + ((float)kHitX - (float)kStartX) * u;
        // ~2.8 walk cycles over the approach
        int phase = (int)(t * 256 / 500);
        key = walkKey(phase);
        pose = poseFromKey(key, hx);
        figurePts(pose, pts);
        cx = (float)((kPostL + kPostR) / 2);
        cy = (float)kStringY;
        vib = 0.f;
        return;
    }

    uint32_t after = t - kContactMs;
    if (after > kCatchMs + kStumbleMs + kHoldMs) after = kCatchMs + kStumbleMs + kHoldMs;
    // slight lurch past the hit point
    float lurched = (float)kHitX + fminf(8.f, (float)after * 0.012f);
    key = hitKey(after);
    pose = poseFromKey(key, lurched);
    // add a little shake during the stumble so the hold isn't frozen
    if (after > kCatchMs) {
        float sh = sinf((float)after * 0.09f) * 1.2f;
        pose.hx += sh;
        pose.lArm += sinf((float)after * 0.11f) * 0.08f;
        pose.rArm -= sinf((float)after * 0.13f) * 0.06f;
    }
    figurePts(pose, pts);
    // string tracks the right shin, bows downward / forward
    cx = pts.rShinMX;
    cy = pts.rShinMY;
    if (cy < (float)kStringY) cy = (float)kStringY;
    float bow = fminf(14.f, 4.f + (float)after * 0.012f);
    if (cy < (float)kStringY + bow * 0.3f) cy = (float)kStringY + bow * 0.3f;
    float decay = 1.f;
    vib = decay * 2.4f * sinf((float)after * 0.22f);
}

static void drawSnapString(BitFb& f, uint32_t snapT, float fromX, float fromY) {
    // Midpoint springs back to the taut centre with a decaying overshoot.
    float u = (float)snapT / (float)kSnapMs;
    if (u > 1.f) u = 1.f;
    float midX = (float)((kPostL + kPostR) / 2);
    float midY = (float)kStringY;
    float e = expf(-3.6f * u);
    float osc = cosf(u * 12.f * kPi);
    float cx = midX + (fromX - midX) * e * osc;
    float cy = midY + (fromY - midY) * e * osc;
    float vib = 3.0f * e * sinf(u * 18.f * kPi);
    drawString(f, kPostL, kStringY, cx, cy, kPostR, kStringY, vib);
}

void animScene(BitFb& f, uint32_t sceneMs) {
    Pose pose;
    FigPts pts;
    bool hasFig = true;
    float cx, cy, vib;
    uint32_t t = sceneMs;
    if (t < kAnimMs) {
        evalAnim(t, pose, pts, hasFig, cx, cy, vib);
        drawPosts(f);
        drawString(f, kPostL, kStringY, cx, cy, kPostR, kStringY, vib);
        if (hasFig) drawFigure(f, pts);
    } else {
        // Snap: no figure, string springs back. Seed the bow from the last stumble.
        evalAnim(kAnimMs - 1, pose, pts, hasFig, cx, cy, vib);
        drawPosts(f);
        drawSnapString(f, t - kAnimMs, cx, cy);
    }
}

void wordCard(BitFb& f, const char* text) {
    fbClear(f, false);
    fbFrame(f, 4, 16, f.w - 8, f.h - 28);
    if (!text) return;

    // Count lines and measure the widest.
    const char* lines[4];
    int len[4];
    int n = 0;
    const char* p = text;
    while (*p && n < 4) {
        lines[n] = p;
        const char* e = p;
        while (*e && *e != '\n') e++;
        len[n] = (int)(e - p);
        n++;
        p = *e ? e + 1 : e;
    }
    int sc = 2;
    int maxW = 0;
    for (int i = 0; i < n; i++) {
        // temporary NUL-terminated measure
        char buf[24];
        int L = len[i] < 23 ? len[i] : 23;
        memcpy(buf, lines[i], (size_t)L);
        buf[L] = 0;
        int w = textW(buf, sc);
        if (w > maxW) maxW = w;
    }
    if (maxW > f.w - 16) sc = 1;

    int lineH = 7 * sc + 3;
    int blockH = n * lineH - 3;
    int y0 = (f.h - blockH) / 2 + 2;
    for (int i = 0; i < n; i++) {
        char buf[24];
        int L = len[i] < 23 ? len[i] : 23;
        memcpy(buf, lines[i], (size_t)L);
        buf[L] = 0;
        int w = textW(buf, sc);
        int x = (f.w - w) / 2;
        fbText(f, x, y0 + i * lineH, buf, sc, true);
    }
}

void chrome(BitFb& f, uint8_t nodeNum) {
    fbFill(f, 0, 0, f.w, 12, false);  // solid header bar so transitions don't show through
    fbText(f, 2, 2, "JMSCNC", 1, true);
    char line[16];
    if (nodeNum) snprintf(line, sizeof(line), "NODE %u", (unsigned)nodeNum);
    else snprintf(line, sizeof(line), "NODE --");
    int w = textW(line, 1);
    fbText(f, f.w - 2 - w, 2, line, 1, true);
    fbHLine(f, 0, f.w, 11);
}

// Timeline:
//   ANIM 0..kAnimMs
//   trans anim->word0   kFigToWord
//   hold word0          kWordHold
//   for i=1..N-1:
//      trans word{i-1}->blank  kWordOut
//      trans blank->word{i}    kWordIn
//      hold word{i}            kWordHold
//   trans word{N-1}->snap      kWordToSnap
//   SNAP                       kSnapMs
uint32_t seqPeriodMs() {
    return kAnimMs + kFigToWord + kWordHold
         + (uint32_t)(kNAlert - 1) * (kWordOut + kWordIn + kWordHold)
         + kWordToSnap + kSnapMs;
}

enum SegKind : uint8_t { SEG_ANIM, SEG_WORD, SEG_BLANK, SEG_SNAP, SEG_TRANS };

struct Seg {
    SegKind kind;
    int word;          // for WORD, or trans endpoints
    int wordB;         // trans destination word, or -1 blank, -2 anim, -3 snap
    BitTrans tr;
    uint32_t dur;
};

// Build the segment list once (tiny).
static void buildSegs(Seg* s, int& n, int cap) {
    n = 0;
    auto push = [&](SegKind k, int wa, int wb, BitTrans tr, uint32_t dur) {
        if (n >= cap) return;
        s[n].kind = k;
        s[n].word = wa;
        s[n].wordB = wb;
        s[n].tr = tr;
        s[n].dur = dur;
        n++;
    };
    int e = 0;
    push(SEG_ANIM, 0, 0, BT_CRT, kAnimMs);
    push(SEG_TRANS, -2, 0, kEdgeTr[e++], kFigToWord);         // anim -> word 0
    push(SEG_WORD, 0, 0, BT_CRT, kWordHold);
    for (int i = 1; i < kNAlert; i++) {
        push(SEG_TRANS, i - 1, -1, kEdgeTr[e++], kWordOut);    // word -> blank
        push(SEG_TRANS, -1, i, kEdgeTr[e++], kWordIn);         // blank -> word
        push(SEG_WORD, i, 0, BT_CRT, kWordHold);
    }
    push(SEG_TRANS, kNAlert - 1, -3, kEdgeTr[e++], kWordToSnap);  // last word -> snap
    push(SEG_SNAP, 0, 0, BT_CRT, kSnapMs);
    // e should equal kNEdge (22): 1 figure->word + 10*(out+in) + 1 word->snap.
    if (e != kNEdge) push(SEG_SNAP, 0, 0, BT_CRT, 0);  // keeps n in bounds if the table drifts
}

static void drawKind(BitFb& f, int kind, int word, uint32_t localMs) {
    fbClear(f, false);
    if (kind == SEG_ANIM || kind == -2) {
        animScene(f, localMs < kAnimMs ? localMs : (kAnimMs - 1));
    } else if (kind == SEG_SNAP || kind == -3) {
        animScene(f, kAnimMs + localMs);
    } else if (kind == SEG_WORD && word >= 0) {
        wordCard(f, kAlerts[word]);
    }
    // SEG_BLANK: already cleared
}

void seqFrame(BitFb& out, BitFb& scratchA, BitFb& scratchB, uint32_t tMs) {
    // 5 + 3*(N-1) segments: anim, fig->w0, hold w0, then (out,in,hold) per remaining word, word->snap, snap.
    Seg segs[8 + 3 * kNAlert];
    int n = 0;
    buildSegs(segs, n, (int)(sizeof(segs) / sizeof(segs[0])));
    uint32_t period = seqPeriodMs();
    uint32_t t = period ? (tMs % period) : 0;
    uint32_t acc = 0;
    for (int i = 0; i < n; i++) {
        if (t < acc + segs[i].dur) {
            uint32_t local = t - acc;
            const Seg& s = segs[i];
            if (s.kind != SEG_TRANS) {
                int k = (int)s.kind;
                uint32_t lt = local;
                if (s.kind == SEG_ANIM) lt = local;
                else if (s.kind == SEG_SNAP) lt = local;
                drawKind(out, k, s.word, lt);
            } else {
                // Source
                int srcKind = (s.word >= 0) ? (int)SEG_WORD : (s.word == -1 ? (int)SEG_BLANK : (s.word == -3 ? (int)SEG_SNAP : (int)SEG_ANIM));
                int dstKind = (s.wordB >= 0) ? (int)SEG_WORD : (s.wordB == -1 ? (int)SEG_BLANK : (s.wordB == -3 ? (int)SEG_SNAP : (int)SEG_ANIM));
                uint32_t srcT = 0, dstT = 0;
                if (srcKind == SEG_ANIM) srcT = kAnimMs - 1;
                if (dstKind == SEG_SNAP) dstT = 0;
                if (srcKind == SEG_SNAP) srcT = 0;
                if (dstKind == SEG_ANIM) dstT = 0;
                int srcWord = s.word >= 0 ? s.word : 0;
                int dstWord = s.wordB >= 0 ? s.wordB : 0;
                drawKind(scratchA, srcKind, srcWord, srcT);
                drawKind(scratchB, dstKind, dstWord, dstT);
                fbTransDur(out, scratchA, scratchB, s.tr, local, s.dur);
            }
            return;
        }
        acc += segs[i].dur;
    }
    // fallback: last snap frame
    drawKind(out, SEG_SNAP, 0, kSnapMs - 1);
}

}  // namespace trip
}  // namespace csi

// ======================================================================================
// Critters: cat, raccoon, ninja (field-test extras). Same posts, string and 3 s timeline.
// ======================================================================================
namespace csi {
namespace trip {

const char* critterName(Critter c) {
    switch (c) {
        case CR_CAT: return "cat";
        case CR_RACCOON: return "raccoon";
        case CR_NINJA: return "ninja";
        default: return "stick";
    }
}

Critter critterPick(uint32_t seed, uint32_t k) {
    if (seed == 0 && k == 0) return CR_STICK;
    uint32_t prev = (k == 0) ? 0xff : (uint32_t)critterPick(seed, k - 1);
    uint32_t c = mix(seed * 2654435761u + k * 40503u + 7u) % CR_COUNT;
    if (c == prev) c = (c + 1 + mix(seed ^ (k * 977u)) % (CR_COUNT - 1)) % CR_COUNT;
    return (Critter)c;
}

static void fillEllipse(BitFb& f, float cx, float cy, float rx, float ry, bool on = true) {
    int y0 = (int)floorf(cy - ry), y1 = (int)ceilf(cy + ry);
    for (int y = y0; y <= y1; y++) {
        float dy = (y - cy) / ry;
        if (dy * dy > 1.f) continue;
        float w = rx * sqrtf(1.f - dy * dy);
        fbHLine(f, (int)lroundf(cx - w), (int)lroundf(cx + w), y, on);
    }
}

static void bang(BitFb& f, int x, int y, uint32_t t) {  // "!" pop above a head
    if ((t / 160) & 1) return;
    fbVLine(f, x, y - 8, y - 3);
    fbVLine(f, x + 1, y - 8, y - 3);
    fbSet(f, x, y - 1);
    fbSet(f, x + 1, y - 1);
}

// ---- cat ----
// Approaches on four legs, chest meets the wire, sits and bats it with a front paw.
static void catScene(BitFb& f, uint32_t t, float& cx, float& cy, float& vib) {
    float hx;  // body centre x
    const float by = (float)kGround - 11.f;  // body centre y
    float paw = 0;  // 0..1 raised front paw
    bool sit = false;
    if (t <= kContactMs) hx = (float)kStartX + ((float)kHitX - 4.f - (float)kStartX) * t / (float)kContactMs;
    else { hx = (float)kHitX - 4.f; sit = t > kContactMs + 250; }
    uint32_t after = t > kContactMs ? t - kContactMs : 0;
    if (sit) paw = 0.5f + 0.5f * sinf((float)after * 0.018f);
    float gait = (float)t * 0.022f;
    // tail (sways while walking, puffed / upright once it has hit the wire)
    float sway = sinf((float)t * 0.006f) * 3.f;
    float tbx = hx - 8.f, tby = by - 1.f;
    float tex = tbx - 6.f + sway, tey = tby - (sit ? 13.f : 9.f);
    lineF(f, tbx, tby, tbx - 4.f, tby - 4.f);
    lineF(f, tbx - 4.f, tby - 4.f, tex, tey);
    if (sit) { lineF(f, tbx - 3.f, tby - 4.f, tex + 1.f, tey); lineF(f, tbx - 5.f, tby - 4.f, tex - 1.f, tey); }
    // body (sitting: haunch lower at the back)
    if (sit) { fillEllipse(f, hx - 3.f, by + 1.f, 6.f, 4.5f); fillEllipse(f, hx + 3.f, by - 2.f, 4.f, 4.f); }
    else fillEllipse(f, hx, by, 8.f, 3.5f);
    // head + ears + eye
    float hdx = hx + (sit ? 6.f : 9.f), hdy = by - (sit ? 8.f : 4.f);
    fillEllipse(f, hdx, hdy, 3.5f, 3.f);
    fbSet(f, (int)hdx - 2, (int)hdy - 4); fbSet(f, (int)hdx - 2, (int)hdy - 5); fbSet(f, (int)hdx - 1, (int)hdy - 4);
    fbSet(f, (int)hdx + 2, (int)hdy - 4); fbSet(f, (int)hdx + 2, (int)hdy - 5); fbSet(f, (int)hdx + 1, (int)hdy - 4);
    fbSet(f, (int)hdx + 1, (int)hdy - 1, false);  // eye
    fbHLine(f, (int)hdx + 3, (int)hdx + 6, (int)hdy + 1);  // whisker
    // legs
    int gy = kGround - 1;
    if (!sit) {
        for (int k = 0; k < 4; k++) {
            float lx = hx + (k < 2 ? 5.f : -5.f) + (k & 1 ? 1.5f : -1.5f);
            float ph = gait + (k == 0 || k == 3 ? 0.f : 3.14159f);
            float fx = lx + sinf(ph) * 3.f, fy = (float)gy - fmaxf(0.f, cosf(ph)) * 2.f;
            lineF(f, lx, by + 2.f, fx, fy);
        }
    } else {
        lineF(f, hx - 5.f, by + 4.f, hx - 4.f, (float)gy);
        lineF(f, hx + 1.f, by + 2.f, hx + 2.f, (float)gy);
        // batting paw: shoulder -> paw tip up near the wire
        float px = hx + 9.f, py = (float)kStringY + 1.f - paw * 7.f;
        lineF(f, hx + 4.f, by - 1.f, px, py);
        fbFill(f, (int)px, (int)py - 1, 2, 2, true);
        bang(f, (int)hdx, (int)hdy - 6, after);
    }
    // wire contact: chest on approach, then the paw drags it
    if (t <= kContactMs) { cx = (float)((kPostL + kPostR) / 2); cy = (float)kStringY; vib = 0; }
    else if (!sit) { cx = hx + 8.f; cy = (float)kStringY + 2.f; vib = 1.5f * sinf((float)after * 0.25f); }
    else { cx = hx + 9.f; cy = (float)kStringY + 1.f + (1.f - paw) * 3.f; vib = 2.0f * sinf((float)after * 0.3f); }
}

// ---- raccoon ----
// Waddles in, belly catches the wire, rolls over onto its back, feet kicking, dizzy stars.
static void raccoonScene(BitFb& f, uint32_t t, float& cx, float& cy, float& vib) {
    uint32_t after = t > kContactMs ? t - kContactMs : 0;
    float hx = t <= kContactMs ? (float)kStartX + ((float)kHitX - 2.f - (float)kStartX) * t / (float)kContactMs
                               : (float)kHitX - 2.f + fminf(6.f, (float)after * 0.01f);
    float bob = t <= kContactMs ? fabsf(sinf((float)t * 0.012f)) * 1.5f : 0.f;
    float by = (float)kGround - 10.f - bob;
    float roll = after < 500 ? (float)after / 500.f : 1.f;  // 0 upright .. 1 on its back
    if (t <= kContactMs) roll = 0;
    int gy = kGround - 1;
    // striped tail (behind)
    float tx0 = hx - 10.f, ty0 = by + (roll > 0.5f ? 1.f : 0.f);
    for (int k = 0; k < 4; k++) {
        float x = tx0 - k * 3.f, y = ty0 - k * 1.5f + sinf((float)t * 0.01f + k) * (roll > 0.5f ? 1.5f : 0.6f);
        if (k & 1) fillEllipse(f, x, y, 2.f, 2.f);
        else fbCircle(f, (int)x, (int)y, 2, false);
    }
    if (roll < 0.5f) {
        fillEllipse(f, hx, by, 9.f, 5.f);  // round body
        // head with mask
        float hdx = hx + 10.f, hdy = by - 3.f;
        fillEllipse(f, hdx, hdy, 4.f, 3.5f);
        fbSet(f, (int)hdx - 3, (int)hdy - 4); fbSet(f, (int)hdx + 2, (int)hdy - 4);  // ears
        fbHLine(f, (int)hdx - 3, (int)hdx + 3, (int)hdy - 1, false);  // mask band (cleared)
        fbSet(f, (int)hdx - 2, (int)hdy - 1, true); fbSet(f, (int)hdx + 2, (int)hdy - 1, true);  // eyes in the mask
        fbSet(f, (int)hdx + 5, (int)hdy + 1);  // nose
        float ph = (float)t * 0.02f;
        for (int k = 0; k < 4; k++) {
            float lx = hx + (k < 2 ? 5.f : -5.f);
            float fx = lx + sinf(ph + k * 1.6f) * 2.f;
            lineF(f, lx, by + 4.f, fx, (float)gy);
        }
    } else {
        // on its back: belly up, legs kicking up, head on the ground
        float bby = (float)kGround - 6.f;
        fillEllipse(f, hx, bby, 9.f, 4.f);
        fillEllipse(f, hx + 1.f, bby - 1.f, 5.f, 2.f, false);  // pale belly
        float hdx = hx + 11.f, hdy = (float)kGround - 4.f;
        fillEllipse(f, hdx, hdy, 3.5f, 3.f);
        fbHLine(f, (int)hdx - 3, (int)hdx + 3, (int)hdy, false);
        for (int k = 0; k < 4; k++) {
            float lx = hx + (k < 2 ? 5.f : -5.f);
            float kick = sinf((float)after * 0.03f + k * 1.3f) * 2.5f;
            lineF(f, lx, bby - 3.f, lx + kick, bby - 9.f);
        }
        // dizzy stars orbiting the head
        for (int k = 0; k < 3; k++) {
            float a = (float)after * 0.008f + k * 2.094f;
            int sx = (int)(hdx + cosf(a) * 7.f), sy = (int)(hdy - 7.f + sinf(a) * 2.f);
            fbSet(f, sx, sy); fbSet(f, sx - 1, sy); fbSet(f, sx + 1, sy); fbSet(f, sx, sy - 1); fbSet(f, sx, sy + 1);
        }
    }
    if (t <= kContactMs) { cx = (float)((kPostL + kPostR) / 2); cy = (float)kStringY; vib = 0; }
    else { cx = hx + 6.f; cy = (float)kStringY + 2.f + roll * 6.f; vib = 2.2f * (1.f - roll * 0.5f) * sinf((float)after * 0.22f); }
}

// ---- ninja ----
// Crouched sneak, a hop, the rear foot still snags the wire: stumble keys, hood, headband.
static void ninjaScene(BitFb& f, uint32_t t, float& cx, float& cy, float& vib) {
    Pose pose;
    FigPts pts;
    uint32_t after = t > kContactMs ? t - kContactMs : 0;
    if (t <= kContactMs) {
        float u = (float)t / (float)kContactMs;
        float hx = (float)kStartX + ((float)kHitX - (float)kStartX) * u;
        Key key = walkKey((int)(t * 256 / 700));  // slower, sneaky
        key.lean = (int16_t)(key.lean + 18);
        key.hipYoff = (int16_t)(key.hipYoff + 4);
        key.lArm = 70; key.lFore = 100; key.rArm = -30; key.rFore = 20;  // sneaking arms
        // the hop: 1000..1400 ms, hips rise over the wire
        if (t > 1000) {
            float h = sinf((float)(t - 1000) / 400.f * 3.14159f) * 9.f;
            key.hipYoff = (int16_t)(key.hipYoff - (int)h);
            key.rThigh = -30; key.rShin = 40;  // rear leg trailing
        }
        pose = poseFromKey(key, hx);
        figurePts(pose, pts);
        cx = (float)((kPostL + kPostR) / 2);
        cy = (float)kStringY;
        vib = 0;
    } else {
        uint32_t a = after > kCatchMs + kStumbleMs + kHoldMs ? kCatchMs + kStumbleMs + kHoldMs : after;
        Key key = hitKey(a);
        pose = poseFromKey(key, (float)kHitX + fminf(10.f, (float)a * 0.014f));
        if (a > kCatchMs) pose.hx += sinf((float)a * 0.09f) * 1.2f;
        figurePts(pose, pts);
        cx = pts.rShinMX;
        cy = fmaxf((float)kStringY + 2.f, pts.rShinMY);
        vib = 2.4f * sinf((float)a * 0.22f);
    }
    // body
    lineF(f, pts.hipX, pts.hipY, pts.neckX, pts.neckY);
    lineF(f, pts.neckX, pts.neckY, pts.lElbX, pts.lElbY);
    lineF(f, pts.lElbX, pts.lElbY, pts.lHndX, pts.lHndY);
    lineF(f, pts.neckX, pts.neckY, pts.rElbX, pts.rElbY);
    lineF(f, pts.rElbX, pts.rElbY, pts.rHndX, pts.rHndY);
    lineF(f, pts.hipX, pts.hipY, pts.lKneeX, pts.lKneeY);
    lineF(f, pts.lKneeX, pts.lKneeY, pts.lAnkX, pts.lAnkY);
    lineF(f, pts.hipX, pts.hipY, pts.rKneeX, pts.rKneeY);
    lineF(f, pts.rKneeX, pts.rKneeY, pts.rAnkX, pts.rAnkY);
    // hood (filled head) with a cleared eye slit, headband tails flutter behind
    int hx = (int)lroundf(pts.headX), hy = (int)lroundf(pts.headY);
    fbCircle(f, hx, hy, 5, true);
    fbHLine(f, hx - 1, hx + 4, hy - 1, false);
    float fl = sinf((float)t * 0.03f) * 2.f;
    lineF(f, (float)hx - 5.f, (float)hy - 2.f, (float)hx - 12.f, (float)hy - 4.f + fl);
    lineF(f, (float)hx - 5.f, (float)hy - 1.f, (float)hx - 11.f, (float)hy + 1.f - fl);
    // a tiny sword on the back
    lineF(f, pts.neckX - 4.f, pts.neckY - 4.f, pts.hipX + 3.f, pts.hipY + 1.f);
    if (after > kCatchMs) {
        // "?!"
        if (!((after / 200) & 1)) {
            fbText(f, hx + 6, hy - 14, "?!", 1, true);
        }
    }
}

void critterScene(BitFb& f, Critter c, uint32_t sceneMs) {
    if (c == CR_STICK) { animScene(f, sceneMs); return; }
    float cx = 0, cy = 0, vib = 0;
    uint32_t t = sceneMs < kAnimMs ? sceneMs : kAnimMs - 1;
    // render the critter into f, remember the wire point
    drawPosts(f);
    if (sceneMs < kAnimMs) {
        // draw the critter first, then the string on top so the bow reads clearly
        if (c == CR_CAT) catScene(f, t, cx, cy, vib);
        else if (c == CR_RACCOON) raccoonScene(f, t, cx, cy, vib);
        else ninjaScene(f, t, cx, cy, vib);
        drawString(f, kPostL, kStringY, cx, cy, kPostR, kStringY, vib);
    } else {
        // snap: the critter has left; seed the spring from its last wire point
        BitFb scratch;  // null buffer: draws are clipped away, only the wire point is kept
        if (c == CR_CAT) catScene(scratch, kAnimMs - 1, cx, cy, vib);
        else if (c == CR_RACCOON) raccoonScene(scratch, kAnimMs - 1, cx, cy, vib);
        else ninjaScene(scratch, kAnimMs - 1, cx, cy, vib);
        drawSnapString(f, sceneMs - kAnimMs, cx, cy);
    }
}

// ---- mixed sequence: critter A, words 0..5, critter B, words 6..N-1, snap ----
static constexpr int kSplitWord = 6;
uint32_t seqMixPeriodMs() {
    return 2 * kAnimMs + 2 * kFigToWord + 2 * kWordHold +
           (uint32_t)(kNAlert - 2) * (kWordOut + kWordIn + kWordHold) + kWordToSnap + kWordToSnap + kSnapMs;
}

enum MixKind : int { MX_ANIM = 0, MX_WORD = 1, MX_BLANK = 2, MX_SNAP = 3, MX_TRANS = 4 };
struct MSeg { int kind; int a, b; int ca, cb; BitTrans tr; uint32_t dur; };  // a/b: word index or -1 blank, -2 anim, -3 snap

static void mixDraw(BitFb& f, int what, int crit, uint32_t local) {
    fbClear(f, false);
    if (what == -2) critterScene(f, (Critter)crit, local < kAnimMs ? local : kAnimMs - 1);
    else if (what == -3) critterScene(f, (Critter)crit, kAnimMs + local);
    else if (what >= 0) wordCard(f, kAlerts[what]);
}

void seqFrameMix(BitFb& out, BitFb& sa, BitFb& sb, uint32_t tMs, uint32_t seed) {
    uint32_t period = seqMixPeriodMs();
    uint32_t loop = period ? tMs / period : 0;
    uint32_t t = period ? tMs % period : 0;
    int c0 = (int)critterPick(seed, loop * 2), c1 = (int)critterPick(seed, loop * 2 + 1);
    MSeg s[8 + 3 * kNAlert];
    int n = 0;
    int e = (int)(mix(seed + loop) % BT_COUNT);
    auto tr = [&]() { BitTrans r = (BitTrans)(e % BT_COUNT); e += 1 + (int)(mix(seed ^ (uint32_t)e) % 2); return r; };
    auto push = [&](int kind, int a, int b, int ca, int cb, BitTrans trn, uint32_t dur) { s[n++] = {kind, a, b, ca, cb, trn, dur}; };
    push(MX_ANIM, -2, 0, c0, c0, BT_CRT, kAnimMs);
    push(MX_TRANS, -2, 0, c0, c0, tr(), kFigToWord);
    push(MX_WORD, 0, 0, c0, c0, BT_CRT, kWordHold);
    for (int i = 1; i < kNAlert; i++) {
        if (i == kSplitWord) {  // second critter between the halves
            push(MX_TRANS, i - 1, -2, c0, c1, tr(), kWordToSnap);
            push(MX_ANIM, -2, 0, c1, c1, BT_CRT, kAnimMs);
            push(MX_TRANS, -2, i, c1, c1, tr(), kFigToWord);
            push(MX_WORD, i, 0, c1, c1, BT_CRT, kWordHold);
            continue;
        }
        push(MX_TRANS, i - 1, -1, c1, c1, tr(), kWordOut);
        push(MX_TRANS, -1, i, c1, c1, tr(), kWordIn);
        push(MX_WORD, i, 0, c1, c1, BT_CRT, kWordHold);
    }
    push(MX_TRANS, kNAlert - 1, -3, c1, c1, tr(), kWordToSnap);
    push(MX_SNAP, -3, 0, c1, c1, BT_CRT, kSnapMs);
    uint32_t acc = 0;
    for (int i = 0; i < n; i++) {
        if (t < acc + s[i].dur) {
            uint32_t local = t - acc;
            if (s[i].kind == MX_ANIM) mixDraw(out, -2, s[i].ca, local);
            else if (s[i].kind == MX_SNAP) mixDraw(out, -3, s[i].ca, local);
            else if (s[i].kind == MX_WORD) mixDraw(out, s[i].a, s[i].ca, 0);
            else {
                mixDraw(sa, s[i].a, s[i].ca, s[i].a == -2 ? kAnimMs - 1 : 0);
                mixDraw(sb, s[i].b, s[i].cb, 0);
                fbTransDur(out, sa, sb, s[i].tr, local, s[i].dur);
            }
            return;
        }
        acc += s[i].dur;
    }
    mixDraw(out, -3, c1, kSnapMs - 1);
}

// ---- calm idle: sleeping critter, slack wire, drifting z's ----
void calmScene(BitFb& f, uint32_t tMs, uint32_t seed) {
    drawPosts(f);
    // the wire hangs slack and still
    drawString(f, kPostL, kStringY, (float)((kPostL + kPostR) / 2), (float)kStringY + 4.f, kPostR, kStringY, 0.f);
    Critter c = (Critter)(seed % CR_COUNT);
    float breathe = sinf((float)tMs * 0.0025f);
    int x = 22, gy = kGround;
    if (c == CR_CAT || c == CR_STICK) {
        // curled cat
        fillEllipse(f, (float)x, (float)gy - 4.f + breathe * 0.4f, 9.f, 4.f + breathe * 0.4f);
        fillEllipse(f, (float)x + 8.f, (float)gy - 5.f, 3.5f, 3.f);
        fbSet(f, x + 6, gy - 9); fbSet(f, x + 9, gy - 9);
        fbHLine(f, x + 7, x + 9, gy - 5, false);  // closed eye
        lineF(f, (float)x - 9.f, (float)gy - 2.f, (float)x + 4.f, (float)gy - 1.f);  // tail wrapped
    } else if (c == CR_RACCOON) {
        fillEllipse(f, (float)x, (float)gy - 5.f + breathe * 0.4f, 9.f, 5.f);
        fillEllipse(f, (float)x + 9.f, (float)gy - 4.f, 4.f, 3.5f);
        fbHLine(f, x + 6, x + 12, gy - 5, false);
        for (int k = 0; k < 3; k++) fbCircle(f, x - 11 - k * 3, gy - 3, 1 + (k & 1), (k & 1) != 0);
    } else {
        // ninja asleep sitting against the left post
        fbCircle(f, kPostL - 8, gy - 22, 5, true);
        fbHLine(f, kPostL - 9, kPostL - 5, gy - 23, false);
        lineF(f, (float)kPostL - 8.f, (float)gy - 17.f, (float)kPostL - 8.f, (float)gy - 6.f);
        lineF(f, (float)kPostL - 8.f, (float)gy - 6.f, (float)kPostL + 2.f, (float)gy - 5.f);
        lineF(f, (float)kPostL + 2.f, (float)gy - 5.f, (float)kPostL + 3.f, (float)gy);
        x = kPostL - 8;
        gy -= 16;
    }
    // drifting z's
    for (int k = 0; k < 3; k++) {
        uint32_t ph = (tMs + (uint32_t)k * 900u) % 2700u;
        int zx = x + 8 + (int)(ph / 120), zy = gy - 12 - (int)(ph / 90);
        if (zy < 14) continue;
        int sz = 2 + k;
        fbHLine(f, zx, zx + sz, zy);
        fbLine(f, zx + sz, zy, zx, zy + sz);
        fbHLine(f, zx, zx + sz, zy + sz);
    }
}

}  // namespace trip
}  // namespace csi

// ---------------- boot splash ----------------
namespace csi {
namespace trip {

void bootSplash(BitFb& f, uint32_t t, const char* version) {
    fbClear(f, false);
    const int W = f.w, H = f.h;
    // 1. wordmark "JMSCNC" at 4x, revealed left -> right under a cutting tool
    const char* wm = "JMSCNC";
    int ww = textW(wm, 4), wx = (W - ww) / 2, wy = 10;
    float cut = t < 800 ? t / 800.f : 1.f;
    int cx = wx + (int)(cut * (ww + 4));
    fbText(f, wx, wy, wm, 4, true);
    if (cut < 1.f) {
        fbFill(f, cx, wy - 1, W - cx, 30, false);  // not cut yet
        fbVLine(f, cx, wy - 6, wy + 30);           // tool
        fbVLine(f, cx + 1, wy - 6, wy + 30);
        for (int i = 0; i < 4; i++) {              // chips flying off the cut
            int px = cx + 3 + (int)((t / 7 + i * 13) % 12), py = wy + 4 + (int)((t / 5 + i * 17) % 22);
            fbSet(f, px, py, true);
        }
    }
    // 2. the stock: a bar with a twist pattern that scrolls (it spins)
    int sy = 48, sx0 = 26, sx1 = W - 26;
    fbFrame(f, sx0, sy, sx1 - sx0, 12);
    fbFill(f, sx0 - 6, sy - 3, 6, 18, true);  // chuck jaws
    fbFill(f, sx1, sy + 3, 5, 6, true);       // tail centre
    int ph = (int)(t / 25) % 8;
    for (int x = sx0 + 2 - 8 + ph; x < sx1 - 1; x += 8)
        for (int k = 0; k < 10; k++) {
            int px = x + k / 2;
            if (px > sx0 && px < sx1 - 1) fbSet(f, px, sy + 1 + k, true);
        }
    // 3. tagline, typed
    const char* l1 = "Spin the stock.";
    const char* l2 = "Read the signal.";
    char buf[20];
    int n1 = t < 800 ? 0 : (int)((t - 800) / 45), n2 = t < 1500 ? 0 : (int)((t - 1500) / 45);
    int L1 = (int)strlen(l1), L2 = (int)strlen(l2);
    if (n1 > L1) n1 = L1;
    if (n2 > L2) n2 = L2;
    memcpy(buf, l1, n1); buf[n1] = 0;
    fbText(f, (W - textW(l1, 1)) / 2, 68, buf, 1, true);
    memcpy(buf, l2, n2); buf[n2] = 0;
    fbText(f, (W - textW(l2, 1)) / 2, 78, buf, 1, true);
    if (((t / 200) & 1) && n2 < L2) {  // block cursor after the last typed letter
        bool first = n1 < L1;
        const char* l = first ? l1 : l2;
        int n = first ? n1 : n2;
        memcpy(buf, l, n);
        buf[n] = 0;
        fbFill(f, (W - textW(l, 1)) / 2 + (n ? textW(buf, 1) + 1 : 0), first ? 68 : 78, 5, 7, true);
    }
    // 4. the signal: quiet trace that swings in the middle, scrolling
    if (t > 1200) {
        float amp = t > 2000 ? 1.f : (t - 1200) / 800.f;
        int py = -1;
        for (int x = 8; x < W - 8; x++) {
            float u = (x - 8) / (float)(W - 16), env = sinf(u * 3.14159f);
            int y = 98 + (int)(amp * 7 * env * sinf(u * 22 + t * 0.012f));
            if (py >= 0) fbVLine(f, x, py < y ? py : y, (py < y ? y : py) + 1);
            py = y;
        }
    }
    fbHLine(f, 0, W, 108);
    if (version) fbText(f, 2, H - 9, version, 1, true);
    fbText(f, W - 2 - textW("jmscnc.com", 1), H - 9, "jmscnc.com", 1, true);
}

}  // namespace trip
}  // namespace csi
