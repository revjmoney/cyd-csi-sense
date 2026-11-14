// SPDX-License-Identifier: GPL-3.0-or-later
// CYD-CSI-SENSE by JMSCNC, Copyright (C) 2026 Rev. J. Money / JMSCNC (jmscnc.com).
// Licensed GPL-3.0-or-later; keep this attribution (GPLv3 section 7(b), see NOTICE.md).
// Portable CSI signal processing (no Arduino / IDF dependencies, unit-tested on the PC).
//
// Why these features survive two unsynchronised ESP32s:
//   Each packet's CSI H_k carries a random common phase (PLL start phase, CFO
//   residue) plus a linear-in-k phase slope (sampling-time offset, STO). We never
//   use raw phase:
//     * amplitude |H_k| has no phase at all; dividing by the packet's mean
//       amplitude also cancels AGC gain jumps;
//     * z_k = H_{k+1} * conj(H_k) cancels the common phase; rotating every z_k by
//       the conjugate of their circular mean removes the STO slope.
//   What is left is the multipath structure, which a body in the room perturbs.
#pragma once
#include <stdint.h>
#include <stddef.h>

namespace csi {

constexpr int kSubcarriers = 52;  // LLTF -26..-1, +1..+26 (DC and guards dropped)
constexpr int kBands = 13;        // 4 subcarriers per amplitude band
constexpr int kPdBands = 13;      // 51 adjacent phase differences -> 13 bands
constexpr int kLinkDims = kBands + kPdBands;
constexpr int kLltfBytes = 128;   // 64 subcarriers x (imag, real) int8

struct PacketFeatures {
    float amp[kSubcarriers];  // amplitude / packet mean amplitude (mean == 1)
    float band[kBands];       // band means of amp[]
    float pd[kPdBands];       // band means of de-sloped adjacent phase difference (rad)
    float meanAmp;            // raw mean amplitude (gain indicator, not a feature)
};

// buf: ESP32 CSI buffer, int8 pairs [imag, real]; the first 64 pairs are the LLTF in
// index order 0..31, -32..-1. firstWordInvalid: the first 4 bytes (subcarriers 0, 1)
// are garbage on some packets, we then copy subcarrier 2 into subcarrier 1.
// Returns false for short buffers or an all-zero (dead) packet.
bool extractLltf(const int8_t* buf, int len, bool firstWordInvalid, PacketFeatures& out);

// ---- Hampel outlier filter (causal), N parallel channels --------------------
// A sample is replaced by the window median when |x - med| > nSigma * 1.4826 * MAD.
template <int N, int W = 7>
class Hampel {
public:
    void reset() { count_ = 0; head_ = 0; replaced_ = 0; }
    // filters x in place, returns how many channels were replaced
    int apply(float* x, float nSigma = 3.0f);
    uint32_t replacedTotal() const { return replaced_; }
private:
    float hist_[W][N];
    int count_ = 0, head_ = 0;
    uint32_t replaced_ = 0;
};

float median(float* v, int n);  // partially sorts v

// ---- Fixed-interval binner: per-packet features -> 10 Hz samples -------------
struct Bin {
    uint32_t tMs = 0;
    uint16_t count = 0;        // packets averaged
    float rssi = 0;
    float band[kBands] = {};
    float pd[kPdBands] = {};
    float amp[kSubcarriers] = {};  // latest packet's amplitudes (waterfall only)
};

class Binner {
public:
    explicit Binner(uint32_t periodMs = 100) : period_(periodMs) {}
    void add(const PacketFeatures& f, float rssi, uint32_t nowMs);
    // emits a bin when its period ended; false if nothing to emit (or empty period)
    bool poll(uint32_t nowMs, Bin& out);
private:
    uint32_t period_, start_ = 0;
    bool started_ = false;
    Bin acc_;
    double rssiSum_ = 0;
};

// ---- One link's front end: raw CSI packet -> features -> Hampel -> 10 Hz bins -----
class LinkFrontEnd {
public:
    // returns false if the packet was unusable
    bool push(const int8_t* buf, int len, bool firstWordInvalid, float rssi, uint32_t nowMs);
    bool poll(uint32_t nowMs, Bin& out) { return binner_.poll(nowMs, out); }
    const PacketFeatures& last() const { return last_; }
    uint32_t packets() const { return packets_; }
    uint32_t outliers() const { return hampel_.replacedTotal(); }
private:
    Hampel<kLinkDims, 7> hampel_;
    Binner binner_{100};
    PacketFeatures last_{};
    uint32_t packets_ = 0;
};

// ---- Running stats helpers ----------------------------------------------------
struct Welford {
    double n = 0, mean = 0, m2 = 0;
    void add(double x) { n += 1; double d = x - mean; mean += d / n; m2 += d * (x - mean); }
    double var() const { return n > 1 ? m2 / (n - 1) : 0; }
    void reset() { n = mean = m2 = 0; }
};

// ---- FFT / breathing ------------------------------------------------------------
// in-place radix-2 complex FFT, n power of two
void fft(float* re, float* im, int n);

struct BreathResult {
    bool valid = false;
    float hz = 0, bpm = 0;
    float snr = 0;  // peak power / mean power of the rest of 0.05..1.5 Hz
};

// series: nSeries series of n samples (n power of two, 64..256) (row-major [series][n]) at fs Hz.
// Detrends, Hann-windows, sums the power spectra and finds the strongest peak
// in [fLo, fHi] (breathing 0.1..0.5 Hz = 6..30 breaths/min).
BreathResult estimateBreathing(const float* series, int nSeries, int n, float fs,
                               float fLo = 0.1f, float fHi = 0.5f, float minSnr = 4.0f);

}  // namespace csi

#include "csi_dsp_impl.h"
