// SPDX-License-Identifier: GPL-3.0-or-later
// CYD-CSI-SENSE by JMSCNC, Copyright (C) 2026 Rev. J. Money / JMSCNC (jmscnc.com).
// Licensed GPL-3.0-or-later; keep this attribution (GPLv3 section 7(b), see NOTICE.md).
// Host unit tests for the portable DSP / sensing code.  Run: test/host/run.sh
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "csi_dsp.h"
#include "sensing.h"

using namespace csi;
static int fails = 0;
#define CHECK(c) do { if (!(c)) { printf("FAIL %s:%d  %s\n", __FILE__, __LINE__, #c); fails++; } } while (0)

static float frand() { return rand() / (float)RAND_MAX; }

// Build an ESP32-style LLTF buffer from a complex channel H(s), applying a random common
// phase and a linear phase slope (what the PLL/CFO and STO do to real packets).
static void makeBuf(int8_t* buf, float phase0, float slope, float gain, float bump) {
    memset(buf, 0, 128);
    for (int i = 0; i < 64; i++) {
        int s = i < 32 ? i : i - 64;
        if (s == 0 || s < -26 || s > 26) continue;
        float mag = gain * (20 + 6 * sinf(s * 0.3f) + bump * expf(-(s - 8) * (s - 8) / 8.0f));
        float ph = 0.4f * sinf(s * 0.2f) + phase0 + slope * s;
        buf[2 * i] = (int8_t)lrintf(mag * sinf(ph));      // imag
        buf[2 * i + 1] = (int8_t)lrintf(mag * cosf(ph));  // real
    }
}

static void testPhaseInvariance() {
    int8_t a[128], b[128];
    makeBuf(a, 0.0f, 0.0f, 1.0f, 0);
    makeBuf(b, 2.7f, 0.15f, 1.6f, 0);  // random common phase, STO slope, AGC gain change
    PacketFeatures fa, fb;
    CHECK(extractLltf(a, 128, false, fa));
    CHECK(extractLltf(b, 128, false, fb));
    float maxA = 0, maxP = 0;
    for (int i = 0; i < kBands; i++) maxA = fmaxf(maxA, fabsf(fa.band[i] - fb.band[i]));
    for (int i = 0; i < kPdBands; i++) maxP = fmaxf(maxP, fabsf(fa.pd[i] - fb.pd[i]));
    printf("phase/gain invariance: max amp-band diff %.4f, max pd-band diff %.4f rad\n", maxA, maxP);
    CHECK(maxA < 0.03f);
    CHECK(maxP < 0.05f);
    // a real multipath change must show up
    int8_t c[128];
    makeBuf(c, 1.0f, -0.1f, 1.0f, 12.0f);
    PacketFeatures fc;
    extractLltf(c, 128, false, fc);
    float d = 0;
    for (int i = 0; i < kBands; i++) d = fmaxf(d, fabsf(fa.band[i] - fc.band[i]));
    CHECK(d > 0.1f);
}

static void testHampel() {
    Hampel<1, 7> h;
    int replaced = 0;
    for (int i = 0; i < 100; i++) {
        float x = 1.0f + 0.01f * (frand() - 0.5f);
        if (i == 50) x = 9.0f;
        replaced += h.apply(&x);
        if (i == 50) CHECK(fabsf(x - 1.0f) < 0.05f);
    }
    printf("hampel: %d replaced of 100\n", replaced);
    CHECK(replaced >= 1 && replaced <= 8);
}

static void testFftBreathing() {
    const int n = 256;
    static float s[3 * n];
    for (int k = 0; k < 3; k++)
        for (int i = 0; i < n; i++)
            s[k * n + i] = 1.0f + 0.02f * sinf(2 * (float)M_PI * 0.25f * i / 10.0f + k) + 0.01f * (frand() - 0.5f) + 0.0005f * i;
    BreathResult r = estimateBreathing(s, 3, n, 10.0f);
    printf("breathing: %.3f Hz (%.1f bpm) snr %.1f valid %d\n", r.hz, r.bpm, r.snr, r.valid);
    CHECK(r.valid);
    CHECK(fabsf(r.bpm - 15.0f) < 1.0f);
    for (int i = 0; i < 3 * n; i++) s[i] = 1.0f + 0.01f * (frand() - 0.5f);
    r = estimateBreathing(s, 3, n, 10.0f);
    printf("noise only: snr %.1f valid %d\n", r.snr, r.valid);
    CHECK(!r.valid);
}

// simulate a link at 10 Hz: empty, then movement, then a still person breathing
static void testPresence() {
    static LinkTracker links[kNumLinks];
    for (auto& l : links) l.reset();
    PresenceEngine pe;
    Thresholds th;
    uint32_t t = 0;
    pe.begin(t, 30000);
    auto step = [&](float motionAmp, float offset, float breathAmp) {
        for (int l = 0; l < kNumLinks; l++) {
            Bin b;
            b.count = 10;
            b.rssi = -50;
            for (int k = 0; k < kBands; k++)
                b.band[k] = 1.0f + 0.01f * (frand() - 0.5f) + motionAmp * (frand() - 0.5f) +
                            (k == 3 ? offset : 0) + breathAmp * sinf(2 * (float)M_PI * 0.3f * t / 1000.0f + k);
            for (int k = 0; k < kPdBands; k++) b.pd[k] = 0.01f * (frand() - 0.5f) + motionAmp * (frand() - 0.5f);
            links[l].tick(&b, t);
        }
        pe.update(links, th, t);
        t += 100;
    };
    for (int i = 0; i < 400; i++) step(0, 0, 0);
    CHECK(pe.out().state == Presence::Empty);
    for (int i = 0; i < 100; i++) step(0.3f, 0, 0);
    printf("moving: state %s level %d\n", presenceName(pe.out().state), pe.out().motionLevel);
    CHECK(pe.out().state == Presence::Moving);
    for (int i = 0; i < 400; i++) step(0, 0.15f, 0.003f);
    printf("still: state %s bpm %.1f (valid %d)\n", presenceName(pe.out().state), pe.out().bpmSmooth, pe.out().breath.valid);
    CHECK(pe.out().state == Presence::Still);
    CHECK(fabsf(pe.out().bpmSmooth - 18.0f) < 1.5f);
}

