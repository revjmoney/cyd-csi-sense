// SPDX-License-Identifier: GPL-3.0-or-later
// CYD-CSI-SENSE by JMSCNC, Copyright (C) 2026 Rev. J. Money / JMSCNC (jmscnc.com).
// Licensed GPL-3.0-or-later; keep this attribution (GPLv3 section 7(b), see NOTICE.md).
#include "field.h"

#include <math.h>
#include <stdio.h>
#include <string.h>

namespace csi {
namespace field {

// ---------------- arm ----------------
const char* armName(ArmMode m) {
    switch (m) {
        case ARM_ARMED: return "ARMED";
        case ARM_QUIET: return "QUIET";
        default: return "DISARMED";
    }
}
ArmMode armFromName(const char* s) {
    if (!s) return ARM_DISARMED;
    if (!strcmp(s, "armed") || !strcmp(s, "ARMED") || !strcmp(s, "arm") || !strcmp(s, "1")) return ARM_ARMED;
    if (!strcmp(s, "quiet") || !strcmp(s, "QUIET") || !strcmp(s, "2")) return ARM_QUIET;
    return ARM_DISARMED;
}

static bool dayOn(uint8_t days, int wday) { return (days >> (((wday % 7) + 7) % 7)) & 1; }

int schedMatch(const SchedWindow* w, int n, int wday, int m) {
    for (int i = 0; i < n; i++) {
        const SchedWindow& s = w[i];
        if (!s.used) continue;
        if (s.startMin == s.endMin) {
            if (dayOn(s.days, wday)) return i;
        } else if (s.startMin < s.endMin) {
            if (dayOn(s.days, wday) && m >= s.startMin && m < s.endMin) return i;
        } else {  // overnight: today after start, or tomorrow-morning part of yesterday's window
            if (dayOn(s.days, wday) && m >= s.startMin) return i;
            if (dayOn(s.days, wday + 6) && m < s.endMin) return i;
        }
    }
    return -1;
}

ArmMode ArmResolver::resolve(const SchedWindow* w, int n, bool timeValid, int wday, int minuteOfDay, int* matchOut) {
    int match = timeValid ? schedMatch(w, n, wday, minuteOfDay) : -1;
    if (matchOut) *matchOut = match;
    if (lastMatch != -2 && match != lastMatch) override_ = false;  // a boundary ends a manual override
    lastMatch = match;
    if (match >= 0 && !override_) return w[match].mode;
    return manual;
}

void localTime(uint32_t epoch, int tzMin, int* wday, int* minuteOfDay, int* sec) {
    int64_t t = (int64_t)epoch + (int64_t)tzMin * 60;
    if (t < 0) t = 0;
    int64_t days = t / 86400;
    int64_t rem = t % 86400;
    if (wday) *wday = (int)((days + 4) % 7);  // 1970-01-01 was a Thursday
    if (minuteOfDay) *minuteOfDay = (int)(rem / 60);
    if (sec) *sec = (int)(rem % 60);
}

// civil-from-days (Howard Hinnant), days since 1970-01-01
static void civil(int64_t z, int* y, int* mo, int* d) {
    z += 719468;
    int64_t era = (z >= 0 ? z : z - 146096) / 146097;
    unsigned doe = (unsigned)(z - era * 146097);
    unsigned yoe = (doe - doe / 1460 + doe / 36524 - doe / 146096) / 365;
    int64_t yy = (int64_t)yoe + era * 400;
    unsigned doy = doe - (365 * yoe + yoe / 4 - yoe / 100);
    unsigned mp = (5 * doy + 2) / 153;
    unsigned dd = doy - (153 * mp + 2) / 5 + 1;
    unsigned mm = mp < 10 ? mp + 3 : mp - 9;
    *y = (int)(yy + (mm <= 2));
    *mo = (int)mm;
    *d = (int)dd;
}

void fmtTime(char* out, size_t n, uint32_t epoch, int tzMin, uint32_t upMs) {
    if (!epoch) {
        snprintf(out, n, "up %lu.%01lus", (unsigned long)(upMs / 1000), (unsigned long)((upMs / 100) % 10));
        return;
    }
    int64_t t = (int64_t)epoch + (int64_t)tzMin * 60;
    int y, mo, d;
    civil(t / 86400, &y, &mo, &d);
    int rem = (int)(t % 86400);
    snprintf(out, n, "%04d-%02d-%02d %02d:%02d:%02d", y, mo, d, rem / 3600, (rem / 60) % 60, rem % 60);
}

// ---------------- chirps ----------------
const char* alertName(AlertKind k) {
    static const char* n[AK_COUNT] = {"none", "INTRUDER", "WALK", "NODE LOST", "ARM", "DISARM",
                                      "QUIET", "CAL", "LEARN", "TEST", "NODE BACK"};
    return k < AK_COUNT ? n[k] : "?";
}

AlertKind alertFromName(const char* s) {
    if (!s) return AK_NONE;
    auto eq = [](const char* a, const char* b) {
        for (; *a && *b; a++, b++) {
            char x = *a >= 'a' && *a <= 'z' ? *a - 32 : *a, y = *b >= 'a' && *b <= 'z' ? *b - 32 : *b;
            if (x != y) return false;
        }
        return *a == *b;
    };
    if (eq(s, "lost")) return AK_LOST;
    if (eq(s, "back")) return AK_BACK;
    for (int i = 1; i < AK_COUNT; i++)
        if (eq(s, alertName((AlertKind)i))) return (AlertKind)i;
    return AK_NONE;
}

// on, off, on, off ... 0
static const uint16_t kPIntruder[] = {180, 70, 180, 70, 180, 70, 180, 70, 180, 70, 180, 400,
                                      180, 70, 180, 70, 180, 70, 180, 70, 180, 70, 180, 400,
                                      180, 70, 180, 70, 180, 70, 180, 70, 180, 70, 180, 0};
static const uint16_t kPWalk[] = {60, 0};
static const uint16_t kPLost[] = {400, 300, 400, 300, 400, 0};
static const uint16_t kPArm[] = {80, 80, 80, 0};
static const uint16_t kPDisarm[] = {250, 0};
static const uint16_t kPQuiet[] = {40, 120, 40, 120, 40, 0};
static const uint16_t kPCal[] = {50, 50, 50, 50, 150, 0};
static const uint16_t kPLearn[] = {100, 100, 300, 0};
static const uint16_t kPTest[] = {150, 100, 150, 100, 150, 0};
static const uint16_t kPBack[] = {60, 60, 60, 0};
static const uint16_t kPNone[] = {0};

const uint16_t* chirpSteps(AlertKind k) {
    switch (k) {
        case AK_INTRUDER: return kPIntruder;
        case AK_WALK: return kPWalk;
        case AK_LOST: return kPLost;
        case AK_ARM: return kPArm;
        case AK_DISARM: return kPDisarm;
        case AK_QUIET: return kPQuiet;
        case AK_CAL: return kPCal;
        case AK_LEARN: return kPLearn;
        case AK_TEST: return kPTest;
        case AK_BACK: return kPBack;
        default: return kPNone;
    }
}
uint16_t chirpToneHz(AlertKind k, int step) {
    switch (k) {
        case AK_INTRUDER: return (step / 2) & 1 ? 3200 : 2400;  // two-tone warble
        case AK_LOST: return 1400;
        case AK_WALK: return 3000;
        case AK_DISARM: return 1800;
        default: return 2700;
    }
}
uint16_t relayHoldMs(AlertKind k) {
    switch (k) {
        case AK_INTRUDER: return 5000;
        case AK_TEST: return 500;
        case AK_WALK: return 200;
        case AK_LOST: return 1000;
        default: return 0;
    }
}
uint32_t chirpTotalMs(AlertKind k) {
    uint32_t t = 0;
    for (const uint16_t* p = chirpSteps(k); *p; p++) t += *p;
    return t;
}

const char* outKindName(OutKind k) {
    switch (k) {
        case OUT_BUZZER: return "buzzer";
        case OUT_PIEZO: return "piezo";
        case OUT_RELAY: return "relay";
        default: return "off";
    }
}
OutKind outKindFromName(const char* s) {
    if (!s) return OUT_OFF;
    if (!strcmp(s, "buzzer")) return OUT_BUZZER;
    if (!strcmp(s, "piezo")) return OUT_PIEZO;
    if (!strcmp(s, "relay")) return OUT_RELAY;
    return OUT_OFF;
}
uint16_t defaultMask(OutKind k) {
    if (k == OUT_RELAY) return (uint16_t)((1u << AK_INTRUDER) | (1u << AK_TEST));
    return 0xffff;
}

const char* outPinProblem(int pin, bool cyd) {
    if (pin < 0) return nullptr;  // none
    if (pin > 39) return "no such GPIO";
    if (pin >= 6 && pin <= 11) return "flash pins";
    if (pin >= 34) return "input-only pin";
    if (pin == 1 || pin == 3) return "USB serial";
    if (pin == 20 || pin == 24 || (pin >= 28 && pin <= 31)) return "no such GPIO";
    if (cyd) {
        // ESP32-2432S028R: TFT 2/12/13/14/15, backlight 21, touch 25/32/33/36/39, SD 5/18/19/23
        switch (pin) {
            case 2: case 12: case 13: case 14: case 15: return "display";
            case 21: return "backlight";
            case 25: case 32: case 33: return "touch";
            case 5: case 18: case 19: case 23: return "SD card";
            case 0: return "BOOT button";
            default: return nullptr;  // 22, 27 (CN1/P3), 26 (speaker amp), 4/16/17 (RGB LED)
        }
    }
    if (pin == 2) return "status LED";
    return nullptr;
}

void ChirpPlayer::start(AlertKind k, uint32_t nowMs, OutKind kind) {
    k_ = k;
    out_ = kind;
    t0_ = nowMs;
}

bool ChirpPlayer::busy(uint32_t nowMs) {
    if (k_ == AK_NONE) return false;
    uint32_t total = out_ == OUT_RELAY ? relayHoldMs(k_) : chirpTotalMs(k_);
    if (nowMs - t0_ >= total) { k_ = AK_NONE; return false; }
    return true;
}

bool ChirpPlayer::level(uint32_t nowMs) {
    if (!busy(nowMs)) return false;
    uint32_t t = nowMs - t0_;
    if (out_ == OUT_RELAY) return t < relayHoldMs(k_);
    const uint16_t* p = chirpSteps(k_);
    uint32_t acc = 0;
    for (int i = 0; p[i]; i++) {
        acc += p[i];
        if (t < acc) return (i & 1) == 0;
    }
    return false;
}

uint16_t ChirpPlayer::toneHz(uint32_t nowMs) {
    if (!busy(nowMs)) return 0;
    uint32_t t = nowMs - t0_;
    const uint16_t* p = chirpSteps(k_);
    uint32_t acc = 0;
    for (int i = 0; p[i]; i++) {
        acc += p[i];
        if (t < acc) return (i & 1) == 0 ? chirpToneHz(k_, i) : 0;
    }
    return 0;
}

// ---------------- event log ----------------
const char* evName(uint8_t t) {
    switch (t) {
        case EV_TRIP: return "TRIP";
        case EV_WALK: return "WALK";
        case EV_LOST: return "NODE_LOST";
        case EV_BACK: return "NODE_BACK";
        case EV_ARM: return "ARMED";
        case EV_DISARM: return "DISARMED";
        case EV_QUIET: return "QUIET";
        case EV_LEARN: return "LEARN";
        case EV_CAL: return "CAL";
        case EV_BOOT: return "BOOT";
        case EV_TEST: return "TEST";
        default: return "?";
    }
}

void EventLog::push(const Event& e) {
    ev_[head_] = e;
    head_ = (head_ + 1) % kLogMax;
    if (n_ < kLogMax) n_++;
    total_++;
}
const Event& EventLog::newest(int i) const {
    static Event none;
    if (i < 0 || i >= n_) return none;
    int k = (head_ - 1 - i + 2 * kLogMax) % kLogMax;
    return ev_[k];
}

size_t csvHeader(char* out, size_t n) {
    return (size_t)snprintf(out, n, "epoch,local_time,uptime_s,type,mode,link,node_a,node_b,strength_x\n");
}
size_t csvRow(char* out, size_t n, const Event& e, int tzMin) {
    char t[32];
    if (e.epoch) fmtTime(t, sizeof(t), e.epoch, tzMin, e.upMs);
    else t[0] = 0;
    char link[24] = "";
    if (e.a && e.b) snprintf(link, sizeof(link), "%04X-%04X", e.a, e.b);
    else if (e.a) snprintf(link, sizeof(link), "%04X", e.a);
    char st[12] = "";
    if (e.type == EV_TRIP || e.type == EV_WALK) snprintf(st, sizeof(st), "%.2f", e.x100 / 100.f);
    else if (e.x100) snprintf(st, sizeof(st), "%u", e.x100);
    return (size_t)snprintf(out, n, "%lu,%s,%.1f,%s,%s,%s,%u,%u,%s\n", (unsigned long)e.epoch, t, e.upMs / 1000.0,
                            evName(e.type), armName((ArmMode)e.mode), link, e.numA, e.numB, st);
}

// ---------------- replay ----------------
uint8_t heatLevel(float m, float o) {
    float v = m * 1.6f + o * 0.6f;
    if (v < 0) v = 0;
    if (v > 1) v = 1;
    return (uint8_t)(v * 255.f + 0.5f);
}

void HeatReplay::record(const HeatFrame& f) {
    ring_[head_] = f;
    head_ = (head_ + 1) % kReplayFrames;
    if (n_ < kReplayFrames) n_++;
    if (post_ > 0 && --post_ == 0) {
        // copy oldest -> newest
        lastN_ = n_;
        int start = (head_ - n_ + kReplayFrames) % kReplayFrames;
        for (int i = 0; i < n_; i++) last_[i] = ring_[(start + i) % kReplayFrames];
        haveLast_ = true;
        lastId_ = pendId_;
    }
}

void HeatReplay::trigger(uint32_t eventId) {
    if (post_ > 0) return;  // already capturing; the earlier event owns this window
    pendId_ = eventId;
    int have = n_ < kReplayPre ? n_ : kReplayPre;
    post_ = kReplayFrames - have;
    // drop frames older than the pre-roll so the window is pre + post
    n_ = have;
}

// ---------------- calibration fit ----------------
bool calFit(const CalSample* s, int n, float nDefault, float* rssi0, float* pathN, float* rms) {
    int k = 0;
    double sx = 0, sy = 0, sxx = 0, sxy = 0;
    double minX = 1e9, maxX = -1e9;
    for (int i = 0; i < n; i++) {
        if (!(s[i].meters > 0.05f) || s[i].rssi > -5 || s[i].rssi < -110) continue;
        double x = -10.0 * log10((double)s[i].meters);  // rssi = rssi0 + n * x
        sx += x; sy += s[i].rssi; sxx += x * x; sxy += x * s[i].rssi;
        if (x < minX) minX = x;
        if (x > maxX) maxX = x;
        k++;
    }
    if (!k) return false;
    float nn = nDefault;
    double a;
    // need distances at least 1.5x apart (1.76 dB of x) for a slope
    if (k >= 2 && (maxX - minX) > 1.76) {
        double den = k * sxx - sx * sx;
        double slope = (k * sxy - sx * sy) / den;
        nn = (float)slope;
        if (nn < 1.6f) nn = 1.6f;
        if (nn > 4.5f) nn = 4.5f;
    }
    a = (sy - nn * sx) / k;
    double e2 = 0;
    for (int i = 0; i < n; i++) {
        if (!(s[i].meters > 0.05f) || s[i].rssi > -5 || s[i].rssi < -110) continue;
        double pred = a + nn * (-10.0 * log10((double)s[i].meters));
        e2 += (pred - s[i].rssi) * (pred - s[i].rssi);
    }
    *rssi0 = (float)a;
    *pathN = nn;
    if (rms) *rms = (float)sqrt(e2 / k);
    return true;
}

float learnThreshold(float quietPeak, float sens, float margin) {
    if (sens <= 0) sens = 1;
    float t = quietPeak * sens * margin;
    if (t < 1.0f) t = 1.0f;
    if (t > 12.0f) t = 12.0f;
    return t;
}

}  // namespace field
}  // namespace csi
