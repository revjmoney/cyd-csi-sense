// SPDX-License-Identifier: GPL-3.0-or-later
// CYD-CSI-SENSE by JMSCNC, Copyright (C) 2026 Rev. J. Money / JMSCNC (jmscnc.com).
// Licensed GPL-3.0-or-later; keep this attribution (GPLv3 section 7(b), see NOTICE.md).
//
// Host renderer for the field-test 1-bit scenes, using the same firmware code:
//   render_critters <outdir> stick|cat|raccoon|ninja|mix|calm|splash
// Writes frame_NNNN.pbm (160x120) and prints "frames N fps F".
#include <errno.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>
#include <sys/stat.h>

#include "bitbit.h"
#include "tripwire_anim.h"

using namespace csi::bitbit;
using namespace csi::trip;

static void writePbm(const char* path, const BitFb& f) {
    FILE* fp = fopen(path, "wb");
    if (!fp) { perror(path); return; }
    fprintf(fp, "P4\n%d %d\n", f.w, f.h);
    fwrite(f.p, 1, fbBytes(f.w, f.h), fp);
    fclose(fp);
}

int main(int argc, char** argv) {
    if (argc < 3) { fprintf(stderr, "usage: render_critters <outdir> <scene>\n"); return 1; }
    const char* dir = argv[1];
    const char* what = argv[2];
    if (mkdir(dir, 0755) != 0 && errno != EEXIST) { perror(dir); return 1; }
    const int kW = 160, kH = 120;
    static uint8_t mem[fbBytes(kW, kH)], a[fbBytes(kW, kH)], b[fbBytes(kW, kH)];
    BitFb f, A, B;
    fbInit(f, mem, kW, kH);
    fbInit(A, a, kW, kH);
    fbInit(B, b, kW, kH);
    int fps = 15;
    uint32_t dur;
    int crit = -1;
    if (!strcmp(what, "stick")) crit = CR_STICK;
    if (!strcmp(what, "cat")) crit = CR_CAT;
    if (!strcmp(what, "raccoon")) crit = CR_RACCOON;
    if (!strcmp(what, "ninja")) crit = CR_NINJA;
    if (crit >= 0) dur = 3600;
    else if (!strcmp(what, "mix")) { dur = seqMixPeriodMs(); fps = 12; }
    else if (!strcmp(what, "calm")) dur = 8000;
    else if (!strcmp(what, "splash")) dur = kBootSplashMs + 800;
    else { fprintf(stderr, "unknown scene %s\n", what); return 1; }
    int n = (int)(dur * fps / 1000);
    char path[512];
    for (int i = 0; i < n; i++) {
        uint32_t t = (uint32_t)(i * 1000 / fps);
        fbClear(f, false);
        if (crit >= 0) {
            critterScene(f, (Critter)crit, t);
            chrome(f, 3);
        } else if (!strcmp(what, "mix")) {
            seqFrameMix(f, A, B, t, 0x5eed);
            chrome(f, 3);
        } else if (!strcmp(what, "calm")) {
            fbText(f, 2, 2, "JMSCNC", 1, true);
            fbText(f, kW - 2 - textW("NODE 3", 1), 2, "NODE 3", 1, true);
            fbHLine(f, 0, kW, 11);
            calmScene(f, t, 3);
            fbTextC(f, 16, "DISARMED", 2);
        } else {
            bootSplash(f, t, "v0.4.0");
        }
        snprintf(path, sizeof(path), "%s/frame_%04d.pbm", dir, i);
        writePbm(path, f);
    }
    printf("frames %d fps %d\n", n, fps);
    return 0;
}
