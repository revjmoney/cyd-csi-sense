// SPDX-License-Identifier: GPL-3.0-or-later
// CYD-CSI-SENSE by JMSCNC, Copyright (C) 2026 Rev. J. Money / JMSCNC (jmscnc.com).
// Licensed GPL-3.0-or-later; keep this attribution (GPLv3 section 7(b), see NOTICE.md).
// PC tests for the field-test logic: schedule / arm resolver, chirps, event log + CSV,
// heatmap replay, calibration fit, learn thresholds, per-link tuning, NODE LOST, the new
// PT_STATE / PT_HEALTH frames and the critter alert sequence. Synthetic inputs only.
#include <math.h>
#include <stdio.h>
#include <string.h>

#include "bitbit.h"
#include "field.h"
#include "perimeter.h"
#include "tripwire_anim.h"

using namespace csi;
using namespace csi::field;
using namespace csi::perim;

static int fails = 0;
#define CHECK(c) do { if (!(c)) { printf("FAIL %s:%d  %s\n", __FILE__, __LINE__, #c); fails++; } } while (0)

static void testSchedule() {
    SchedWindow w[kMaxWindows];
    w[0].used = true;
    w[0].days = 0x3e;  // Mon..Fri
    w[0].startMin = 22 * 60;
    w[0].endMin = 6 * 60;  // overnight
    w[0].mode = ARM_ARMED;
    CHECK(schedMatch(w, kMaxWindows, 1, 23 * 60) == 0);   // Mon 23:00
    CHECK(schedMatch(w, kMaxWindows, 2, 5 * 60) == 0);    // Tue 05:00 (Mon night)
    CHECK(schedMatch(w, kMaxWindows, 6, 5 * 60) == 0);    // Sat 05:00 (Fri night)
    CHECK(schedMatch(w, kMaxWindows, 0, 5 * 60) == -1);   // Sun 05:00 (Sat not scheduled)
    CHECK(schedMatch(w, kMaxWindows, 3, 12 * 60) == -1);  // midday
    // resolver: manual press overrides until the window changes
    ArmResolver r;
    CHECK(r.resolve(w, kMaxWindows, true, 3, 12 * 60) == ARM_DISARMED);
    CHECK(r.resolve(w, kMaxWindows, true, 3, 22 * 60 + 1) == ARM_ARMED);  // window starts
    r.press(ARM_DISARMED);
    CHECK(r.resolve(w, kMaxWindows, true, 3, 22 * 60 + 2) == ARM_DISARMED);  // override
    CHECK(r.resolve(w, kMaxWindows, true, 4, 6 * 60 + 1) == ARM_DISARMED);   // window ended, manual
    CHECK(r.resolve(w, kMaxWindows, true, 4, 22 * 60) == ARM_ARMED);         // next window: schedule again
    // no clock: the schedule is ignored
    ArmResolver r2;
    r2.press(ARM_QUIET);
    CHECK(r2.resolve(w, kMaxWindows, false, 1, 23 * 60) == ARM_QUIET);
    // epoch -> local time: 2026-11-14 12:00 UTC is a Saturday; New York is UTC-5
    int wd, mod;
    localTime(1794657600u, -300, &wd, &mod);
    CHECK(wd == 6 && mod == 7 * 60);
    char t[32];
    fmtTime(t, sizeof(t), 1794657600u, -300, 0);
    printf("schedule: ok, fmtTime %s\n", t);
    CHECK(!strcmp(t, "2026-11-14 07:00:00"));
    CHECK(armFromName("quiet") == ARM_QUIET && armFromName("ARMED") == ARM_ARMED && armFromName("x") == ARM_DISARMED);
}

