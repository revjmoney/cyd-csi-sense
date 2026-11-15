// SPDX-License-Identifier: GPL-3.0-or-later
// CYD-CSI-SENSE by JMSCNC, Copyright (C) 2026 Rev. J. Money / JMSCNC (jmscnc.com).
// Licensed GPL-3.0-or-later; keep this attribution (GPLv3 section 7(b), see NOTICE.md).
//
// Deterministic PERIMETER layout scenarios (2..24 nodes, every shape, RSSI with and
// without calibration, tapes, bearing, manual place / unplace, link recycling) that print
// the map's layout, metric fit, sides and on-screen glide positions every tick. The golden
// file test/host/golden/layout_trace.txt was produced by the code before the
// applyMetricLayout split and the MapMorph move (commit 9abba04); test_layout_golden
// checks the current code still prints the same numbers.
#pragma once
#include <math.h>
#include <stdarg.h>
#include <stdio.h>
#include <string>

#include "perimeter.h"
#ifndef LAYOUT_TRACE_OLD_MORPH
#include "map_morph.h"
#endif

namespace layout_trace {
using namespace csi::perim;

struct Lcg {
    uint32_t s;
    explicit Lcg(uint32_t seed) : s(seed * 2654435761u + 12345u) {}
    uint32_t next() { s = s * 1664525u + 1013904223u; return s >> 8; }
    float uni() { return (next() & 0xffff) / 65535.f; }
};

struct Out {
    std::string s;
    void f(const char* fmt, ...) __attribute__((format(printf, 2, 3))) {
        char b[256];
        va_list ap;
        va_start(ap, fmt);
        vsnprintf(b, sizeof(b), fmt, ap);
        va_end(ap);
        s += b;
    }
};

#ifdef LAYOUT_TRACE_OLD_MORPH
struct Disp {
    void tick(const PerimMap&, uint32_t) {}
    void attach(PerimMap&) {}
    void clear() {}
    int16_t x(const PerimMap& m, int i) const { return m.nodes[i].hadPos ? m.nodes[i].dx : m.nodes[i].x; }
    int16_t y(const PerimMap& m, int i) const { return m.nodes[i].hadPos ? m.nodes[i].dy : m.nodes[i].y; }
};
#else
using Disp = MapMorph;
#endif

inline void dump(Out& o, const char* tag, int sc, int tick, const PerimMap& m, const Disp& d) {
    o.f("S%d T%d %s shape=%d res=%d slots=%d ready=%d cal=%d area=%.3f peri=%.3f sides=%d\n", sc, tick, tag,
        (int)m.shape, (int)m.resolved(), m.nSlots, m.metricReady, m.metricCalibrated, m.areaM2, m.perimM, m.nSides);
    for (int i = 0; i < m.nSides; i++)
        o.f(" side %u-%u %.3f u%.3f t%d\n", m.sideA[i], m.sideB[i], m.sideM[i], m.sideUnc[i], m.sideTape[i]);
    for (int i = 0; i < kMaxNodes; i++) {
        const MapNode& n = m.nodes[i];
        if (!n.used) continue;
        o.f(" n%d id%u xy %d %d disp %d %d m%d %.3f %.3f slot%d num%u\n", i, n.id, n.x, n.y, d.x(m, i), d.y(m, i),
            n.hasMetric, n.xm, n.ym, (int)n.slot, n.nodeNum);
    }
}

// one scenario: nodes at random spots in a yard, links heard with log-distance RSSI
inline void scenario(Out& o, int sc) {
    Lcg r(sc);
    const int n = sc < 20 ? 2 + sc % 9 : sc < 26 ? 11 + (sc - 20) * 2 : 24;
    float px[kMaxNodes], py[kMaxNodes];
    uint16_t id[kMaxNodes];
    for (int i = 0; i < n; i++) {
        px[i] = r.uni() * 20.f;
        py[i] = r.uni() * 20.f;
        id[i] = i == 0 ? 1 : (uint16_t)(100 + i * 7 + sc);
    }
    PerimMap m;
    Disp d;
    d.attach(m);
    m.reset(1);
    d.clear();
    const LayoutShape shapes[] = {SHAPE_AUTO, SHAPE_SQUARE, SHAPE_CIRCLE, SHAPE_TRIANGLE, SHAPE_OCTAGON,
                                  SHAPE_LINE, SHAPE_PENTAGON, SHAPE_HEXAGON, SHAPE_HEPTAGON};
    m.setShape(shapes[sc % 9], 3 + sc % 10);
    if (sc % 3 == 1) {
        RangeModel rm;
        rm.rssi0 = -40.f - (sc % 5);
        rm.pathN = 2.0f + 0.1f * (sc % 7);
        rm.calibrated = true;
        m.setRangeModel(rm);
    }
    if (sc % 4 == 2) m.setBearing(15.f * (sc % 12));
    const float drop = sc % 7 == 3 ? 0.85f : sc % 5 == 0 ? 0.35f : 0.1f;
    uint32_t t = 1000;
    for (int tick = 0; tick < 14; tick++, t += 500) {
        for (int i = 0; i < n; i++) m.touchNode(id[i], 3700, 1, 0, t, (uint8_t)(i + 1), (uint32_t)(i + 1));
        for (int i = 0; i < n && !(sc % 6 == 4 && tick < 3); i++) {
            PSummaryHead h = {};
            h.orig = id[i];
            PEntry e[kMaxEntries];
            int ne = 0;
            for (int k = 0; k < n && ne < kMaxEntries; k++) {
                int j = (i + 1 + k + tick) % n;
                if (j == i || r.uni() < drop) continue;
                float dd = sqrtf((px[i] - px[j]) * (px[i] - px[j]) + (py[i] - py[j]) * (py[i] - py[j])) + 0.3f;
                float rs = -45.f - 25.f * log10f(dd) + (r.uni() - 0.5f) * 6.f;
                if (rs < -99) rs = -99;
                float s = r.uni() < 0.1f ? 2.5f : r.uni() * 0.6f;
                e[ne++] = {id[j], qScore(s), (int8_t)rs};
            }
            h.n = (uint8_t)ne;
            m.ingest(h, e, t);
        }
        if (tick == 3) m.setShape(shapes[(sc + 4) % 9], 3 + (sc + 3) % 10);
        if (tick == 5 && n >= 3) {
            for (int k = 0; k < 3; k++) {
                int a = (k * 2 + sc) % n, b = (k * 2 + 1 + sc) % n;
                if (a == b) continue;
                float dd = sqrtf((px[a] - px[b]) * (px[a] - px[b]) + (py[a] - py[b]) * (py[a] - py[b]));
                m.setTapeLink(id[a], id[b], dd < 0.5f ? 0.5f : dd);
            }
        }
        if (tick == 6 && n >= 2) {
            m.place(id[1], 100 + (sc * 37) % 800, 100 + (sc * 53) % 800);
            m.layout();
            dump(o, "placed", sc, tick, m, d);
        }
        if (tick == 8) {
            m.unplaceAll();
            m.layout();
            dump(o, "unplaced", sc, tick, m, d);
        }
        if (tick == 9 && sc % 2) m.calibrate(3.f, -55.f - sc % 6);
        if (tick == 10 && n >= 4) {
            m.assignSlot(id[2], 0);
            m.layout();
        }
        m.update(t);
        d.tick(m, t);
        dump(o, "tick", sc, tick, m, d);
    }
}

inline std::string runAll() {
    Out o;
    for (int sc = 0; sc < 28; sc++) scenario(o, sc);
    return o.s;
}

}  // namespace layout_trace
