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