static void testChirps() {
    for (int k = 1; k < AK_COUNT; k++) {
        uint32_t ms = chirpTotalMs((AlertKind)k);
        CHECK(ms > 0 && ms < 6000);
        CHECK(alertFromName(alertName((AlertKind)k)) == (AlertKind)k);
    }
    CHECK(alertFromName("lost") == AK_LOST && alertFromName("Walk") == AK_WALK && alertFromName("zz") == AK_NONE);
    // the intruder pattern is the longest; the walk chirp is short so walk tests stay calm
    CHECK(chirpTotalMs(AK_INTRUDER) > chirpTotalMs(AK_WALK));
    ChirpPlayer p;
    p.start(AK_WALK, 1000, OUT_BUZZER);
    CHECK(p.level(1001));
    CHECK(p.busy(1001));
    CHECK(!p.busy(1000 + chirpTotalMs(AK_WALK) + relayHoldMs(AK_WALK) + 5));
    p.start(AK_TEST, 5000, OUT_PIEZO);
    CHECK(p.toneHz(5001) > 0);
    // pins
    CHECK(outPinProblem(21, true) != nullptr);   // CYD backlight
    CHECK(outPinProblem(22, true) == nullptr);   // CN1
    CHECK(outPinProblem(2, false) != nullptr);   // bare node status LED
    CHECK(outPinProblem(25, false) == nullptr);
    CHECK(outPinProblem(35, false) != nullptr);  // input only
    CHECK(outPinProblem(-1, true) == nullptr);
    CHECK(defaultMask(OUT_RELAY) & (1u << AK_INTRUDER));
    CHECK(!(defaultMask(OUT_RELAY) & (1u << AK_WALK)));  // a walk test never closes the relay
    printf("chirps: intruder %u ms, walk %u ms\n", (unsigned)chirpTotalMs(AK_INTRUDER), (unsigned)chirpTotalMs(AK_WALK));
}

static void testLog() {
    static EventLog log;
    for (int i = 0; i < kLogMax + 10; i++) {
        Event e;
        e.type = EV_TRIP;
        e.upMs = i * 1000;
        e.a = 0x10;
        e.b = 0x22;
        e.x100 = 150;
        log.push(e);
    }
    CHECK(log.count() == kLogMax);
    CHECK(log.total() == (uint32_t)kLogMax + 10);
    CHECK(log.newest(0).upMs == (uint32_t)(kLogMax + 9) * 1000);
    char row[160];
    csvHeader(row, sizeof(row));
    CHECK(!strncmp(row, "epoch,", 6));
    Event e;
    e.type = EV_WALK;
    e.epoch = 1794657600u;
    e.upMs = 12345;
    e.a = 0x10;
    e.b = 0x22;
    e.numA = 1;
    e.numB = 2;
    e.x100 = 213;
    csvRow(row, sizeof(row), e, -300);
    printf("csv: %s", row);
    CHECK(strstr(row, "2026-11-14 07:00:00") && strstr(row, "WALK") && strstr(row, "0010-0022") && strstr(row, "2.13"));
    e.epoch = 0;  // no clock: uptime only
    csvRow(row, sizeof(row), e, 0);
    CHECK(!strncmp(row, "0,,12.3,", 8));
}

static void testReplay() {
    static HeatReplay r;
    HeatFrame f = {};
    for (int i = 0; i < 30; i++) { f.upMs = i * 500; r.record(f); }
    CHECK(!r.ready());
    r.trigger(7);
    for (int i = 30; i < 30 + kReplayFrames - kReplayPre; i++) { f.upMs = i * 500; r.record(f); }
    CHECK(r.ready());
    CHECK(r.lastFrames() == kReplayFrames);
    CHECK(r.lastFrame(kReplayPre).upMs == 30 * 500u);  // first frame after the trigger
    CHECK(r.lastFrame(0).upMs == (30 - kReplayPre) * 500u);
    CHECK(r.lastEventId() == 7);
    CHECK(heatLevel(0, 0) == 0 && heatLevel(1, 0) == 255);
}

static void testCalFit() {
    // synthetic samples from rssi = -40 - 10 * 2.5 * log10(d)
    CalSample s[4];
    float d[4] = {1, 3, 6, 10};
    for (int i = 0; i < 4; i++) s[i] = {1, 2, d[i], -40.f - 25.f * log10f(d[i])};
    float r0, n, rms;
    CHECK(calFit(s, 4, 2.7f, &r0, &n, &rms));
    printf("calFit: rssi0 %.2f n %.2f rms %.3f (synthetic)\n", r0, n, rms);
    CHECK(fabsf(r0 + 40) < 0.1f && fabsf(n - 2.5f) < 0.05f && rms < 0.1f);
    CHECK(calFit(s + 1, 1, 2.7f, &r0, &n, &rms) && n == 2.7f);  // one sample keeps n
    CalSample bad = {1, 2, 0, -50};
    CHECK(!calFit(&bad, 1, 2.7f, &r0, &n, &rms));
    CHECK(learnThreshold(0.5f, 1.f) == 1.0f);
    CHECK(fabsf(learnThreshold(2.0f, 1.f) - 2.6f) < 1e-4f);
    CHECK(learnThreshold(50.f, 1.f) == 12.f);
}