// CONTACT + CLOSING/OPENING: disturbance ramps up, then down (signal strength, not distance)
static void testContact() {
    static LinkTracker links[kNumLinks];
    for (auto& l : links) l.reset();
    PresenceEngine pe;
    Thresholds th;
    uint32_t t = 0;
    pe.begin(t, 30000);
    auto step = [&](float motionAmp) {
        for (int l = 0; l < kNumLinks; l++) {
            Bin b;
            b.count = 10;
            float a = l == 2 ? motionAmp : motionAmp * 0.3f;  // link 2 most disturbed
            for (int k = 0; k < kBands; k++) b.band[k] = 1.0f + 0.01f * (frand() - 0.5f) + a * (frand() - 0.5f);
            for (int k = 0; k < kPdBands; k++) b.pd[k] = 0.01f * (frand() - 0.5f);
            links[l].tick(&b, t);
        }
        pe.update(links, th, t);
        t += 100;
    };
    for (int i = 0; i < 400; i++) step(0);
    CHECK(!pe.out().contact);
    int closing = 0;
    for (int i = 0; i < 80; i++) { step(0.01f + 0.002f * i); closing += pe.out().contact && pe.out().trend == 1; }
    printf("contact: %d strength %.2f trend %d link %d (closing ticks %d)\n", pe.out().contact, pe.out().strength,
           pe.out().trend, pe.out().contactLink, closing);
    CHECK(pe.out().contact);
    CHECK(closing > 10);
    CHECK(pe.out().contactLink == 2);
    int opening = 0;
    for (int i = 0; i < 60; i++) { step(0.17f - 0.0025f * i); opening += pe.out().contact && pe.out().trend == -1; }
    printf("opening ticks %d\n", opening);
    CHECK(opening > 10);
    for (int i = 0; i < 150; i++) step(0);
    CHECK(!pe.out().contact);
}

static void testZones() {
    static ZoneModel m;
    m.count = 3;
    const char* names[3] = {"Couch", "Desk", "Door"};
    for (int z = 0; z < 3; z++) {
        Zone& Z = m.zones[z];
        strcpy(Z.name, names[z]);
        Z.n = kZoneSamples;
        for (int i = 0; i < Z.n; i++) {
            Z.s[i].mask = 7;
            for (int d = 0; d < kZoneDims; d++) Z.s[i].set(d, 1.0f + 0.1f * z * ((d * 7 + z) % 5 - 2) + 0.02f * (frand() - 0.5f));
        }
    }
    m.retrain();
    int ok = 0;
    for (int trial = 0; trial < 30; trial++) {
        int z = trial % 3;
        ZoneVec v;
        v.mask = trial % 2 ? 7 : 5;  // also with one link missing
        for (int d = 0; d < kZoneDims; d++) v.set(d, 1.0f + 0.1f * z * ((d * 7 + z) % 5 - 2) + 0.02f * (frand() - 0.5f));
        ZoneResult r = classifyZone(m, v);
        ok += r.zone == z;
    }
    printf("zones: %d/30 correct\n", ok);
    CHECK(ok >= 28);
    ZoneVec far;
    far.mask = 7;
    for (int d = 0; d < kZoneDims; d++) far.set(d, 3.0f);
    CHECK(classifyZone(m, far).zone == -1);
}

static void testNoSignal() {
    static LinkTracker links[kNumLinks];
    PresenceEngine p;Thresholds thresholds;
    p.begin(0,30000);
    for(uint32_t now=100;now<90000;now+=100) {
        for(auto& link:links)link.tick(nullptr,now);
        const auto& state=p.update(links,thresholds,now);
        CHECK(state.state==Presence::NoSignal);
        CHECK(state.calibPercent==0 && !state.contact);
    }
    CHECK(!strcmp(presenceName(p.out().state),"NO SIGNAL"));
    uint32_t now=90000;
    for(int i=0;i<400;i++,now+=100) {
        Bin b={};b.count=10;b.rssi=-50;
        for(int k=0;k<kBands;k++)b.band[k]=1.f;
        links[0].tick(&b,now);p.update(links,thresholds,now);
    }
    CHECK(p.out().state==Presence::Empty);
    for(int i=0;i<40;i++,now+=100) {
        for(auto& link:links)link.tick(nullptr,now);
        p.update(links,thresholds,now);
    }
    CHECK(p.out().state==Presence::NoSignal && !p.out().contact);
    for(auto& link:links)link.reset();
    p.begin(0,30000);
    for(uint32_t t=100;t<=35000;t+=100){
        Bin b={};b.count=10;b.rssi=-50;for(int k=0;k<kBands;k++)b.band[k]=1.f;
        links[0].tick(t>=12000 && t<15000?nullptr:&b,t);
        p.update(links,thresholds,t);
    }
    CHECK(p.out().state==Presence::Empty); // brief dropouts must not restart the whole 30 s window
    printf("no signal: idle CSI cannot loop through fake calibration or report empty\n");
}

int main() {
    srand(1);
    testNoSignal();
    testPhaseInvariance();
    testHampel();
    testFftBreathing();
    testPresence();
    testContact();
    testZones();
    printf(fails ? "\n%d FAILED\n" : "\nall host tests passed\n", fails);
    return fails ? 1 : 0;
}
