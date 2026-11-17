// SPDX-License-Identifier: GPL-3.0-or-later
// CYD-CSI-SENSE by JMSCNC, Copyright (C) 2026 Rev. J. Money / JMSCNC (jmscnc.com).
// Licensed GPL-3.0-or-later; keep this attribution (GPLv3 section 7(b), see NOTICE.md).
// Portable sensing logic on top of csi_dsp: per-link trackers, presence fusion,
// breathing, and the zone fingerprint classifier. No Arduino dependencies.
#pragma once
#include "csi_dsp.h"

namespace csi {

constexpr int kNumLinks = 3;
enum LinkId : int { LINK_ROUTER_CYD = 0, LINK_ROUTER_HELPER = 1, LINK_HELPER_CYD = 2 };
const char* linkName(int id);       // "rtr>cyd" ...
constexpr float kTickHz = 10.0f;    // every link is resampled to 10 Hz
constexpr int kHist = 256;          // 25.6 s of history (breathing FFT length)
constexpr int kMotionWin = 20;      // 2 s moving variance
constexpr int kProfileWin = 30;     // 3 s static-profile window
constexpr int kZoneWin = 10;        // 1 s zone feature window
constexpr int kZoneDims = kNumLinks * kLinkDims;
constexpr int kFullWin = 32;        // ticks of full 26-dim history kept (>= motion/profile/zone windows)

enum class Presence : uint8_t { Calibrating, Empty, Still, Moving, NoSignal };
const char* presenceName(Presence p);

// A link's empty-room reference, saved per access point so a known spot reloads fast
// and a moved phone / router is noticed.
struct BaselineSnap {
    uint8_t ok = 0;
    float motionMean = 0, motionStd = 0;
    float mean[kLinkDims] = {}, sd[kLinkDims] = {};
};

class LinkTracker {
public:
    void reset();
    // called once per 100 ms tick; bin = new 10 Hz sample or nullptr (hold last)
    void tick(const Bin* bin, uint32_t nowMs);

    bool fresh() const { return fresh_; }
    bool hasData() const { return filled_ > 0; }
    float rate() const { return rate_; }         // packets / s feeding this link
    float rssi() const { return rssi_; }
    const float* lastAmp() const { return lastAmp_; }  // 52 normalised amplitudes

    float motion() const { return motion_; }      // raw moving-std score
    float deviation() const { return dev_; }      // RMS of the 6 largest z: 3 s profile vs empty room

    // baseline: collect while calibrating, then freeze; adapt() nudges it while empty
    void baselineStart();
    bool baselineFinish();                        // false if not enough data
    bool baselined() const { return baselined_; }
    float baseMotionMean() const { return bmMean_; }
    float baseMotionStd() const { return bmStd_; }
    void adapt(float alpha);
    void snapshot(BaselineSnap& out) const;
    // RMS z-distance between our current empty-room profile and another one
    float profileDistance(const BaselineSnap& other) const;
    // how far the adaptive baseline has wandered since calibration (RMS z)
    float drift() const;

