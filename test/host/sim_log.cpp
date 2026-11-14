// SPDX-License-Identifier: GPL-3.0-or-later
// CYD-CSI-SENSE by JMSCNC, Copyright (C) 2026 Rev. J. Money / JMSCNC (jmscnc.com).
// Licensed GPL-3.0-or-later; keep this attribution (GPLv3 section 7(b), see NOTICE.md).
//
// SYNTHETIC log generator: runs the real src/common pipeline on simulated CSI packets and
// prints the same F / S / CSI_DATA lines the CYD prints. For exercising tools/csi_tool.py
// and for clearly-labelled "simulated" plots. It is not a room and proves nothing about one.
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "csi_dsp.h"
#include "sensing.h"

using namespace csi;
static float frand() { return rand() / (float)RAND_MAX; }
static float gauss() { float u = frand() + 1e-6f, v = frand(); return sqrtf(-2 * logf(u)) * cosf(6.2831853f * v); }

// a static multipath channel per link plus a "person" term whose position shapes it
static void packet(int link, float personX, float present, float moving, float breath, int8_t* buf) {
    memset(buf, 0, 128);
    float phase0 = frand() * 6.283f, slope = (frand() - 0.5f) * 0.3f;  // random PLL phase + STO every packet
    for (int i = 0; i < 64; i++) {
        int s = i < 32 ? i : i - 64;
        if (s == 0 || s < -26 || s > 26) continue;
        float base = 18 + 5 * sinf(s * (0.21f + 0.07f * link) + link);
        float body = present * (3 + 2 * sinf(s * 0.35f + personX * 4 + link * 1.7f)) * (1 + breath) +
                     moving * 4 * gauss();
        float mag = base + body + 0.35f * gauss();
        float ph = 0.3f * sinf(s * 0.15f + link) + phase0 + slope * s + present * 0.08f * sinf(s * 0.5f + personX * 3);
        buf[2 * i] = (int8_t)lrintf(mag * sinf(ph));
        buf[2 * i + 1] = (int8_t)lrintf(mag * cosf(ph));
    }
}

int main(int argc, char** argv) {
    bool raw = argc > 1 && !strcmp(argv[1], "raw");
    srand(7);
    static LinkTracker links[kNumLinks];
    static LinkFrontEnd fe[kNumLinks];
    PresenceEngine pe;
    Thresholds th;
    pe.begin(0, 30000);
    // script: 0-40 s empty, 40-55 walk, 55-95 sit on "couch" (x=.2), 95-105 walk, 105-145 "desk" (x=.8), 145-170 empty
    struct Seg { float t0, t1, x, present, moving; const char* label; };
    Seg segs[] = {{0, 40, 0, 0, 0, ""}, {40, 55, .5f, 1, 1, ""}, {55, 95, .2f, 1, 0, "couch"},
                  {95, 105, .5f, 1, 1, ""}, {105, 145, .8f, 1, 0, "desk"}, {145, 170, 0, 0, 0, ""}};
    uint32_t seq = 0;
    for (uint32_t ms = 0; ms < 170000; ms += 10) {  // 100 Hz packets per link
        float t = ms / 1000.0f;
        Seg sg = segs[0];
        for (auto& s : segs) if (t >= s.t0 && t < s.t1) sg = s;
        float breath = sg.present && !sg.moving ? 0.04f * sinf(6.2831853f * 0.27f * t) : 0;  // 16.2 /min
        for (int l = 0; l < kNumLinks; l++) {
            int8_t buf[128];
            packet(l, sg.x, sg.present, sg.moving, breath, buf);
            fe[l].push(buf, 128, false, -50 - 5 * l, ms);
            if (raw && l == 0 && ms % 20 == 0) {
                printf("CSI_DATA,%u,00:00:00:00:00:0%d,%d,0,0,0,0,0,0,0,0,0,0,-90,0,6,0,0,0,0,0,%u,128,0,\"[", (unsigned)seq++, l, -50,
                       (unsigned)ms);
                for (int i = 0; i < 128; i++) printf(i ? ",%d" : "%d", buf[i]);
                printf("]\"\n");
            }
        }
        if (ms % 100 == 0 && ms) {
            for (int l = 0; l < kNumLinks; l++) {
                Bin b;
                bool have = fe[l].poll(ms, b);
                links[l].tick(have ? &b : nullptr, ms);
                if (have && !raw) {
                    printf("F,%u,%d,%.0f,%.0f,%.5f,%.3f", (unsigned)ms, l, b.rssi, links[l].rate(), links[l].motion(), links[l].deviation());
                    for (int i = 0; i < kBands; i++) printf(",%.4f", b.band[i]);
                    for (int i = 0; i < kPdBands; i++) printf(",%.4f", b.pd[i]);
                    printf(",%s\n", sg.label);
                }
            }
            const PresenceOut& po = pe.update(links, th, ms);
            if (ms % 1000 == 0 && !raw)
                printf("S,%u,%s,%d,%.1f,%d,%.2f,%.2f,%d,%d,%.2f,%d\n", (unsigned)ms, presenceName(po.state), po.motionLevel,
                       po.bpmSmooth, -1, 0.0, po.drift, po.contact, po.trend, po.strength, po.contactLink);
        }
    }
    return 0;
}
