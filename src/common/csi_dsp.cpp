// SPDX-License-Identifier: GPL-3.0-or-later
// CYD-CSI-SENSE by JMSCNC, Copyright (C) 2026 Rev. J. Money / JMSCNC (jmscnc.com).
// Licensed GPL-3.0-or-later; keep this attribution (GPLv3 section 7(b), see NOTICE.md).
#include "csi_dsp.h"

#include <math.h>
#include <string.h>

namespace csi {

static inline int lltfIndex(int s) { return s >= 0 ? s : s + 64; }  // subcarrier -> buffer pair

bool extractLltf(const int8_t* buf, int len, bool firstWordInvalid, PacketFeatures& out) {
    if (!buf || len < kLltfBytes) return false;
    float re[kSubcarriers], im[kSubcarriers];
    int k = 0;
    for (int s = -26; s <= 26; s++) {
        if (s == 0) continue;
        int i = lltfIndex(s);
        im[k] = buf[2 * i];
        re[k] = buf[2 * i + 1];
        k++;
    }
    if (firstWordInvalid) {  // pairs 0 and 1 (subcarriers 0, +1) invalid -> copy +2 into +1
        re[26] = re[27];
        im[26] = im[27];
    }
    float sum = 0;
    for (int i = 0; i < kSubcarriers; i++) {
        out.amp[i] = sqrtf(re[i] * re[i] + im[i] * im[i]);
        sum += out.amp[i];
    }
    float mean = sum / kSubcarriers;
    if (mean < 0.5f) return false;
    out.meanAmp = mean;
    float inv = 1.0f / mean;
    for (int i = 0; i < kSubcarriers; i++) out.amp[i] *= inv;
    for (int b = 0; b < kBands; b++) {
        out.band[b] = 0.25f * (out.amp[4 * b] + out.amp[4 * b + 1] + out.amp[4 * b + 2] + out.amp[4 * b + 3]);
    }

    // adjacent conjugate products: z = H[k+1] * conj(H[k])
    // Index 25 is the jump from -1 to +1 across the dropped DC subcarrier: two steps, so it
    // carries twice the timing-offset slope. It is left out of the slope estimate and
    // de-rotated by the slope squared (found in the simulated phase plot: a spike at DC).
    constexpr int kDiffs = kSubcarriers - 1;
    constexpr int kDcGap = 25;
    float zr[kDiffs], zi[kDiffs];
    float mr = 0, mi = 0;
    for (int i = 0; i < kDiffs; i++) {
        float ar = re[i + 1], ai = im[i + 1], br = re[i], bi = -im[i];
        zr[i] = ar * br - ai * bi;
        zi[i] = ar * bi + ai * br;
        if (i == kDcGap) continue;
        float mag = sqrtf(zr[i] * zr[i] + zi[i] * zi[i]);
        if (mag > 1e-6f) { mr += zr[i] / mag; mi += zi[i] / mag; }  // unit-weighted circular mean
    }
    float mm = sqrtf(mr * mr + mi * mi);
    float cr = mm > 1e-6f ? mr / mm : 1.0f, ci = mm > 1e-6f ? -mi / mm : 0.0f;  // conj(mean dir)
    float cr2 = cr * cr - ci * ci, ci2 = 2 * cr * ci;                           // its square
    int idx = 0;
    for (int b = 0; b < kPdBands; b++) {
        int n = (b < kPdBands - 1) ? 4 : kDiffs - 4 * (kPdBands - 1);  // 4,4,...,3
        float acc = 0;
        for (int j = 0; j < n; j++, idx++) {
            float rr = idx == kDcGap ? cr2 : cr, ii = idx == kDcGap ? ci2 : ci;
            float r = zr[idx] * rr - zi[idx] * ii;
            float q = zr[idx] * ii + zi[idx] * rr;
            acc += atan2f(q, r);
        }
        out.pd[b] = acc / n;
    }
    return true;
}

float median(float* v, int n) {
    // insertion sort, n is tiny (Hampel window)
    for (int i = 1; i < n; i++) {
        float x = v[i];
        int j = i - 1;
        while (j >= 0 && v[j] > x) { v[j + 1] = v[j]; j--; }
        v[j + 1] = x;
    }
    return (n & 1) ? v[n / 2] : 0.5f * (v[n / 2 - 1] + v[n / 2]);
}

void Binner::add(const PacketFeatures& f, float rssi, uint32_t nowMs) {
    if (!started_) { started_ = true; start_ = nowMs; }
    for (int b = 0; b < kBands; b++) acc_.band[b] += f.band[b];
    for (int b = 0; b < kPdBands; b++) acc_.pd[b] += f.pd[b];
    memcpy(acc_.amp, f.amp, sizeof(acc_.amp));
    rssiSum_ += rssi;
    acc_.count++;
}

bool Binner::poll(uint32_t nowMs, Bin& out) {
    if (!started_ || (uint32_t)(nowMs - start_) < period_) return false;
    // advance by whole periods so the bin grid doesn't drift
    uint32_t periods = (nowMs - start_) / period_;
    start_ += periods * period_;
    if (acc_.count == 0) return false;
    float inv = 1.0f / acc_.count;
    out = acc_;
    for (int b = 0; b < kBands; b++) out.band[b] *= inv;
    for (int b = 0; b < kPdBands; b++) out.pd[b] *= inv;
    out.rssi = (float)(rssiSum_ * inv);
    out.tMs = nowMs;
    acc_ = Bin();
    rssiSum_ = 0;
    return true;
}

bool LinkFrontEnd::push(const int8_t* buf, int len, bool fwi, float rssi, uint32_t nowMs) {
    PacketFeatures f;
    if (!extractLltf(buf, len, fwi, f)) return false;
    float v[kLinkDims];
    memcpy(v, f.band, sizeof(f.band));
    memcpy(v + kBands, f.pd, sizeof(f.pd));
    hampel_.apply(v);
    memcpy(f.band, v, sizeof(f.band));
    memcpy(f.pd, v + kBands, sizeof(f.pd));
    binner_.add(f, rssi, nowMs);
    last_ = f;
    packets_++;
    return true;
}

void fft(float* re, float* im, int n) {
    for (int i = 1, j = 0; i < n; i++) {
        int bit = n >> 1;
        for (; j & bit; bit >>= 1) j ^= bit;
        j ^= bit;
        if (i < j) {
            float t = re[i]; re[i] = re[j]; re[j] = t;
            t = im[i]; im[i] = im[j]; im[j] = t;
        }
    }
    for (int len = 2; len <= n; len <<= 1) {
        float ang = -2.0f * (float)M_PI / len;
        float wr = cosf(ang), wi = sinf(ang);
        for (int i = 0; i < n; i += len) {
            float cr = 1, ci = 0;
            for (int j = 0; j < len / 2; j++) {
                int a = i + j, b = i + j + len / 2;
                float tr = re[b] * cr - im[b] * ci, ti = re[b] * ci + im[b] * cr;
                re[b] = re[a] - tr; im[b] = im[a] - ti;
                re[a] += tr; im[a] += ti;
                float ncr = cr * wr - ci * wi;
                ci = cr * wi + ci * wr;
                cr = ncr;
            }
        }
    }
}

BreathResult estimateBreathing(const float* series, int nSeries, int n, float fs,
                               float fLo, float fHi, float minSnr) {
    BreathResult r;
    if (n < 64 || (n & (n - 1)) != 0 || nSeries <= 0 || n > 256) return r;
    static float re[256], im[256], pw[129];
    memset(pw, 0, sizeof(float) * (n / 2 + 1));
    // linear detrend helpers (x = 0..n-1)
    float xm = (n - 1) * 0.5f, sxx = 0;
    for (int i = 0; i < n; i++) sxx += (i - xm) * (i - xm);
    for (int s = 0; s < nSeries; s++) {
        const float* x = series + (size_t)s * n;
        float ym = 0, sxy = 0;
        for (int i = 0; i < n; i++) ym += x[i];
        ym /= n;
        for (int i = 0; i < n; i++) sxy += (i - xm) * (x[i] - ym);
        float slope = sxy / sxx;
        float energy = 0;
        for (int i = 0; i < n; i++) {
            float w = 0.5f - 0.5f * cosf(2.0f * (float)M_PI * i / (n - 1));
            re[i] = (x[i] - ym - slope * (i - xm)) * w;
            im[i] = 0;
            energy += re[i] * re[i];
        }
        if (energy < 1e-12f) continue;
        fft(re, im, n);
        // normalise each series so one loud band doesn't own the sum
        float inv = 1.0f / energy;
        for (int k = 0; k <= n / 2; k++) pw[k] += (re[k] * re[k] + im[k] * im[k]) * inv;
    }
    float df = fs / n;
    int kLo = (int)ceilf(fLo / df), kHi = (int)floorf(fHi / df);
    int kRefLo = (int)ceilf(0.05f / df), kRefHi = (int)floorf(fminf(1.5f, fs * 0.5f) / df);
    if (kLo < 1) kLo = 1;
    if (kRefLo < 1) kRefLo = 1;
    if (kHi > n / 2 - 1) kHi = n / 2 - 1;
    if (kRefHi > n / 2) kRefHi = n / 2;
    int kp = -1;
    float pmax = 0;
    for (int k = kLo; k <= kHi; k++)
        if (pw[k] > pmax) { pmax = pw[k]; kp = k; }
    if (kp < 0) return r;
    double rest = 0;
    int nr = 0;
    for (int k = kRefLo; k <= kRefHi; k++) {
        if (k >= kp - 1 && k <= kp + 1) continue;
        rest += pw[k];
        nr++;
    }
    float restMean = nr ? (float)(rest / nr) : 1e-9f;
    // parabolic interpolation on the peak
    float delta = 0;
    if (kp > 0 && kp < n / 2) {
        float a = pw[kp - 1], b = pw[kp], c = pw[kp + 1];
        float den = a - 2 * b + c;
        if (fabsf(den) > 1e-12f) delta = 0.5f * (a - c) / den;
        if (delta > 0.5f) delta = 0.5f;
        if (delta < -0.5f) delta = -0.5f;
    }
    r.hz = (kp + delta) * df;
    r.bpm = r.hz * 60.0f;
    r.snr = restMean > 0 ? pmax / restMean : 0;
    r.valid = r.snr >= minSnr && r.hz >= fLo && r.hz <= fHi;
    return r;
}

}  // namespace csi
