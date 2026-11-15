// SPDX-License-Identifier: GPL-3.0-or-later
// CYD-CSI-SENSE by JMSCNC, Copyright (C) 2026 Rev. J. Money / JMSCNC (jmscnc.com).
// Licensed GPL-3.0-or-later; keep this attribution (GPLv3 section 7(b), see NOTICE.md).
//
// Field-test features, portable core (host-tested, no Arduino):
//   * arm / disarm / quiet modes and optional schedule windows
//   * event log ring buffer (+ CSV rows) and a short grid-heatmap replay of the last event
//   * buzzer / relay chirp patterns per alert type (the GPIO driver is out_gpio.cpp)
//   * RSSI log-distance fit for the calibration wizard (every number it gives is an estimate)
//   * output pin checks for a bare ESP32 and the CYD
// Nothing here has been run on hardware yet. Figures are estimates, not measurements.
#pragma once
#include <stddef.h>
#include <stdint.h>

#include "perim_geom.h"

namespace csi {
namespace field {

// ---------------- arm / disarm / quiet ----------------
enum ArmMode : uint8_t { ARM_DISARMED = 0, ARM_ARMED = 1, ARM_QUIET = 2, ARM_COUNT = 3 };
const char* armName(ArmMode m);          // "DISARMED" / "ARMED" / "QUIET"
ArmMode armFromName(const char* s);      // unknown -> ARM_DISARMED

constexpr int kMaxWindows = 4;
struct SchedWindow {
    bool used = false;
    uint8_t days = 0x7f;     // bit0 = Sunday .. bit6 = Saturday
    uint16_t startMin = 0;   // minutes after local midnight, 0..1439
    uint16_t endMin = 0;     // end < start = overnight (crosses midnight); end == start = all day
    ArmMode mode = ARM_ARMED;
};
// Which window (index) covers this local time, or -1. An overnight window that started
// yesterday counts on the day it ends.
int schedMatch(const SchedWindow* w, int n, int wday, int minuteOfDay);

// Manual setting + schedule. A manual press overrides the schedule until the matched
// window changes (enters or leaves a window). With no valid clock the schedule is ignored.
struct ArmResolver {
    ArmMode manual = ARM_DISARMED;
    bool override_ = false;
    int lastMatch = -2;  // -2 = not evaluated yet
    void press(ArmMode m) { manual = m; override_ = true; }
    ArmMode resolve(const SchedWindow* w, int n, bool timeValid, int wday, int minuteOfDay, int* matchOut = nullptr);
};

// local wall clock from a unix epoch + offset (minutes east of UTC)
void localTime(uint32_t epoch, int tzMin, int* wday, int* minuteOfDay, int* sec = nullptr);
// ISO-like "2026-11-14 22:05:31" from epoch + tz; "+123.4s up" style when epoch is 0
void fmtTime(char* out, size_t n, uint32_t epoch, int tzMin, uint32_t upMs);

// ---------------- alert kinds / chirps ----------------
enum AlertKind : uint8_t {
    AK_NONE = 0, AK_INTRUDER = 1, AK_WALK = 2, AK_LOST = 3, AK_ARM = 4, AK_DISARM = 5,
    AK_QUIET = 6, AK_CAL = 7, AK_LEARN = 8, AK_TEST = 9, AK_BACK = 10, AK_COUNT = 11
};
const char* alertName(AlertKind k);
AlertKind alertFromName(const char* s);  // case-insensitive; also "lost" / "back"; unknown -> AK_NONE
// Pattern: alternating on/off durations in ms (first entry is "on"), 0-terminated.
// Piezo tone (Hz) for the on-steps; relay hold (ms) for kinds that close a relay.
const uint16_t* chirpSteps(AlertKind k);
uint16_t chirpToneHz(AlertKind k, int step);
uint16_t relayHoldMs(AlertKind k);
uint32_t chirpTotalMs(AlertKind k);

enum OutKind : uint8_t { OUT_OFF = 0, OUT_BUZZER = 1, OUT_PIEZO = 2, OUT_RELAY = 3, OUT_KIND_COUNT = 4 };
const char* outKindName(OutKind k);
OutKind outKindFromName(const char* s);
struct OutCfg {
    int8_t pin = -1;          // -1 = none
    OutKind kind = OUT_OFF;
    bool activeLow = false;
    uint16_t mask = 0xffff;   // bit per AlertKind that is allowed to fire
};
uint16_t defaultMask(OutKind k);  // relay: INTRUDER + TEST; buzzers: everything
// cyd = true checks against the CYD's display / touch / SD / LED wiring.
// Returns nullptr when fine, else a short reason.
const char* outPinProblem(int pin, bool cyd);

// Plays one pattern at a time. level() is what the pin should be (true = active).
class ChirpPlayer {
public:
    void start(AlertKind k, uint32_t nowMs, OutKind kind);
    bool level(uint32_t nowMs);
    uint16_t toneHz(uint32_t nowMs);  // 0 when silent
    bool busy(uint32_t nowMs);
    AlertKind kind() const { return k_; }
private:
    AlertKind k_ = AK_NONE;
    OutKind out_ = OUT_OFF;
    uint32_t t0_ = 0;
};

// ---------------- event log ----------------
enum EvType : uint8_t {
    EV_TRIP = 1,     // a link tripped while ARMED (alarm) or QUIET (logged only)
    EV_WALK = 2,     // walk-test trip (no alarm)
    EV_LOST = 3, EV_BACK = 4,
    EV_ARM = 5, EV_DISARM = 6, EV_QUIET = 7,
    EV_LEARN = 8,    // baseline learn finished
    EV_CAL = 9,      // calibration wizard CAL on a pair
    EV_BOOT = 10, EV_TEST = 11
};
const char* evName(uint8_t t);
struct Event {
    uint32_t epoch = 0;   // 0 = no wall clock (uptime only)
    uint32_t upMs = 0;
    uint8_t type = 0;
    uint8_t mode = 0;     // ArmMode at the time
    uint16_t a = 0, b = 0;  // link (node ids), or node id in a
    uint8_t numA = 0, numB = 0;  // node numbers when known
    uint16_t x100 = 0;    // link strength x100 (1.00 = threshold), or other value
};
constexpr int kLogMax = 96;
class EventLog {
public:
    void push(const Event& e);
    int count() const { return n_; }
    const Event& newest(int i) const;   // 0 = newest
    uint32_t total() const { return total_; }
    void clear() { n_ = 0; head_ = 0; }
private:
    Event ev_[kLogMax];
    int head_ = 0, n_ = 0;
    uint32_t total_ = 0;
};
// "epoch,local_time,uptime_s,type,mode,link,node_a,node_b,strength" (+ newline)
size_t csvHeader(char* out, size_t n);
size_t csvRow(char* out, size_t n, const Event& e, int tzMin);

// ---------------- grid-heatmap replay ----------------
constexpr int kReplayCells = 64;
constexpr int kReplayFrames = 24;   // 2 Hz -> 12 s
constexpr int kReplayPre = 8;       // 4 s before the event
struct HeatFrame {
    uint8_t v[kReplayCells];  // 0..255 per cell (movement weighted over occupied)
    uint8_t mv[kReplayCells / 8];  // bit: MOVEMENT state
    uint16_t a, b;            // strongest tripped link this frame (0 = none)
    uint32_t upMs;
};
class HeatReplay {
public:
    void record(const HeatFrame& f);       // every map update
    void trigger(uint32_t eventId);        // freeze kReplayPre frames before + the rest after
    bool ready() const { return haveLast_; }
    int lastFrames() const { return lastN_; }
    const HeatFrame& lastFrame(int i) const { return last_[i]; }
    uint32_t lastEventId() const { return lastId_; }
    bool capturing() const { return post_ > 0; }
    int nCells = 0;           // cells at capture
private:
    HeatFrame ring_[kReplayFrames];
    int head_ = 0, n_ = 0;
    int post_ = 0;
    uint32_t pendId_ = 0;
    HeatFrame last_[kReplayFrames];
    int lastN_ = 0;
    bool haveLast_ = false;
    uint32_t lastId_ = 0;
};
uint8_t heatLevel(float scoreMove, float scoreOcc);

// ---------------- calibration fit ----------------
struct CalSample { uint16_t a, b; float meters, rssi; };
// Least-squares log-distance fit rssi = rssi0 - 10 n log10(d / 1 m).
// One sample (or all at ~one distance): keeps nDefault and solves rssi0.
// Returns false with no usable samples. n is clamped to 1.6..4.5.
bool calFit(const CalSample* s, int n, float nDefault, float* rssi0At1m, float* pathN, float* rmsDb);

// ---------------- learn-the-empty-area threshold ----------------
// Quiet-window peak of the raw link score (1.0 = the node's own threshold) -> per-link
// threshold so that peak (times the link's sensitivity) sits below 1/margin.
// Lives in the map core (perim_geom) so perimeter does not depend on field; re-exported here.
using perim::learnThreshold;

}  // namespace field
}  // namespace csi
