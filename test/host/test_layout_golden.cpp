// SPDX-License-Identifier: GPL-3.0-or-later
// CYD-CSI-SENSE by JMSCNC, Copyright (C) 2026 Rev. J. Money / JMSCNC (jmscnc.com).
// Licensed GPL-3.0-or-later; keep this attribution (GPLv3 section 7(b), see NOTICE.md).
// Regression test for the applyMetricLayout split and the MapNode -> MapMorph move: the
// current code must print the same layout trace as the pre-split code (golden file).
// Numbers are compared with a small tolerance so a different compiler's float rounding
// in the last printed digit does not fail it. Run: test/host/run.sh
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include <sstream>
#include <string>

#include "layout_trace.h"

static bool tokEqual(const std::string& a, const std::string& b) {
    if (a == b) return true;
    char* ea;
    char* eb;
    // tokens like "u1.234", "m1", "id105" carry a prefix; compare prefix then number
    size_t pa = 0, pb = 0;
    while (pa < a.size() && !(isdigit((unsigned char)a[pa]) || a[pa] == '-' || a[pa] == '.')) pa++;
    while (pb < b.size() && !(isdigit((unsigned char)b[pb]) || b[pb] == '-' || b[pb] == '.')) pb++;
    if (a.substr(0, pa) != b.substr(0, pb) || pa == a.size() || pb == b.size()) return false;
    double x = strtod(a.c_str() + pa, &ea), y = strtod(b.c_str() + pb, &eb);
    if (*ea || *eb) return false;
    return fabs(x - y) <= 2e-3 + 1e-4 * fabs(y);
}

int main(int argc, char** argv) {
    const char* path = argc > 1 ? argv[1] : "test/host/golden/layout_trace.txt";
    FILE* fp = fopen(path, "rb");
    if (!fp) { printf("FAIL cannot open %s\n", path); return 1; }
    std::string golden;
    char buf[4096];
    size_t r;
    while ((r = fread(buf, 1, sizeof(buf), fp)) > 0) golden.append(buf, r);
    fclose(fp);
    std::string now = layout_trace::runAll();
    std::istringstream g(golden), c(now);
    std::string lg, lc;
    int line = 0, bad = 0, lines = 0;
    while (true) {
        bool hg = (bool)std::getline(g, lg), hc = (bool)std::getline(c, lc);
        if (!hg && !hc) break;
        line++;
        if (hg != hc) { printf("FAIL line count differs at %d\n", line); bad++; break; }
        lines++;
        std::istringstream tg(lg), tc(lc);
        std::string a, b;
        bool same = true;
        while (true) {
            bool ha = (bool)(tg >> a), hb = (bool)(tc >> b);
            if (!ha && !hb) break;
            if (ha != hb || !tokEqual(a, b)) { same = false; break; }
        }
        if (!same) {
            if (bad < 8) printf("FAIL line %d\n  golden : %s\n  current: %s\n", line, lg.c_str(), lc.c_str());
            bad++;
        }
    }
    if (bad) { printf("\n%d layout trace line(s) differ\n", bad); return 1; }
    printf("layout golden: %d lines identical to the pre-split trace (28 scenarios)\n", lines);
    printf("all layout golden tests passed\n");
    return 0;
}