static void sendScore(PerimMap& m, uint16_t orig, uint16_t peer, float s, uint32_t t) {
    PSummaryHead h = {};
    h.orig = orig;
    h.n = 1;
    PEntry e = {peer, qScore(s), -60};
    m.ingest(h, &e, t);
}

static void testTuneLearnLost() {
    static PerimMap m;
    m.reset(1);
    uint32_t t = 1000;
    m.touchNode(10, 3900, 1, 0, t);
    m.touchNode(11, 0, 1, 0, t);
    sendScore(m, 10, 11, 0.6f, t);
    m.update(t);
    int li = -1;
    for (int i = 0; i < kMaxLinks; i++)
        if (m.links[i].used) li = i;
    CHECK(li >= 0);
    // sensitivity 2 doubles eff
    CHECK(m.setTune(10, 11, 2.f, 1.f, 1500));
    sendScore(m, 10, 11, 0.6f, t);
    m.update(t);
    printf("tune: raw 0.6 sens 2 -> eff %.2f trip %d\n", m.links[li].eff, m.links[li].trip);
    CHECK(fabsf(m.links[li].eff - 1.2f) < 0.06f);
    CHECK(m.links[li].trip);
    // time-to-clear: quiet, still tripped for 1.5 s, then clear
    t += 500;
    sendScore(m, 10, 11, 0.1f, t);
    m.update(t);
    CHECK(m.links[li].trip);
    t += 1600;
    sendScore(m, 10, 11, 0.1f, t);
    m.update(t);
    CHECK(!m.links[li].trip);
    // learn the empty area: quiet peak 0.9 with sens 2 -> thr 0.9*2*1.3 = 2.34
    m.learnBegin(t, 5000);  // 5 s is the minimum window
    for (int i = 0; i < 10; i++) {
        t += 500;
        sendScore(m, 10, 11, i == 3 ? 0.9f : 0.4f, t);
        m.touchNode(10, 3900, 1, 0, t);
        m.touchNode(11, 0, 1, 0, t);
        m.update(t);
    }
    t += 600;
    m.touchNode(10, 3900, 1, 0, t);
    m.touchNode(11, 0, 1, 0, t);
    m.update(t);
    printf("learn: done %d links %d thr %.2f\n", m.learnDone, m.learnedLinks, m.links[li].thr);
    CHECK(m.learnDone && m.learnedLinks == 1);
    CHECK(fabsf(m.links[li].thr - 2.34f) < 0.15f);
    const TuneRec* tr = m.findTune(10, 11);
    CHECK(tr && tr->thr20 >= 44 && tr->thr20 <= 49);
    // the same quiet level no longer trips
    sendScore(m, 10, 11, 0.9f, t);
    m.update(t);
    CHECK(!m.links[li].trip && m.links[li].eff < 1.f);
    // NODE LOST: node 11 silent > kLostMs
    uint32_t t2 = t + kLostMs + 1000;
    m.touchNode(10, 3900, 1, 0, t2);
    m.update(t2);
    int i11 = m.findNode(11);
    CHECK(i11 >= 0 && m.nodes[i11].lost);
    CHECK(m.lostCount() == 1);
    m.touchNode(11, 0, 1, 0, t2 + 100);
    CHECK(!m.nodes[i11].lost);
    // health record
    PHealth h = {};
    h.orig = 11;
    h.upS = 3600;
    h.vbatMv = 3700;
    h.rssiBest = -61;
    h.outPin = 25;
    h.outKind = OUT_BUZZER;
    h.nNbr = 3;
    m.health(h, t2 + 200);
    CHECK(m.nodes[i11].hasHealth && m.nodes[i11].upS == 3600 && m.nodes[i11].rssiBest == -61 && m.nodes[i11].outPin == 25);
    // a node loaded from NVS but never heard is "waiting", not LOST
    static PerimMap m2;
    m2.reset(1);
    m2.touchNode(30, 0, 1, 0, 0);  // nowMs 0 = loaded, not heard
    m2.update(100000);
    CHECK(m2.lostCount() == 0);
    m.clearTunes();
    CHECK(!m.findTune(10, 11));
}

