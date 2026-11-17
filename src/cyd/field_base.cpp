// SPDX-License-Identifier: GPL-3.0-or-later
// CYD-CSI-SENSE by JMSCNC, Copyright (C) 2026 Rev. J. Money / JMSCNC (jmscnc.com).
// Licensed GPL-3.0-or-later; keep this attribution (GPLv3 section 7(b), see NOTICE.md).
#include "runtime.h"
#include "field_base.h"

#include <Arduino.h>
#include <Preferences.h>
#include <string.h>
#include <sys/time.h>
#include <time.h>

#include "field_map.h"
#include "out_gpio.h"
#include "perim_base.h"
#include "perim_node.h"

using namespace csi;
using namespace csi::field;
using namespace csi::perim;

namespace app {

static SemaphoreHandle_t s_fm;  // field state (lock order: map mutex, then this one)
static inline void L() { xSemaphoreTake(s_fm, portMAX_DELAY); }
static inline void U() { xSemaphoreGive(s_fm); }

static ArmResolver s_arm;
static SchedWindow s_sched[kMaxWindows];
static ArmMode s_eff = ARM_DISARMED;
static bool s_effInit = false;
static int s_match = -1;
static bool s_walk = false, s_test = false, s_invert = false;
static int s_tz = 0;
static bool s_browserTime = false;
static bool s_learning = false;
static uint32_t s_learnLeft = 0;
static int s_learned = -1;

static EventLog* s_log;       // heap (~2 KB)
static HeatReplay* s_rep;     // heap (~3.6 KB)
static ReplayGeom* s_geom;    // heap, captured at the event
static ReplayGeom* s_geomPend;
static uint32_t s_evId = 0;

static bool s_alarm = false;
static uint32_t s_alarmSince = 0, s_alarmUntil = 0;
static AlertKind s_lastKind = AK_NONE;
static uint16_t s_alertSeq = 0;
static uint16_t s_lastA = 0, s_lastB = 0;
static uint8_t s_lastNumA = 0, s_lastNumB = 0;
static float s_lastStr = 0;
static uint32_t s_lastTripMs = 0;
static bool s_haveTrip = false;
static int s_lostN = 0;
static bool s_stateDirty = true;
static uint32_t s_displayTestUntil=0;
static uint32_t s_lastStateMs = 0;

static TripEdges s_trips;  // per-link trip state between ticks (rising edges)
static uint16_t s_prevNodeId[kMaxNodes];
static bool s_prevLost[kMaxNodes];

// pending actions from UI / web, applied in the map task (which owns the map)
static volatile bool s_wantWizStart = false;
static volatile AlertKind s_pendAlert = AK_NONE;
static volatile int s_pendOutPin = -2;
static volatile uint8_t s_pendOutKind = 0, s_pendOutLow = 0;
static volatile uint16_t s_pendOutMask = 0;

// calibration wizard
// Every map link plus every expected pair with both ends live, capped at kMaxLinks. Expected
// pairs can outnumber links (24 nodes = 276 pairs), so overflow is counted and shown.
static constexpr int kWizMaxPairs = kMaxLinks;
static_assert(kWizMaxPairs >= kMaxLinks, "wizard must hold every map link");
static int s_wizDropped = 0;
static WizStep s_wiz = WZ_OFF;
static int s_wizN = 0, s_wizIdx = 0;
static uint16_t s_wizA[kWizMaxPairs], s_wizB[kWizMaxPairs];
static uint8_t s_wizNumA[kWizMaxPairs], s_wizNumB[kWizMaxPairs];
static float s_wizPeak = 0;
static bool s_wizTripped = false;
static float s_wizRs[12];
static int s_wizRn = 0, s_wizRh = 0;
static float s_wizSuggest = 0;
static bool s_wizSuggestTape = false;
static char s_wizMsg[48] = "";
static constexpr int kCalMax = 32;
static CalSample s_cal[kCalMax];
static int s_calN = 0;
static float s_fitR0 = 0, s_fitN = 0, s_fitRms = 0;
static bool s_fitOk = false;

// ---------------- persistence ----------------
static void saveField() {
    Preferences pr;
    pr.begin("field", false);
    pr.putUChar("manual", (uint8_t)s_arm.manual);
    pr.putBytes("sched", s_sched, sizeof(s_sched));
    pr.putShort("tz", (int16_t)s_tz);
    pr.putUChar("inv", s_invert ? 1 : 0);
    pr.end();
}
static void loadField() {
    Preferences pr;
    if (!pr.begin("field", true)) return;
    uint8_t m = pr.getUChar("manual", ARM_DISARMED);
    s_arm.manual = m < ARM_COUNT ? (ArmMode)m : ARM_DISARMED;
    SchedWindow tmp[kMaxWindows];
    if (pr.getBytes("sched", tmp, sizeof(tmp)) == sizeof(tmp)) memcpy(s_sched, tmp, sizeof(tmp));
    s_tz = pr.getShort("tz", 0);
    s_invert = pr.getUChar("inv", 0) != 0;
    pr.end();
}
static void saveCal() {
    Preferences pr;
    pr.begin("fieldcal", false);
    pr.putBytes("s", s_cal, s_calN * sizeof(CalSample));
    pr.end();
}
static void loadCal() {
    Preferences pr;
    if (!pr.begin("fieldcal", true)) return;
    s_calN = (int)(pr.getBytes("s", s_cal, sizeof(s_cal)) / sizeof(CalSample));
    pr.end();
    s_fitOk = s_calN > 0 && calFit(s_cal, s_calN, 2.5f, &s_fitR0, &s_fitN, &s_fitRms);
}

// ---------------- time ----------------
static bool timeValid(uint32_t* epoch) {
    time_t t = time(nullptr);
    if (epoch) *epoch = t > 1600000000 ? (uint32_t)t : 0;
    return t > 1600000000;
}
static const char* timeSrc() {
    if (!timeValid(nullptr)) return "uptime";
    return s_browserTime ? "browser" : "ntp";
}

// ---------------- events ----------------
static void logEv(uint8_t type, uint16_t a, uint16_t b, uint8_t na, uint8_t nb, uint16_t x100, uint32_t now) {
    Event e;
    timeValid(&e.epoch);
    e.upMs = now;
    e.type = type;
    e.mode = (uint8_t)s_eff;
    e.a = a;
    e.b = b;
    e.numA = na;
    e.numB = nb;
    e.x100 = x100;
    s_log->push(e);
    s_evId++;
    Serial.printf("# event %s %04X-%04X %.2f\n", evName(type), a, b, x100 / 100.f);
}

static void alert(AlertKind k) {
    s_lastKind = k;
    s_alertSeq++;
    s_stateDirty = true;
    outFire(k);  // the master's own buzzer / relay
}

static uint8_t numOf(const PerimMap& m, uint16_t id) {
    int i = m.findNode(id);
    return i >= 0 ? m.nodes[i].nodeNum : 0;
}

static void captureGeom(const PerimMap& m, const MapMorph& disp, ReplayGeom& g, uint16_t a, uint16_t b,
                        uint32_t now) {
    g.grid = m.grid;
    g.nNodes = 0;
    for (int i = 0; i < kMaxNodes; i++) {
        const MapNode& n = m.nodes[i];
        if (!n.used || g.nNodes >= kMaxNodes) continue;
        g.nodes[g.nNodes++] = {n.id, disp.x(m, i), disp.y(m, i), n.nodeNum};
    }
    g.nLinks = 0;
    for (auto& l : m.links) {
        if (!l.used || g.nLinks >= kMaxLinks) continue;
        g.links[g.nLinks++] = {l.a, l.b};
    }
    g.eventUpMs = now;
    timeValid(&g.eventEpoch);
    g.a = a;
    g.b = b;
}

// ---------------- wizard helpers ----------------
static void wizBuild(const PerimMap& m) {
    s_wizN = 0;
    int dropped = 0;
    int n = wizardPairs(m, s_wizA, s_wizB, s_wizNumA, s_wizNumB, kWizMaxPairs, &dropped);
    s_wizN = n;
    s_wizDropped = dropped;
    if (dropped) Serial.printf("# wizard: %d pairs listed, %d more did not fit (max %d)\n", n, dropped, kWizMaxPairs);
}
static void wizResetPair() {
    s_wizPeak = 0;
    s_wizTripped = false;
    s_wizRn = s_wizRh = 0;
    s_wizSuggest = 0;
    s_wizSuggestTape = false;
}

// ---------------- map hook ----------------
// fieldOnMap runs these steps in order, every 500 ms on the master, under the map mutex and
// the field mutex. Each step only touches the field state it names.

// pending UI / web actions that need the map
static void applyPending(const PerimMap& m, uint32_t now) {
    if (s_wantWizStart) {
        s_wantWizStart = false;
        wizBuild(m);
        s_wizIdx = 0;
        wizResetPair();
        s_wiz = s_wizN ? WZ_STAND_A : WZ_OFF;
        snprintf(s_wizMsg, sizeof(s_wizMsg), "%s", s_wizN ? "stand at node A" : "no pairs yet: wait for links");
        s_stateDirty = true;
    }
    if (s_pendAlert != AK_NONE) {
        alert(s_pendAlert);
        logEv(EV_TEST, 0, 0, 0, 0, (uint16_t)s_pendAlert, now);
        s_pendAlert = AK_NONE;
    }
}

// effective mode: manual + schedule; learn-window status
static void tickArm(const PerimMap& m, uint32_t now) {
    uint32_t ep = 0;
    bool tv = timeValid(&ep);
    int wd = 0, mod = 0;
    if (tv) localTime(ep, s_tz, &wd, &mod);
    ArmMode eff = s_arm.resolve(s_sched, kMaxWindows, tv, wd, mod, &s_match);
    if (!s_effInit) { s_eff = eff; s_effInit = true; }
    if (eff != s_eff) {
        s_eff = eff;
        logEv(eff == ARM_ARMED ? EV_ARM : eff == ARM_QUIET ? EV_QUIET : EV_DISARM, 0, 0, 0, 0, 0, now);
        alert(eff == ARM_ARMED ? AK_ARM : eff == ARM_QUIET ? AK_QUIET : AK_DISARM);
        if (eff != ARM_ARMED) s_alarm = false;
    }
    s_learning = m.learning(now);
    s_learnLeft = s_learning ? m.learnUntilMs - now : 0;
}

// rising edges of tuned link trips this tick (TripEdges, field_map.h); log each new trip
// as WALK or TRIP, at most 4 per tick and none while learning
static void scanTrips(const PerimMap& m, TripScan& t, uint32_t now) {
    s_trips.scan(m, t);
    if (s_learning) return;
    int logged = 0;
    for (int k = 0; k < t.nEdges && k < TripScan::kKeep && logged < 4; k++) {
        const MapLink& l = m.links[t.edges[k]];
        uint16_t x = (uint16_t)(l.eff * 100 > 65535 ? 65535 : l.eff * 100);
        if (s_walk) { logEv(EV_WALK, l.a, l.b, numOf(m, l.a), numOf(m, l.b), x, now); logged++; }
        else if (s_eff != ARM_DISARMED) { logEv(EV_TRIP, l.a, l.b, numOf(m, l.a), numOf(m, l.b), x, now); logged++; }
    }
}

// a new trip: remember it, raise WALK / INTRUDER, start the heatmap replay capture
static void onTripEdge(const PerimMap& m, const MapMorph& disp, const TripScan& t, uint32_t now) {
    s_lastA = t.edgeA;
    s_lastB = t.edgeB;
    s_lastNumA = numOf(m, t.edgeA);
    s_lastNumB = numOf(m, t.edgeB);
    s_lastStr = t.edgeStr;
    s_lastTripMs = now;
    s_haveTrip = true;
    s_stateDirty = true;
    if (s_walk) alert(AK_WALK);
    else if (s_eff == ARM_ARMED) {
        if (!s_alarm) { s_alarm = true; s_alarmSince = now; alert(AK_INTRUDER); }
        s_alarmUntil = now + 10000;
    }
    if ((s_walk || s_eff != ARM_DISARMED) && !s_rep->capturing()) {
        s_rep->trigger(s_evId);
        captureGeom(m, disp, *s_geomPend, t.edgeA, t.edgeB, now);
    }
}

// alarm hold / clear
static void tickAlarm(bool anyTrip, uint32_t now) {
    if (s_alarm && (s_walk || s_eff != ARM_ARMED)) { s_alarm = false; s_stateDirty = true; }
    if (s_alarm && anyTrip && s_eff == ARM_ARMED) s_alarmUntil = now + 10000;
    if (s_alarm && (int32_t)(now - s_alarmUntil) > 0) { s_alarm = false; s_stateDirty = true; }
}

// NODE LOST / back
static void tickLost(const PerimMap& m, uint32_t now) {
    int lost = 0;
    for (int i = 0; i < kMaxNodes; i++) {
        const MapNode& n = m.nodes[i];
        if (!n.used) { s_prevNodeId[i] = 0; s_prevLost[i] = false; continue; }
        if (s_prevNodeId[i] != n.id) { s_prevNodeId[i] = n.id; s_prevLost[i] = n.lost; }
        if (n.lost) lost++;
        if (n.lost != s_prevLost[i]) {
            s_prevLost[i] = n.lost;
            logEv(n.lost ? EV_LOST : EV_BACK, n.id, 0, n.nodeNum, 0, 0, now);
            if (s_eff == ARM_ARMED || s_walk) alert(n.lost ? AK_LOST : AK_BACK);
            s_stateDirty = true;
        }
    }
    if (lost != s_lostN) { s_lostN = lost; s_stateDirty = true; }
}

// heatmap frame for the replay
static void recordHeat(const PerimMap& m, uint32_t now) {
    HeatFrame f = {};
    int nc = m.nCells < kReplayCells ? m.nCells : kReplayCells;
    for (int i = 0; i < nc; i++) {
        f.v[i] = heatLevel(m.cells[i].scoreMove, m.cells[i].scoreOcc);
        if (m.cells[i].state == CELL_MOVE) f.mv[i / 8] |= (uint8_t)(1u << (i % 8));
    }
    float bs = 0;
    for (auto& l : m.links)
        if (l.used && l.trip && l.eff > bs) { bs = l.eff; f.a = l.a; f.b = l.b; }
    f.upMs = now;
    bool wasCap = s_rep->capturing();
    s_rep->nCells = nc;
    s_rep->record(f);
    if (wasCap && !s_rep->capturing()) memcpy(s_geom, s_geomPend, sizeof(ReplayGeom));
}

// calibration wizard: one link's live peak / trip / RSSI samples
static void wizSampleLink(const PerimMap& m, const MapLink& l, uint16_t lo, uint16_t hi, uint32_t now) {
    float raw = l.score(now);
    if (s_wiz == WZ_WALK) {
        if (raw > s_wizPeak) s_wizPeak = raw;
        if (l.trip) s_wizTripped = true;
    }
    bool fresh = (l.tAB && now - l.tAB < 1500) || (l.tBA && now - l.tBA < 1500);
    if (s_wiz == WZ_AT_B && fresh && l.rssi > -100 && l.rssi < 0) {
        s_wizRs[s_wizRh] = l.rssi;
        s_wizRh = (s_wizRh + 1) % 12;
        if (s_wizRn < 12) s_wizRn++;
    }
    LinkRange lr = linkRange(lo, hi, l.rssi, m.range, m.tapes, m.nTapes);
    if (lr.valid) { s_wizSuggest = lr.meters; s_wizSuggestTape = lr.tape; }
}

// calibration wizard live data
static void tickWizard(const PerimMap& m, uint32_t now) {
    if (s_wiz != WZ_WALK && s_wiz != WZ_AT_B && s_wiz != WZ_STAND_A) return;
    uint16_t a = s_wizA[s_wizIdx], b = s_wizB[s_wizIdx];
    uint16_t lo = a < b ? a : b, hi = a < b ? b : a;
    for (auto& l : m.links)
        if (l.used && l.a == lo && l.b == hi) wizSampleLink(m, l, lo, hi, now);
    int ti = findTape(m.tapes, m.nTapes, lo, hi);
    if (ti >= 0) { s_wizSuggest = m.tapes[ti].meters; s_wizSuggestTape = true; }
}

// build PT_STATE: on change, else once a second
static bool buildState(uint32_t now, PState& out) {
    bool send = s_stateDirty || now - s_lastStateMs >= 1000;
    if (!send) return false;
    out = PState();
    out.mode = (uint8_t)s_eff;
    out.flags = (s_walk ? SF_WALK : 0) | (s_alarm ? SF_ALARM : 0) | (s_invert ? SF_INVERT : 0) |
                (s_test ? SF_TEST : 0) | (s_learning ? SF_LEARN : 0) | (s_match >= 0 ? SF_SCHED : 0) |
                (perimTheme()==THEME_COLOR ? SF_COLOR : 0) |
                ((s_displayTestUntil && (int32_t)(s_displayTestUntil-now)>0) ? SF_DISPLAY_TEST : 0);
    out.alertKind = (uint8_t)s_lastKind;
    out.alertSeq = s_alertSeq;
    out.linkA = s_haveTrip ? s_lastA : 0;
    out.linkB = s_haveTrip ? s_lastB : 0;
    float st = s_lastStr * 10.f;
    out.strengthx10 = (uint8_t)(st > 255 ? 255 : st < 0 ? 0 : st);
    out.lostN = (uint8_t)(s_lostN > 255 ? 255 : s_lostN);
    out.wizStep = (uint8_t)s_wiz;
    out.wizA = s_wiz ? s_wizA[s_wizIdx] : 0;
    out.wizB = s_wiz ? s_wizB[s_wizIdx] : 0;
    s_lastStateMs = now;
    s_stateDirty = false;
    return true;
}

bool fieldOnMap(PerimMap& m, const MapMorph& disp, uint32_t now, PState& out) {
    if (!s_fm) return false;
    L();
    if(s_displayTestUntil && (int32_t)(now-s_displayTestUntil)>=0) {s_displayTestUntil=0;s_stateDirty=true;}
    applyPending(m, now);
    tickArm(m, now);
    TripScan t;
    scanTrips(m, t, now);
    if (t.anyEdge && !s_learning) onTripEdge(m, disp, t, now);
    tickAlarm(t.anyTrip, now);
    tickLost(m, now);
    recordHeat(m, now);
    tickWizard(m, now);
    bool send = buildState(now, out);
    U();
    return send;
}

void fieldOnLearnDone(int n) {
    if (!s_fm) return;
    L();
    s_learned = n;
    logEv(EV_LEARN, 0, 0, 0, 0, (uint16_t)n, millis());
    alert(AK_LEARN);
    U();
}

void fieldQueueOut(int pin, uint8_t kind, bool low, uint16_t mask) {
    s_pendOutKind = kind;
    s_pendOutLow = low;
    s_pendOutMask = mask;
    s_pendOutPin = pin;  // last: marks it pending
}

void fieldDisplayTest(bool outputs) {
    if(perimActive() && !perimIsMaster()) return;
    if(!s_fm) fieldBegin();
    L();
    s_displayTestUntil=millis()+25000;
    if(!s_displayTestUntil)s_displayTestUntil=1;
    s_stateDirty=true;
    if(outputs) {
        if(perimActive()) s_pendAlert=AK_TEST;
        else {
#ifdef CSI_ROLE_CYD
            outBegin(true);
#else
            outBegin(false);
#endif
            alert(AK_TEST);logEv(EV_TEST,0,0,0,0,AK_TEST,millis());
        }
    }
    else logEv(EV_TEST,0,0,0,0,0,millis());
    U();
}

void fieldLoop() {
    // Save only actual master-style changes, so followers retain the choice on failover.
    if(perimActive() && !perimIsMaster()) {
        StateCache state;
        if(nodeCopyState(state) && millis()-state.rxMs<6000) {
            UiTheme theme=(state.s.flags&SF_COLOR)?THEME_COLOR:THEME_RETRO;
            if(theme!=perimTheme())perimSetTheme(theme);
        }
    }
    if (s_pendOutPin != -2) {
        OutCfg c;
        c.pin = (int8_t)s_pendOutPin;
        c.kind = (OutKind)(s_pendOutKind < OUT_KIND_COUNT ? s_pendOutKind : 0);
        c.activeLow = s_pendOutLow;
        c.mask = s_pendOutMask ? s_pendOutMask : defaultMask(c.kind);
        s_pendOutPin = -2;
        if (outSetConfig(c)) nodeSetOutInfo(c.pin, (uint8_t)c.kind, c.activeLow);
        Serial.printf("# out pin %d %s %s\n", c.pin, outKindName(c.kind), outLastError());
    }
}

void fieldInstall() {
    PerimFieldHooks h = {};
    h.begin = fieldBegin;
    h.onMap = fieldOnMap;
    h.onLearnDone = fieldOnLearnDone;
    h.queueOut = fieldQueueOut;
    perimSetFieldHooks(h);
}

void fieldBegin() {
    if (s_fm) return;
    s_fm = static_cast<SemaphoreHandle_t>(runtime::createMutex(runtime::Mutex::Field));
    if(!s_log)s_log = runtime::make<EventLog>(runtime::Memory::EventLog);
    if(!s_rep)s_rep = runtime::make<HeatReplay>(runtime::Memory::Replay);
    if(!s_geom)s_geom = runtime::make<ReplayGeom>(runtime::Memory::ReplayGeom);
    if(!s_geomPend)s_geomPend = runtime::make<ReplayGeom>(runtime::Memory::ReplayPending);
    if(!s_fm || !s_log || !s_rep || !s_geom || !s_geomPend){
        s_fm=nullptr;  // mutex lifetime belongs to the controller
        Serial.println("# resource fault: field service unavailable");return;
    }
    loadField();
    loadCal();
    L();
    logEv(EV_BOOT, 0, 0, 0, 0, 0, millis());
    U();
}

const char* wizStepName(WizStep s) {
    switch (s) {
        case WZ_STAND_A: return "STAND AT A";
        case WZ_WALK: return "WALK TO B";
        case WZ_AT_B: return "AT B: CAL";
        case WZ_DONE: return "DONE";
        default: return "OFF";
    }
}

void fieldView(FieldView& v) {
    memset(&v, 0, sizeof(v));
    if (!s_fm) return;
    uint32_t now = millis();
    L();
    v.manual = s_arm.manual;
    v.eff = s_eff;
    v.overrideOn = s_arm.override_;
    v.schedMatch = s_match;
    v.schedOn = false;
    for (auto& w : s_sched) v.schedOn |= w.used;
    if(s_displayTestUntil && (int32_t)(now-s_displayTestUntil)>=0)s_displayTestUntil=0;
    v.displayTest=s_displayTestUntil && (int32_t)(s_displayTestUntil-now)>0;
    v.walk = s_walk;
    v.test = s_test;
    v.invert = s_invert;
    v.learning = s_learning;
    v.learnLeftMs = s_learnLeft;
    v.learnedLinks = s_learned;
    v.alarm = s_alarm;
    v.alarmAgeMs = s_alarm ? now - s_alarmSince : 0;
    v.lastKind = s_lastKind;
    v.lastA = s_lastA;
    v.lastB = s_lastB;
    v.lastNumA = s_lastNumA;
    v.lastNumB = s_lastNumB;
    v.lastStrength = s_lastStr;
    v.lastTripAgeMs = s_haveTrip ? now - s_lastTripMs : 0xffffffffu;
    v.lostN = s_lostN;
    v.timeValid = timeValid(&v.epoch);
    v.tzMin = s_tz;
    v.timeSrc = timeSrc();
    v.evTotal = s_log ? s_log->total() : 0;
    v.wiz = s_wiz;
    v.wizIdx = s_wizIdx;
    v.wizN = s_wizN;
    if (s_wiz && s_wizIdx < s_wizN) {
        v.wizA = s_wizA[s_wizIdx];
        v.wizB = s_wizB[s_wizIdx];
        v.wizNumA = s_wizNumA[s_wizIdx];
        v.wizNumB = s_wizNumB[s_wizIdx];
    }
    v.wizPeak = s_wizPeak;
    v.wizTripped = s_wizTripped;
    v.wizSamples = s_wizRn;
    float sum = 0;
    for (int i = 0; i < s_wizRn; i++) sum += s_wizRs[i];
    v.wizRssi = s_wizRn ? sum / s_wizRn : 0;
    v.wizSuggestM = s_wizSuggest;
    v.wizSuggestTape = s_wizSuggestTape;
    snprintf(v.wizMsg, sizeof(v.wizMsg), "%s", s_wizMsg);
    v.wizDropped = s_wizDropped;
    v.calSamples = s_calN;
    v.fitRssi0 = s_fitR0;
    v.fitN = s_fitN;
    v.fitRms = s_fitRms;
    v.fitValid = s_fitOk;
    U();
}

void fieldArm(ArmMode m) {
    if (!s_fm) return;
    L();
    s_arm.press(m);
    saveField();
    s_stateDirty = true;
    U();
}
void fieldWalk(bool on) {
    if (!s_fm) return;
    L();
    s_walk = on;
    if (on) s_alarm = false;
    s_stateDirty = true;
    U();
}
void fieldTest(bool on) {
    if (!s_fm) return;
    L();
    s_test = on;
    s_stateDirty = true;
    U();
}
void fieldInvert(bool on) {
    if (!s_fm) return;
    L();
    s_invert = on;
    saveField();
    s_stateDirty = true;
    U();
}
void fieldSetSched(int i, const SchedWindow& w) {
    if (!s_fm || i < 0 || i >= kMaxWindows) return;
    L();
    s_sched[i] = w;
    if (s_sched[i].startMin > 1439) s_sched[i].startMin = 1439;
    if (s_sched[i].endMin > 1439) s_sched[i].endMin = 1439;
    if (s_sched[i].mode >= ARM_COUNT) s_sched[i].mode = ARM_ARMED;
    saveField();
    U();
}
void fieldSched(SchedWindow* out) {
    if (!s_fm) return;
    L();
    memcpy(out, s_sched, sizeof(s_sched));
    U();
}
void fieldSyncTime(uint32_t epoch, int tzMin) {
    if (epoch < 1600000000u) return;
    struct timeval tv = {(time_t)epoch, 0};
    settimeofday(&tv, nullptr);
    if (!s_fm) return;
    L();
    s_browserTime = true;
    if (tzMin > -14 * 60 && tzMin < 15 * 60) s_tz = tzMin;
    saveField();
    U();
}
void fieldChirp(AlertKind k) { s_pendAlert = k; }
void fieldClearLog() {
    if (!s_fm) return;
    L();
    s_log->clear();
    U();
}
int fieldEvents(Event* out, int max) {
    if (!s_fm) return 0;
    L();
    int n = s_log->count() < max ? s_log->count() : max;
    for (int i = 0; i < n; i++) out[i] = s_log->newest(i);
    U();
    return n;
}
int fieldTz() { return s_tz; }

int fieldReplay(HeatFrame* frames, int max, ReplayGeom& g, int* nCells) {
    if (!s_fm) return 0;
    L();
    int n = 0;
    if (s_rep->ready()) {
        n = s_rep->lastFrames() < max ? s_rep->lastFrames() : max;
        for (int i = 0; i < n; i++) frames[i] = s_rep->lastFrame(i);
        memcpy(&g, s_geom, sizeof(ReplayGeom));
        if (nCells) *nCells = s_rep->nCells;
    }
    U();
    return n;
}

// ---------------- wizard actions ----------------
void fieldWizStart() { s_wantWizStart = true; }
void fieldWizStop() {
    if (!s_fm) return;
    L();
    s_wiz = WZ_OFF;
    s_stateDirty = true;
    U();
}
void fieldWizNext() {
    if (!s_fm) return;
    L();
    if (s_wiz == WZ_STAND_A) { s_wiz = WZ_WALK; s_wizPeak = 0; s_wizTripped = false; snprintf(s_wizMsg, sizeof(s_wizMsg), "walk the line A -> B"); }
    else if (s_wiz == WZ_WALK) { s_wiz = WZ_AT_B; s_wizRn = s_wizRh = 0; snprintf(s_wizMsg, sizeof(s_wizMsg), "at B: step away 1 m, enter dist, CAL"); }
    s_stateDirty = true;
    U();
}
void fieldWizBack() {
    if (!s_fm) return;
    L();
    if (s_wiz == WZ_AT_B) s_wiz = WZ_WALK;
    else if (s_wiz == WZ_WALK) s_wiz = WZ_STAND_A;
    else if (s_wiz == WZ_STAND_A && s_wizIdx > 0) { s_wizIdx--; wizResetPair(); }
    else if (s_wiz == WZ_DONE && s_wizN) { s_wiz = WZ_STAND_A; s_wizIdx = s_wizN - 1; wizResetPair(); }
    s_stateDirty = true;
    U();
}
static void wizAdvanceLocked() {
    s_wizIdx++;
    wizResetPair();
    if (s_wizIdx >= s_wizN) { s_wiz = WZ_DONE; s_wizIdx = s_wizN ? s_wizN - 1 : 0; snprintf(s_wizMsg, sizeof(s_wizMsg), "all pairs done"); }
    else { s_wiz = WZ_STAND_A; snprintf(s_wizMsg, sizeof(s_wizMsg), "stand at node A"); }
    s_stateDirty = true;
}
void fieldWizSkip() {
    if (!s_fm) return;
    L();
    if (s_wiz != WZ_OFF && s_wiz != WZ_DONE) wizAdvanceLocked();
    U();
}
bool fieldWizCal(float meters) {
    if (!s_fm || !(meters > 0.1f) || meters > 200.f) return false;
    L();
    if (s_wiz != WZ_AT_B || s_wizIdx >= s_wizN) { U(); return false; }
    uint16_t a = s_wizA[s_wizIdx], b = s_wizB[s_wizIdx];
    uint8_t na = s_wizNumA[s_wizIdx], nb = s_wizNumB[s_wizIdx];
    int ns = s_wizRn;
    float sum = 0;
    for (int i = 0; i < ns; i++) sum += s_wizRs[i];
    bool haveR = ns >= 3;
    if (haveR) {
        CalSample cs = {a, b, meters, sum / ns};
        int k = 0;
        for (; k < s_calN; k++) if ((s_cal[k].a == a && s_cal[k].b == b) || (s_cal[k].a == b && s_cal[k].b == a)) break;
        if (k == s_calN) {
            if (s_calN < kCalMax) s_calN++;
            else { memmove(s_cal, s_cal + 1, sizeof(CalSample) * (kCalMax - 1)); k = kCalMax - 1; }
        }
        s_cal[k] = cs;
        s_fitOk = calFit(s_cal, s_calN, 2.5f, &s_fitR0, &s_fitN, &s_fitRms);
        saveCal();
    }
    snprintf(s_wizMsg, sizeof(s_wizMsg), haveR ? "CAL ok: tape + RSSI sample" : "tape saved, no RSSI yet");
    logEv(EV_CAL, a, b, na, nb, (uint16_t)(meters * 100), millis());
    alert(AK_CAL);
    float r0 = s_fitR0, pn = s_fitN;
    bool fit = haveR && s_fitOk;
    wizAdvanceLocked();
    U();
    // map calls outside the field lock (lock order)
    perimSetTape(a, b, meters);
    if (fit) perimSetRange(r0, pn, true);
    return true;
}
void fieldCalClear() {
    if (!s_fm) return;
    L();
    s_calN = 0;
    s_fitOk = false;
    saveCal();
    U();
}

}  // namespace app
