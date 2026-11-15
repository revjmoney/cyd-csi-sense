// SPDX-License-Identifier: GPL-3.0-or-later
// CYD-CSI-SENSE by JMSCNC, Copyright (C) 2026 Rev. J. Money / JMSCNC (jmscnc.com).
// Licensed GPL-3.0-or-later; keep this attribution (GPLv3 section 7(b), see NOTICE.md).
#include "perim_geom.h"

#include <math.h>
#include <string.h>

namespace csi {
namespace perim {

const char* unitLenSuffix(Units u) { return u == UNIT_FT ? "ft" : "m"; }
const char* unitAreaSuffix(Units u) { return u == UNIT_FT ? "ft2" : "m2"; }
float toDispLen(float meters, Units u) { return u == UNIT_FT ? meters * kFtPerM : meters; }
float toDispArea(float m2, Units u) { return u == UNIT_FT ? m2 * kFtPerM * kFtPerM : m2; }
float fromDispLen(float disp, Units u) { return u == UNIT_FT ? disp / kFtPerM : disp; }

float rssiToMeters(float rssi, const RangeModel& m) {
    float n = m.pathN < 0.4f ? 0.4f : m.pathN;
    float d0 = m.d0M < 0.05f ? 0.05f : m.d0M;
    float exp = (m.rssi0 - rssi) / (10.f * n);
    // clamp to a sane hobby-radio window; this is not a measured max range
    if (exp < -2.f) exp = -2.f;
    if (exp > 3.5f) exp = 3.5f;
    float d = d0 * powf(10.f, exp);
    if (d < 0.05f) d = 0.05f;
    if (d > 200.f) d = 200.f;
    return d;
}

float rangeRelUncert(const RangeModel& m) {
    float n = m.pathN < 0.4f ? 0.4f : m.pathN;
    float sd = m.rssiSd < 1.f ? 1.f : m.rssiSd;
    // dσ/d = ln(10) * σ_RSSI / (10 n)
    float rel = 2.3025851f * sd / (10.f * n);
    if (!m.calibrated) rel *= 1.6f;  // wider band when the model is uncalibrated
    if (rel < 0.15f) rel = 0.15f;
    if (rel > 1.5f) rel = 1.5f;
    return rel;
}

static void orderIds(uint16_t& a, uint16_t& b) {
    if (a > b) { uint16_t t = a; a = b; b = t; }
}

int findTape(const TapeOv* t, int n, uint16_t a, uint16_t b) {
    orderIds(a, b);
    if (!t) return -1;
    for (int i = 0; i < n; i++)
        if (t[i].used && t[i].a == a && t[i].b == b) return i;
    return -1;
}

bool setTape(TapeOv* t, int* n, int max, uint16_t a, uint16_t b, float meters) {
    if (!t || !n || max <= 0 || meters <= 0) return false;
    orderIds(a, b);
    int i = findTape(t, *n, a, b);
    if (i < 0) {
        if (*n >= max) return false;
        i = (*n)++;
        t[i].used = true;
    }
    t[i].a = a;
    t[i].b = b;
    t[i].meters = meters;
    return true;
}

void clearTape(TapeOv* t, int* n, uint16_t a, uint16_t b) {
    int i = findTape(t, n ? *n : 0, a, b);
    if (i < 0 || !t || !n) return;
    t[i] = t[*n - 1];
    t[*n - 1] = TapeOv();
    (*n)--;
}

LinkRange linkRange(uint16_t a, uint16_t b, float rssi, const RangeModel& m, const TapeOv* tapes, int nTapes) {
    LinkRange r;
    int ti = findTape(tapes, nTapes, a, b);
    if (ti >= 0) {
        r.valid = true;
        r.tape = true;
        r.calibrated = true;
        r.meters = tapes[ti].meters;
        r.uncert = 0;  // tape is a manual measurement, not an RSSI estimate
        return r;
    }
    r.valid = true;
    r.tape = false;
    r.calibrated = m.calibrated;
    r.meters = rssiToMeters(rssi, m);
    r.uncert = rangeAbsUncert(r.meters, m);
    return r;
}

// ---------------- MDS / least-squares ----------------
static float hypot2(float x, float y) { return sqrtf(x * x + y * y); }

bool mdsLayout(const float* dist, int n, float* x, float* y) {
    if (!dist || !x || !y || n < 2 || n > kMdsMax) return false;
    int usable = 0;
    for (int i = 0; i < n; i++)
        for (int j = i + 1; j < n; j++)
            if (dist[i * n + j] > 0 || dist[j * n + i] > 0) usable++;
    if (usable <= 0) return false;

    auto d = [&](int i, int j) -> float {
        float a = dist[i * n + j], b = dist[j * n + i];
        if (a > 0 && b > 0) return 0.5f * (a + b);
        return a > 0 ? a : b;
    };

    // Seed: first node at origin, the best-connected neighbour on +x, others
    // near a regular polygon so the relaxation has somewhere to start.
    for (int i = 0; i < n; i++) { x[i] = 0; y[i] = 0; }
    int seed = 1;
    float seedD = d(0, 1);
    for (int j = 2; j < n; j++)
        if (d(0, j) > seedD) { seedD = d(0, j); seed = j; }
    if (seedD <= 0) seedD = 1.f;
    x[seed] = seedD;
    y[seed] = 0;
    for (int i = 1; i < n; i++) {
        if (i == seed) continue;
        float ang = (2.f * kPi * i) / (float)n;
        float ri = d(0, i) > 0 ? d(0, i) : seedD;
        x[i] = ri * cosf(ang);
        y[i] = ri * sinf(ang);
    }

    const int iters = n <= 6 ? 80 : 120;
    for (int it = 0; it < iters; it++) {
        float step = (it < 20) ? 0.35f : (it < 60) ? 0.18f : 0.08f;
        for (int i = 0; i < n; i++) {
            for (int j = i + 1; j < n; j++) {
                float tij = d(i, j);
                if (tij <= 0) continue;
                float dx = x[j] - x[i], dy = y[j] - y[i];
                float cur = hypot2(dx, dy);
                if (cur < 1e-4f) {
                    x[j] += 0.01f;
                    cur = 0.01f;
                    dx = x[j] - x[i];
                }
                float w = 1.f;
                float force = step * w * (cur - tij) / cur;
                x[i] += force * dx * 0.5f;
                y[i] += force * dy * 0.5f;
                x[j] -= force * dx * 0.5f;
                y[j] -= force * dy * 0.5f;
            }
        }
    }
    return true;
}

void alignLayout(float* x, float* y, int n, int originIdx, int dirIdx, float bearingDeg) {
    if (!x || !y || n < 1) return;
    if (originIdx < 0 || originIdx >= n) originIdx = 0;
    float ox = x[originIdx], oy = y[originIdx];
    for (int i = 0; i < n; i++) {
        x[i] -= ox;
        y[i] -= oy;
    }
    if (dirIdx < 0 || dirIdx >= n || dirIdx == originIdx) {
        dirIdx = -1;
        for (int i = 0; i < n; i++) {
            if (i == originIdx) continue;
            if (dirIdx < 0 || hypot2(x[i], y[i]) > hypot2(x[dirIdx], y[dirIdx])) dirIdx = i;
        }
    }
    if (dirIdx < 0) return;
    float ang = atan2f(y[dirIdx], x[dirIdx]);  // current heading of origin->dir, y-down / math
    // We want that vector to sit at bearingDeg clockwise from +x.
    float want = bearingDeg * kPi / 180.f;
    float rot = want - ang;
    float c = cosf(rot), s = sinf(rot);
    for (int i = 0; i < n; i++) {
        float nx = c * x[i] - s * y[i];
        float ny = s * x[i] + c * y[i];
        x[i] = nx;
        y[i] = ny;
    }
}

float shoelaceArea(const float* x, const float* y, int n) {
    if (!x || !y || n < 3) return 0;
    float a = 0;
    for (int i = 0; i < n; i++) {
        int j = (i + 1) % n;
        a += x[i] * y[j] - x[j] * y[i];
    }
    a *= 0.5f;
    return a < 0 ? -a : a;
}

float polygonPerimeter(const float* x, const float* y, int n) {
    if (!x || !y || n < 2) return 0;
    float p = 0;
    int m = n < 3 ? 1 : n;  // a 2-node "polygon" is a single open segment
    for (int i = 0; i < m; i++) {
        int j = (i + 1) % n;
        if (n == 2 && i == 1) break;
        p += hypot2(x[j] - x[i], y[j] - y[i]);
    }
    return p;
}

// ---------------- grid ----------------
static int sqDiv(const GridCfg& c) {
    int d = c.nDiv < 1 ? 1 : (int)c.nDiv;
    while (d * d > kMaxGridCells) d--;
    return d < 1 ? 1 : d;
}
static int pieW(const GridCfg& c) { return c.nWedge < 1 ? 1 : (c.nWedge > 32 ? 32 : (int)c.nWedge); }
static int pieR(const GridCfg& c) {
    int r = c.nRing < 1 ? 1 : (int)c.nRing;
    int w = pieW(c);
    while (w * r > kMaxGridCells && r > 1) r--;
    return r;
}

int gridCellCount(const GridCfg& c) {
    if (c.kind == GRID_PIE) return pieW(c) * pieR(c);
    int d = sqDiv(c);
    return d * d;
}

void gridInitCells(const GridCfg& c, GridCell* cells, int max) {
    int n = gridCellCount(c);
    if (n > max) n = max;
    for (int i = 0; i < n; i++) {
        cells[i] = GridCell();
        if (c.kind == GRID_PIE) {
            int w = pieW(c);
            cells[i].a = (uint8_t)(i % w);
            cells[i].b = (uint8_t)(i / w);
        } else {
            int d = sqDiv(c);
            cells[i].a = (uint8_t)(i % d);
            cells[i].b = (uint8_t)(i / d);
        }
    }
}

static void aabb(const GridCfg& c, float& x0, float& y0, float& x1, float& y1) {
    x0 = c.minX;
    y0 = c.minY;
    x1 = c.maxX;
    y1 = c.maxY;
    if (x1 <= x0) { x0 = 0; x1 = 1000; }
    if (y1 <= y0) { y0 = 0; y1 = 1000; }
}

int gridCellAt(const GridCfg& c, float x, float y) {
    if (c.kind == GRID_PIE) {
        int W = pieW(c), R = pieR(c);
        float dx = x - c.cx, dy = y - c.cy;
        float rad = hypot2(dx, dy);
        float x0, y0, x1, y1;
        aabb(c, x0, y0, x1, y1);
        float maxR = hypot2(fmaxf(fabsf(x0 - c.cx), fabsf(x1 - c.cx)), fmaxf(fabsf(y0 - c.cy), fabsf(y1 - c.cy)));
        if (maxR < 1.f) maxR = 1.f;
        if (rad > maxR * 1.02f) return -1;
        int ir = (int)(rad / maxR * R);
        if (ir >= R) ir = R - 1;
        if (ir < 0) ir = 0;
        float ang = atan2f(dy, dx);  // -pi..pi, 0 = +x
        if (ang < 0) ang += 2.f * kPi;
        int iw = (int)(ang / (2.f * kPi) * W);
        if (iw >= W) iw = W - 1;
        if (iw < 0) iw = 0;
        return ir * W + iw;
    }
    int d = sqDiv(c);
    float x0, y0, x1, y1;
    aabb(c, x0, y0, x1, y1);
    if (x < x0 || y < y0 || x > x1 || y > y1) return -1;
    float gx = (x - x0) / (x1 - x0) * d;
    float gy = (y - y0) / (y1 - y0) * d;
    int ix = (int)gx, iy = (int)gy;
    if (ix >= d) ix = d - 1;
    if (iy >= d) iy = d - 1;
    if (ix < 0) ix = 0;
    if (iy < 0) iy = 0;
    return iy * d + ix;
}

// Segment vs cell AABB (closed). Inclusive so a line on a grid line counts.
static bool segHitsRect(float ax, float ay, float bx, float by, float x0, float y0, float x1, float y1) {
    // Liang-Barsky
    float dx = bx - ax, dy = by - ay;
    float t0 = 0, t1 = 1;
    auto clip = [&](float p, float q) -> bool {
        if (fabsf(p) < 1e-9f) return q >= 0;
        float r = q / p;
        if (p < 0) {
            if (r > t1) return false;
            if (r > t0) t0 = r;
        } else {
            if (r < t0) return false;
            if (r < t1) t1 = r;
        }
        return true;
    };
    if (!clip(-dx, ax - x0)) return false;
    if (!clip(dx, x1 - ax)) return false;
    if (!clip(-dy, ay - y0)) return false;
    if (!clip(dy, y1 - ay)) return false;
    return t1 >= t0;
}

int gridCellsOnSegment(const GridCfg& c, float x0, float y0, float x1, float y1, int* idx, int maxIdx) {
    if (!idx || maxIdx <= 0) return 0;
    int n = 0;
    auto add = [&](int id) {
        if (id < 0) return;
        for (int i = 0; i < n; i++) if (idx[i] == id) return;
        if (n < maxIdx) idx[n++] = id;
    };
    if (c.kind == GRID_SQUARE) {
        int d = sqDiv(c);
        float ax, ay, bx, by;
        aabb(c, ax, ay, bx, by);
        float cw = (bx - ax) / d, ch = (by - ay) / d;
        for (int iy = 0; iy < d; iy++)
            for (int ix = 0; ix < d; ix++) {
                float rx0 = ax + ix * cw, ry0 = ay + iy * ch;
                float rx1 = rx0 + cw, ry1 = ry0 + ch;
                if (segHitsRect(x0, y0, x1, y1, rx0, ry0, rx1, ry1)) add(iy * d + ix);
            }
        return n;
    }
    // Pie: sample along the segment plus endpoints. Dense enough for these cell sizes.
    const int S = 48;
    for (int s = 0; s <= S; s++) {
        float t = (float)s / (float)S;
        add(gridCellAt(c, x0 + t * (x1 - x0), y0 + t * (y1 - y0)));
    }
    return n;
}

void gridAddLink(GridCell* cells, int nCells, const int* crossed, int nCrossed, float motionW, float occW) {
    if (!cells || !crossed || nCrossed <= 0) return;
    float inv = 1.f / (float)nCrossed;
    for (int i = 0; i < nCrossed; i++) {
        int k = crossed[i];
        if (k < 0 || k >= nCells) continue;
        cells[k].scoreMove += motionW * inv;
        cells[k].scoreOcc += occW * inv;
    }
}

void gridTick(GridCell* cells, int n, uint32_t dtMs, float moveThr, float occThr) {
    if (!cells || n <= 0) return;
    float dt = dtMs / 1000.f;
    if (dt < 0) dt = 0;
    if (dt > 2.f) dt = 2.f;
    const float tauM = 2.2f, tauO = 4.0f;
    float kM = expf(-dt / tauM), kO = expf(-dt / tauO);
    for (int i = 0; i < n; i++) {
        cells[i].scoreMove *= kM;
        cells[i].scoreOcc *= kO;
        if (cells[i].scoreMove < 0.02f) cells[i].scoreMove = 0;
        if (cells[i].scoreOcc < 0.02f) cells[i].scoreOcc = 0;
        if (cells[i].scoreMove >= moveThr) cells[i].state = CELL_MOVE;
        else if (cells[i].scoreOcc >= occThr) cells[i].state = CELL_OCCUPIED;
        else cells[i].state = CELL_IDLE;
    }
}

// "Learn empty area": threshold from the quiet-window peak (map core, used by PerimMap).
float learnThreshold(float quietPeak, float sens, float margin) {
    if (sens <= 0) sens = 1;
    float t = quietPeak * sens * margin;
    if (t < 1.0f) t = 1.0f;
    if (t > 12.0f) t = 12.0f;
    return t;
}

}  // namespace perim
}  // namespace csi
