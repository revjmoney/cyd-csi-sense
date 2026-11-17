// SPDX-License-Identifier: GPL-3.0-or-later
// CYD-CSI-SENSE by JMSCNC, Copyright (C) 2026 Rev. J. Money / JMSCNC (jmscnc.com).
// Licensed GPL-3.0-or-later; keep this attribution (GPLv3 section 7(b), see NOTICE.md).
#include "runtime.h"
#include "sensing.h"

#include <math.h>
#include <string.h>

namespace csi {

const char* linkName(int id) {
    static const char* n[] = {"rtr>cyd", "rtr>hlp", "hlp>cyd"};
    return (id >= 0 && id < kNumLinks) ? n[id] : "?";
}

const char* presenceName(Presence p) {
    switch (p) {
        case Presence::Calibrating: return "CALIBRATING";
        case Presence::NoSignal: return "NO SIGNAL";
        case Presence::Empty: return "EMPTY";
        case Presence::Still: return "STILL";
        case Presence::Moving: return "MOVING";
    }
    return "?";
}

// ---------------- LinkTracker ----------------

void LinkTracker::reset() {
    // Reconstruct in place: copying a temporary needs 18 KB on the pipeline stack.
    this->~LinkTracker();
    new (this) LinkTracker();
}

void LinkTracker::tick(const Bin* bin, uint32_t nowMs) {
    float row[kLinkDims];
    bool real = bin != nullptr;
    if (real) {
        memcpy(row, bin->band, sizeof(bin->band));
        memcpy(row + kBands, bin->pd, sizeof(bin->pd));
        memcpy(lastAmp_, bin->amp, sizeof(lastAmp_));
        rssi_ = bin->rssi;
        // packets per second, smoothed
        rate_ += 0.1f * (bin->count * kTickHz - rate_);
        lastRealMs_ = nowMs;
    } else {
        rate_ *= 0.9f;
        if (filled_ == 0) { fresh_ = false; return; }
        memcpy(row, at(0), sizeof(row));  // hold the last value
    }
    fresh_ = (uint32_t)(nowMs - lastRealMs_) < 1500;
    if (filled_ == kHist && !real_[head_]) gaps_--;  // slot being overwritten was a gap
    memcpy(amp_[head_], row, sizeof(float) * kBands);
    memcpy(full_[fhead_], row, sizeof(row));
    real_[head_] = real;
    if (!real) gaps_++;
    head_ = (head_ + 1) % kHist;
    fhead_ = (fhead_ + 1) % kFullWin;
    if (filled_ < kHist) filled_++;

    // moving std over 2 s, amplitude bands + half-weighted phase-difference bands
    int n = filled_ < kMotionWin ? filled_ : kMotionWin;
    if (n >= 4) {
        float accA = 0, accP = 0;
        for (int d = 0; d < kLinkDims; d++) {
            float m = 0, m2 = 0;
            for (int i = 0; i < n; i++) { float v = at(i)[d]; m += v; m2 += v * v; }
            m /= n;
            float var = m2 / n - m * m;
            float sd = var > 0 ? sqrtf(var) : 0;
            if (d < kBands) accA += sd; else accP += sd;
        }
        motion_ = accA / kBands + 0.5f * accP / kPdBands;
    }
    // static-profile deviation from the empty-room baseline: RMS of the 6 largest |z|.
    // A body changes a few bands a lot; averaging over all 26 dims would dilute that.
    if (baselined_ && filled_ >= kProfileWin) {
        float mean[kLinkDims], z2[kLinkDims];
        windowMean(kProfileWin, mean);
        for (int d = 0; d < kLinkDims; d++) {
            float z = (mean[d] - bpMean_[d]) / bpStd_[d];
            z2[d] = z * z;
        }
        constexpr int kTop = 6;
        float acc = 0;
        for (int k = 0; k < kTop; k++) {  // partial selection of the largest
            int best = k;
            for (int d = k + 1; d < kLinkDims; d++) if (z2[d] > z2[best]) best = d;
            float t = z2[k]; z2[k] = z2[best]; z2[best] = t;
            acc += z2[k];
        }
        dev_ = sqrtf(acc / kTop);
    }
    if (collecting_ && real) {
        if (filled_ >= kMotionWin) bm_.add(motion_);
        for (int d = 0; d < kLinkDims; d++) bp_[d].add(row[d]);
    }
}

void LinkTracker::baselineStart() {
    collecting_ = true;
    baselined_ = false;
    bm_.reset();
    for (auto& w : bp_) w.reset();
    dev_ = 0;
}

bool LinkTracker::baselineFinish() {
    collecting_ = false;
    if (bm_.n < 20) { baselined_ = false; return false; }
    bmMean_ = (float)bm_.mean;
    bmStd_ = (float)sqrt(bm_.var());
    for (int d = 0; d < kLinkDims; d++) {
        bpMean_[d] = (float)bp_[d].mean;
        float sd = (float)sqrt(bp_[d].var());
        bpStd_[d] = sd < 0.01f ? 0.01f : sd;  // floor: a dead-quiet band must not explode z
    }
    memcpy(calMean_, bpMean_, sizeof(calMean_));
    baselined_ = true;
    return true;
}

void LinkTracker::snapshot(BaselineSnap& o) const {
    o.ok = baselined_;
    o.motionMean = bmMean_;
    o.motionStd = bmStd_;
    memcpy(o.mean, bpMean_, sizeof(o.mean));
    memcpy(o.sd, bpStd_, sizeof(o.sd));
}

float LinkTracker::profileDistance(const BaselineSnap& b) const {
    if (!baselined_ || !b.ok) return 0;
    float acc = 0;
    for (int d = 0; d < kLinkDims; d++) {
        float sd = bpStd_[d] > b.sd[d] ? bpStd_[d] : b.sd[d];
        float z = (bpMean_[d] - b.mean[d]) / sd;
        acc += z * z;
    }
    return sqrtf(acc / kLinkDims);
}

float LinkTracker::drift() const {
    if (!baselined_) return 0;
    float acc = 0;
    for (int d = 0; d < kLinkDims; d++) {
        float z = (bpMean_[d] - calMean_[d]) / bpStd_[d];
        acc += z * z;
    }
    return sqrtf(acc / kLinkDims);
}

void LinkTracker::adapt(float alpha) {
    if (!baselined_ || !fresh_) return;
    // slow EMA so the empty-room reference follows temperature / furniture / router drift
    float d = motion_ - bmMean_;
    bmMean_ += alpha * d;
    float var = bmStd_ * bmStd_;
    var += alpha * (d * d - var);
    bmStd_ = sqrtf(var);
    const float* row = at(0);
    for (int i = 0; i < kLinkDims; i++) bpMean_[i] += alpha * (row[i] - bpMean_[i]);
}

void LinkTracker::series(int dim, int n, float* out) const {
    if (dim < 0 || dim >= kBands) return;
    if (n > kHist) n = kHist;
    for (int i = 0; i < n; i++) out[i] = amp_[(head_ - n + i + 2 * kHist) % kHist][dim];
}

void LinkTracker::windowMean(int n, float* out) const {
    if (n > filled_) n = filled_;
    if (n > kFullWin) n = kFullWin;
    for (int d = 0; d < kLinkDims; d++) out[d] = 0;
    if (n <= 0) return;
    for (int i = 0; i < n; i++) {
        const float* r = at(i);
        for (int d = 0; d < kLinkDims; d++) out[d] += r[d];
    }
    for (int d = 0; d < kLinkDims; d++) out[d] /= n;
}

// ---------------- PresenceEngine ----------------

void PresenceEngine::begin(uint32_t nowMs, uint32_t baselineMs) {
    out_ = PresenceOut();
    start_ = nowMs;
    baselineMs_ = baselineMs;
    lastMoveMs_ = lastPresentMs_ = emptySinceMs_ = nowMs;
    lastBreathMs_ = nowMs;
    moving_ = false;
    ticks_ = 0;
    calibrating_ = true;
    calibStarted_ = false;
}

const PresenceOut& PresenceEngine::update(LinkTracker* links, const Thresholds& th, uint32_t nowMs) {
    ticks_++;
    out_.justCalibrated = false;
    bool anyFresh=false;
    for(int l=0;l<kNumLinks;l++) anyFresh|=links[l].fresh();
    if(!anyFresh) {
        out_=PresenceOut();
        out_.state=Presence::NoSignal;
        if(calibrating_ && !calibStarted_) start_=nowMs;
        return out_;
    }
    if (calibrating_) {
        if (!calibStarted_) {
            for (int l = 0; l < kNumLinks; l++) links[l].baselineStart();
            calibStarted_ = true;
            start_=nowMs;
        }
        uint32_t el = nowMs - start_;
        out_.state = Presence::Calibrating;
        out_.calibPercent = (int)(100.0f * el / baselineMs_);
        if (el < baselineMs_) return out_;
        int ok = 0;
        for (int l = 0; l < kNumLinks; l++) ok += links[l].baselineFinish() ? 1 : 0;
        if (ok == 0) {  // Not enough samples: report the missing data explicitly.
            out_.state=Presence::NoSignal;
            out_.calibPercent=0;
            start_ = nowMs;
            calibStarted_ = false;
            return out_;
        }
        calibrating_ = false;
        out_.justCalibrated = true;
        out_.calibPercent = 100;
        out_.state = Presence::Empty;
        emptySinceMs_ = nowMs;
    }

    float maxRatio = 0, maxDev = 0;
    out_.drift = 0;
    for (int l = 0; l < kNumLinks; l++)
        if (links[l].fresh() && links[l].drift() > out_.drift) out_.drift = links[l].drift();
    for (int l = 0; l < kNumLinks; l++) {
        LinkTracker& k = links[l];
        out_.ratio[l] = out_.devRatio[l] = 0;
        if (!k.fresh() || !k.baselined()) continue;
        float sd = k.baseMotionStd();
        float floorSd = 0.15f * k.baseMotionMean();  // never trust a suspiciously calm baseline
        if (sd < floorSd) sd = floorSd;
        if (sd < 1e-4f) sd = 1e-4f;
        float thr = k.baseMotionMean() + th.kMove * sd;
        out_.ratio[l] = k.motion() / thr;
        out_.devRatio[l] = k.deviation() / th.kStill;
        if (out_.ratio[l] > maxRatio) maxRatio = out_.ratio[l];
        if (out_.devRatio[l] > maxDev) maxDev = out_.devRatio[l];
    }
    // strongest disturbance and the link carrying it (for CONTACT)
    out_.strength = 0;
    out_.contactLink = -1;
    for (int l = 0; l < kNumLinks; l++) {
        float v = out_.ratio[l] > out_.devRatio[l] ? out_.ratio[l] : out_.devRatio[l];
        if (v > out_.strength) { out_.strength = v; out_.contactLink = l; }
    }
    updateContact(nowMs);

    int lvl = (int)(maxRatio * 50.0f);
    out_.motionLevel = lvl > 100 ? 100 : lvl;

    // hysteresis: enter above the threshold, leave after 2 s without crossing it again
    if (maxRatio > 1.0f) { moving_ = true; lastMoveMs_ = nowMs; }
    else if (moving_ && nowMs - lastMoveMs_ > 2000) moving_ = false;

    // breathing keeps a STILL person "present", but never wakes an EMPTY room by itself
    bool breathing = out_.breath.valid && out_.state == Presence::Still;
    bool present = moving_ || maxDev > 1.0f || breathing || (nowMs - lastMoveMs_ < 5000);
    if (present) lastPresentMs_ = nowMs;

    Presence prev = out_.state;
    if (moving_) out_.state = Presence::Moving;
    else if (nowMs - lastPresentMs_ < 5000) out_.state = Presence::Still;
    else out_.state = Presence::Empty;
    if (out_.state == Presence::Empty && prev != Presence::Empty) emptySinceMs_ = nowMs;

    // adaptive baseline: only after 10 s of a confidently empty room
    if (out_.state == Presence::Empty && nowMs - emptySinceMs_ > 10000) {
        for (int l = 0; l < kNumLinks; l++) links[l].adapt(0.002f);  // ~50 s time constant at 10 Hz
    }

    // breathing once a second, on the best link, only when the whole 25.6 s FFT window is
    // free of movement (a window that still holds the walk-in gives a bogus low rate)
    if (nowMs - lastBreathMs_ >= 1000) {
        lastBreathMs_ = nowMs;
        out_.breath = BreathResult();
        out_.breathLink = -1;
        const uint32_t kCleanMs = (uint32_t)(kHist * 1000 / kTickHz) + 500;
        if (!moving_ && nowMs - lastMoveMs_ > kCleanMs) {
            int best = -1;
            float bestRate = 15.0f;  // need a real packet stream, beacons alone (~10/s) are too thin
            for (int l = 0; l < kNumLinks; l++) {
                const LinkTracker& k = links[l];
                if (!k.fresh() || k.filled() < kHist || k.gapsInHistory() > kHist / 10) continue;
                if (k.rate() > bestRate) { bestRate = k.rate(); best = l; }
            }
            if (best >= 0) {
                static float* s = nullptr;
                if(!s)s=runtime::makeArray<float>(runtime::Memory::Breathing,kBands*kHist);
                if(!s){out_.breath.valid=false;out_.bpmSmooth=0;return out_;}
                for (int b = 0; b < kBands; b++) links[best].series(b, kHist, s + b * kHist);
                BreathResult r = estimateBreathing(s, kBands, kHist, kTickHz);
                out_.breathLink = best;
                if (r.valid) {
                    out_.breath = r;
                    out_.bpmSmooth = out_.bpmSmooth <= 0 ? r.bpm : out_.bpmSmooth + 0.3f * (r.bpm - out_.bpmSmooth);
                }
            }
        }
        if (!out_.breath.valid) out_.bpmSmooth = 0;
    }
    return out_;
}

void PresenceEngine::updateContact(uint32_t nowMs) {
    strHist_[strHead_] = out_.strength;
    strHead_ = (strHead_ + 1) % kTrendN;
    if (strN_ < kTrendN) strN_++;
    // least-squares slope of strength over the last 4 s (x in seconds)
    if (strN_ >= 20) {
        int n = strN_;
        float xm = (n - 1) * 0.5f, sxx = 0, sxy = 0, ym = 0;
        for (int i = 0; i < n; i++) ym += strHist_[(strHead_ - n + i + kTrendN) % kTrendN];
        ym /= n;
        for (int i = 0; i < n; i++) {
            float y = strHist_[(strHead_ - n + i + kTrendN) % kTrendN];
            sxx += (i - xm) * (i - xm);
            sxy += (i - xm) * (y - ym);
        }
        float slopePerS = (sxy / sxx) * kTickHz;
        out_.strengthSlope = slopePerS / (ym + 0.25f);  // relative change per second
    } else {
        out_.strengthSlope = 0;
    }
    // trend with a little hysteresis
    float sl = out_.strengthSlope;
    if (sl > 0.12f) out_.trend = 1;
    else if (sl < -0.12f) out_.trend = -1;
    else if (fabsf(sl) < 0.06f) out_.trend = 0;

    // contact: disturbance above threshold on any link; held 5 s after it drops
    if (out_.strength > 1.0f) {
        if (!out_.contact) out_.contactSinceMs = nowMs;
        out_.contact = true;
        lastContactMs_ = nowMs;
    } else if (out_.contact && nowMs - lastContactMs_ > 5000) {
        out_.contact = false;
    }
    if (!out_.contact) out_.trend = 0;
}

// ---------------- Zones ----------------

void makeZoneVec(const LinkTracker* links, ZoneVec& out) {
    out.mask = 0;
    for (int l = 0; l < kNumLinks; l++) {
        float v[kLinkDims] = {};
        if (links[l].fresh() && links[l].filled() >= kZoneWin) {
            links[l].windowMean(kZoneWin, v);
            out.mask |= 1 << l;
        }
        for (int d = 0; d < kLinkDims; d++) out.set(l * kLinkDims + d, v[d]);
    }
}

int ZoneModel::find(const char* name) const {
    for (int z = 0; z < count; z++)
        if (strncmp(zones[z].name, name, kZoneNameLen) == 0) return z;
    return -1;
}

template <typename B>
static float zdist(const ZoneModel& m, const ZoneVec& a, const B& bval, uint8_t bmask, int* usedDims) {
    uint8_t mask = a.mask & bmask;
    float acc = 0;
    int n = 0;
    for (int l = 0; l < kNumLinks; l++) {
        if (!(mask & (1 << l))) continue;
        for (int d = l * kLinkDims; d < (l + 1) * kLinkDims; d++) {
            float z = (a.v(d) - bval(d)) / m.scale[d];
            acc += z * z;
            n++;
        }
    }
    if (usedDims) *usedDims = n;
    return n ? sqrtf(acc / n) : 1e9f;
}

void ZoneModel::retrain() {
    // pooled within-zone std per dim
    for (int d = 0; d < kZoneDims; d++) {
        double ss = 0;
        int n = 0;
        for (int z = 0; z < count; z++) {
            const Zone& Z = zones[z];
            double m = 0;
            int k = 0;
            for (int i = 0; i < Z.n; i++)
                if (Z.s[i].mask & (1 << (d / kLinkDims))) { m += Z.s[i].v(d); k++; }
            if (k < 2) continue;
            m /= k;
            for (int i = 0; i < Z.n; i++)
                if (Z.s[i].mask & (1 << (d / kLinkDims))) { double e = Z.s[i].v(d) - m; ss += e * e; }
            n += k - 1;
        }
        float sd = n > 0 ? (float)sqrt(ss / n) : 0.05f;
        scale[d] = sd < 0.005f ? 0.005f : sd;
    }
    for (int z = 0; z < count; z++) {
        const Zone& Z = zones[z];
        uint8_t all = 0;
        for (int d = 0; d < kZoneDims; d++) {
            double m = 0;
            int k = 0;
            for (int i = 0; i < Z.n; i++)
                if (Z.s[i].mask & (1 << (d / kLinkDims))) { m += Z.s[i].v(d); k++; }
            centroid[z][d] = k ? (float)(m / k) : 0;
        }
        for (int i = 0; i < Z.n; i++) all |= Z.s[i].mask;
        float acc = 0;
        int k = 0;
        for (int i = 0; i < Z.n; i++) {
            const float* c = centroid[z];
            float dd = zdist(*this, Z.s[i], [c](int d) { return c[d]; }, all, nullptr);
            if (dd < 1e8f) { acc += dd; k++; }
        }
        spread[z] = k ? acc / k : 1.0f;
        if (spread[z] < 0.5f) spread[z] = 0.5f;
    }
}

ZoneResult classifyZone(const ZoneModel& m, const ZoneVec& now, float rejectFactor) {
    ZoneResult r;
    if (m.count == 0 || now.mask == 0) return r;
    constexpr int K = 5;
    float bd[K];
    int bz[K];
    for (int i = 0; i < K; i++) { bd[i] = 1e9f; bz[i] = -1; }
    for (int z = 0; z < m.count; z++) {
        const Zone& Z = m.zones[z];
        for (int i = 0; i < Z.n; i++) {
            int used = 0;
            const ZoneVec& sv = Z.s[i];
            float d = zdist(m, now, [&sv](int dd) { return sv.v(dd); }, sv.mask, &used);
            if (used == 0) continue;
            for (int j = 0; j < K; j++) {
                if (d < bd[j]) {
                    for (int q = K - 1; q > j; q--) { bd[q] = bd[q - 1]; bz[q] = bz[q - 1]; }
                    bd[j] = d;
                    bz[j] = z;
                    break;
                }
            }
        }
    }
    if (bz[0] < 0) return r;
    float votes[kMaxZones] = {};
    float total = 0;
    for (int j = 0; j < K; j++) {
        if (bz[j] < 0) continue;
        float w = 1.0f / (bd[j] + 1e-3f);
        votes[bz[j]] += w;
        total += w;
    }
    int best = 0;
    for (int z = 1; z < m.count; z++)
        if (votes[z] > votes[best]) best = z;
    r.dist = bd[0];
    if (bd[0] > rejectFactor * m.spread[best]) return r;  // far from everything trained
    r.zone = best;
    r.confidence = total > 0 ? votes[best] / total : 0;
    return r;
}

}  // namespace csi
