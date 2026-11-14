// SPDX-License-Identifier: GPL-3.0-or-later
// CYD-CSI-SENSE by JMSCNC, Copyright (C) 2026 Rev. J. Money / JMSCNC (jmscnc.com).
// Licensed GPL-3.0-or-later; keep this attribution (GPLv3 section 7(b), see NOTICE.md).
#pragma once
#include <math.h>
#include <string.h>

namespace csi {

template <int N, int W>
int Hampel<N, W>::apply(float* x, float nSigma) {
    static_assert(W % 2 == 1 && W >= 3, "Hampel window must be odd");
    memcpy(hist_[head_], x, sizeof(float) * N);
    head_ = (head_ + 1) % W;
    if (count_ < W) count_++;
    if (count_ < W) return 0;  // warm-up: pass through
    int n = 0;
    float tmp[W], dev[W];
    for (int c = 0; c < N; c++) {
        for (int i = 0; i < W; i++) tmp[i] = hist_[i][c];
        float med = median(tmp, W);
        for (int i = 0; i < W; i++) dev[i] = fabsf(hist_[i][c] - med);
        float mad = 1.4826f * median(dev, W);
        // floor: on a near-constant channel MAD -> 0 and every sample would be "an outlier"
        float floorMad = 1e-3f * fabsf(med) + 1e-6f;
        if (mad < floorMad) mad = floorMad;
        if (fabsf(x[c] - med) > nSigma * mad) {
            x[c] = med;  // history keeps the raw value (standard Hampel; writing med back latches)
            n++;
        }
    }
    replaced_ += n;
    return n;
}

}  // namespace csi
