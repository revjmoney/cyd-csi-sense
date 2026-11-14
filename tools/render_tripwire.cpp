// SPDX-License-Identifier: GPL-3.0-or-later
// CYD-CSI-SENSE by JMSCNC, Copyright (C) 2026 Rev. J. Money / JMSCNC (jmscnc.com).
// Licensed GPL-3.0-or-later; keep this attribution (GPLv3 section 7(b), see NOTICE.md).
//
// Host renderer: dumps 160x120 1-bit PBM frames of the tripwire sequence (the same
// code the firmware draws). Usage: render_tripwire <outdir>
#include <stdint.h>
#include <stdio.h>
#include <string.h>
#include <sys/stat.h>
#include <errno.h>

#include "bitbit.h"
#include "tripwire_anim.h"

using namespace csi::bitbit;
using namespace csi::trip;

static void writePbm(const char* path, const BitFb& f) {
    FILE* fp = fopen(path, "wb");
    if (!fp) {
        perror(path);
        return;
    }
    fprintf(fp, "P4\n%d %d\n", f.w, f.h);
    // PBM packed MSB first, row-aligned to a byte — same as our BitFb.
    fwrite(f.p, 1, fbBytes(f.w, f.h), fp);
    fclose(fp);
}

int main(int argc, char** argv) {
    const char* dir = argc > 1 ? argv[1] : "tools/out/tripwire-frames";
    if (mkdir(dir, 0755) != 0 && errno != EEXIST) {
        perror(dir);
        return 1;
    }

    const int kW = 160, kH = 120, kFps = 15;
    uint8_t mem[fbBytes(kW, kH)], a[fbBytes(kW, kH)], b[fbBytes(kW, kH)];
    BitFb f, A, B;
    fbInit(f, mem, kW, kH);
    fbInit(A, a, kW, kH);
    fbInit(B, b, kW, kH);

    uint32_t period = seqPeriodMs();
    int n = (int)((period * (uint32_t)kFps + 999) / 1000);
    for (int i = 0; i < n; i++) {
        uint32_t t = (uint32_t)i * 1000u / (uint32_t)kFps;
        if (t >= period) t = period - 1;
        seqFrame(f, A, B, t);
        chrome(f, 3);
        char path[512];
        snprintf(path, sizeof(path), "%s/frame_%04d.pbm", dir, i);
        writePbm(path, f);
    }
    printf("frames %d fps %d period_ms %u dir %s\n", n, kFps, period, dir);
    return 0;
}