    // series access (oldest -> newest). series(): amplitude bands only (dim < kBands), n <= kHist.
    // windowMean(): all 26 dims (13 amp bands then 13 pd bands), n <= kFullWin.
    int filled() const { return filled_; }
    int gapsInHistory() const { return gaps_; }
    void series(int dim, int n, float* out) const;
    void windowMean(int n, float* out26) const;   // mean of last n ticks per dim

private:
    float amp_[kHist][kBands];        // long history, amplitude bands (breathing)
    float full_[kFullWin][kLinkDims]; // short history, all dims (motion, profile, zones)
    bool real_[kHist];
    int head_ = 0, fhead_ = 0, filled_ = 0, gaps_ = 0;
    uint32_t lastRealMs_ = 0;
    bool fresh_ = false;
    float rate_ = 0, rssi_ = -100;
    float lastAmp_[kSubcarriers] = {};
    float motion_ = 0, dev_ = 0;
    // baseline
    bool collecting_ = false, baselined_ = false;
    Welford bm_, bp_[kLinkDims];
    float bmMean_ = 0, bmStd_ = 0;
    float bpMean_[kLinkDims] = {}, bpStd_[kLinkDims] = {}, calMean_[kLinkDims] = {};
    const float* at(int ago) const { return full_[(fhead_ - 1 - ago + kFullWin) % kFullWin]; }
};

struct Thresholds {
    float kMove = 4.0f;
    float kStill = 3.0f;
};

struct PresenceOut {
    Presence state = Presence::Calibrating;
    int motionLevel = 0;              // 0..100, 50 == moving threshold
    float ratio[kNumLinks] = {};      // per-link motion / threshold
    float devRatio[kNumLinks] = {};   // per-link deviation / kStill
    int breathLink = -1;
    BreathResult breath;              // valid only when trustworthy
    float bpmSmooth = 0;
    int calibPercent = 0;
    float drift = 0;                  // max over links of LinkTracker::drift()
    // CONTACT: disturbance rose above the empty-room baseline. Strength is signal disturbance
    // relative to threshold (1.0 = threshold) - NOT distance, NOT bearing.
    bool contact = false;
    uint32_t contactSinceMs = 0;
    float strength = 0;               // max over links of max(motion ratio, static-change ratio)
    float strengthSlope = 0;          // per second, relative to the current strength level
    int trend = 0;                    // +1 CLOSING (stronger), -1 OPENING (weaker), 0 steady
    int contactLink = -1;             // most disturbed link: a rough "which side" hint only
    bool justCalibrated = false;      // true for the one update where the baseline froze
};

class PresenceEngine {
public:
    void begin(uint32_t nowMs, uint32_t baselineMs);
    void rebaseline(uint32_t nowMs) { begin(nowMs, baselineMs_); }
    // call every 100 ms after the links ticked
    const PresenceOut& update(LinkTracker* links, const Thresholds& th, uint32_t nowMs);
    const PresenceOut& out() const { return out_; }
private:
    PresenceOut out_;
    uint32_t start_ = 0, baselineMs_ = 30000, lastMoveMs_ = 0, lastPresentMs_ = 0, emptySinceMs_ = 0;
    uint32_t lastBreathMs_ = 0;
    bool moving_ = false, calibrating_ = true, calibStarted_ = false;
    static constexpr int kTrendN = 40;  // 4 s of strength at 10 Hz
    float strHist_[kTrendN] = {};
    int strHead_ = 0, strN_ = 0;
    uint32_t lastContactMs_ = 0;
    void updateContact(uint32_t nowMs);
    int ticks_ = 0;
};

// ---- Zone fingerprints -----------------------------------------------------------
constexpr int kMaxZones = 8;
constexpr int kZoneSamples = 20;   // one 1 s window per second for ~20 s
constexpr int kZoneNameLen = 12;

struct ZoneVec {
    int16_t q[kZoneDims];  // value x 10000 (bands ~1, phase diffs within +-pi)
    uint8_t mask;          // bit per link present
    float v(int d) const { return q[d] * 1e-4f; }
    void set(int d, float x) { float s = x * 1e4f; q[d] = (int16_t)(s > 32767 ? 32767 : s < -32768 ? -32768 : s); }
};

struct Zone {
    char name[kZoneNameLen];
    uint16_t x, y;      // position on the room map, 0..1000
    uint8_t n;          // samples stored
    ZoneVec s[kZoneSamples];
};

struct ZoneModel {
    uint8_t count = 0;
    Zone zones[kMaxZones];
    // derived at train time
    float scale[kZoneDims];     // per-dim pooled within-zone std (floored)
    float centroid[kMaxZones][kZoneDims];
    float spread[kMaxZones];    // mean distance of a zone's samples to its centroid
    void retrain();
    int find(const char* name) const;
};

struct ZoneResult {
    int zone = -1;          // -1 = unknown / no model
    float confidence = 0;   // 0..1
    float dist = 0;
};

// kNN (k=5, majority vote weighted 1/d) over stored samples, z-scaled; only dims of
// links present both now and in the sample are compared. Rejects when the nearest
// distance is > rejectFactor x that zone's spread.
ZoneResult classifyZone(const ZoneModel& m, const ZoneVec& now, float rejectFactor = 3.0f);
void makeZoneVec(const LinkTracker* links, ZoneVec& out);

}  // namespace csi