static void testFrames() {
    GroupKey g = groupKeyFrom("field-test");
    PState s = {};
    s.h = {kMagicP, kPVer, PT_STATE, g.id, 1};
    s.mode = ARM_ARMED;
    s.flags = SF_WALK;
    sealFrame((uint8_t*)&s, sizeof(s), g);
    CHECK(openFrame((uint8_t*)&s, sizeof(s), g) == PT_STATE);
    CHECK(openFrame((uint8_t*)&s, sizeof(s) - 1, g) == 0);
    s.flags = 0;  // tampered
    CHECK(openFrame((uint8_t*)&s, sizeof(s), g) == 0);
    PHealth h = {};
    h.h = {kMagicP, kPVer, PT_HEALTH, g.id, 2};
    h.orig = 2;
    sealFrame((uint8_t*)&h, sizeof(h), g);
    CHECK(openFrame((uint8_t*)&h, sizeof(h), g) == PT_HEALTH);
    printf("frames: PState %d B, PHealth %d B\n", (int)sizeof(PState), (int)sizeof(PHealth));
}

static void testCritters() {
    using namespace csi::bitbit;
    static uint8_t a[2400], b[2400], c[2400], prev[2400];
    BitFb A, B, C;
    fbInit(A, a, 160, 120);
    fbInit(B, b, 160, 120);
    fbInit(C, c, 160, 120);
    // picks never repeat back to back
    for (uint32_t seed = 1; seed < 50; seed++)
        for (int k = 1; k < 12; k++) CHECK(trip::critterPick(seed, k) != trip::critterPick(seed, k - 1));
    CHECK(trip::critterPick(0, 0) == trip::CR_STICK);
    // every critter draws something on every frame
    for (int cr = 0; cr < 4; cr++)
        for (uint32_t t = 0; t < 4000; t += 100) {
            fbClear(A);
            trip::critterScene(A, (trip::Critter)cr, t);
            int on = 0;
            for (int i = 0; i < 2400; i++) on += __builtin_popcount(a[i]);
            CHECK(on > 60);
        }
    // no hard cuts in the mixed sequence: consecutive 33 ms frames differ by < 60 % of pixels
    uint32_t P = trip::seqMixPeriodMs();
    int worst = 0;
    trip::seqFrameMix(A, B, C, 0, 1234);
    memcpy(prev, a, sizeof(prev));
    for (uint32_t t = 33; t < P; t += 33) {
        trip::seqFrameMix(A, B, C, t, 1234);
        int d = 0;
        for (int i = 0; i < 2400; i++) d += __builtin_popcount(a[i] ^ prev[i]);
        if (d > worst) worst = d;
        memcpy(prev, a, sizeof(prev));
    }
    printf("critters: mixed period %u ms, worst frame-to-frame change %d px of 19200\n", (unsigned)P, worst);
    CHECK(worst < 19200 * 6 / 10);
    // calm idle and the boot splash draw
    fbClear(A);
    trip::calmScene(A, 1500, 3);
    int on = 0;
    for (int i = 0; i < 2400; i++) on += __builtin_popcount(a[i]);
    CHECK(on > 40);
    trip::bootSplash(A, trip::kBootSplashMs, "v1");
    on = 0;
    for (int i = 0; i < 2400; i++) on += __builtin_popcount(a[i]);
    CHECK(on > 400);
}

int main() {
    testSchedule();
    testChirps();
    testLog();
    testReplay();
    testCalFit();
    testTuneLearnLost();
    testFrames();
    testCritters();
    if (fails) { printf("test_field: %d FAILED\n", fails); return 1; }
    printf("test_field: all passed\n");
    return 0;
}
