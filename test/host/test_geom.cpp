// SPDX-License-Identifier: GPL-3.0-or-later
// CYD-CSI-SENSE by JMSCNC, Copyright (C) 2026 Rev. J. Money / JMSCNC (jmscnc.com).
// Licensed GPL-3.0-or-later; keep this attribution (GPLv3 section 7(b), see NOTICE.md).
// Host tests for ranging, MDS, area/perimeter and grid scoring. Run: test/host/run.sh
#include <math.h>
#include <stdio.h>
#include <string.h>
#include "perim_geom.h"

using namespace csi::perim;

static int fails = 0;
#define CHECK(c) do { if (!(c)) { printf("FAIL %s:%d  %s\n", __FILE__, __LINE__, #c); fails++; } } while (0)
static bool near(float a, float b, float tol) { return fabsf(a - b) <= tol; }

int main() {
    // Units
    CHECK(near(toDispLen(1.f, UNIT_FT), kFtPerM, 0.001f));
    CHECK(near(fromDispLen(kFtPerM, UNIT_FT), 1.f, 0.001f));
    CHECK(near(toDispArea(1.f, UNIT_FT), kFtPerM * kFtPerM, 0.01f));
    CHECK(strcmp(unitLenSuffix(UNIT_M), "m") == 0);

    // Log-distance: at d0, rssi == rssi0 => d == d0
    RangeModel m;
    m.d0M = 2.0f;
    m.rssi0 = -40.f;
    m.pathN = 2.0f;
    m.calibrated = true;
    m.rssiSd = 4.f;
    CHECK(near(rssiToMeters(-40.f, m), 2.0f, 0.02f));
    // 10 n log10(d/d0) = 6 dB weaker => d/d0 = 10^(0.6/2) = 10^0.3 ≈ 2
    CHECK(near(rssiToMeters(-46.f, m), 4.0f, 0.08f));
    float rel = rangeRelUncert(m);
    CHECK(rel > 0.2f && rel < 0.8f);
    m.calibrated = false;
    CHECK(rangeRelUncert(m) > rel);  // uncalibrated is a wider band

    TapeOv tapes[4];
    int nt = 0;
    CHECK(setTape(tapes, &nt, 4, 20, 10, 5.5f));
    CHECK(nt == 1);
    LinkRange lr = linkRange(10, 20, -80.f, m, tapes, nt);
    CHECK(lr.valid && lr.tape && near(lr.meters, 5.5f, 0.001f) && lr.uncert == 0);
    lr = linkRange(10, 30, -40.f, m, tapes, nt);
    CHECK(lr.valid && !lr.tape);
    clearTape(tapes, &nt, 10, 20);
    CHECK(nt == 0);

    // Shoelace + perimeter: 3-4-5 right triangle
    float tx[3] = {0, 3, 0}, ty[3] = {0, 0, 4};
    CHECK(near(shoelaceArea(tx, ty, 3), 6.0f, 0.01f));
    CHECK(near(polygonPerimeter(tx, ty, 3), 12.0f, 0.02f));
    // unit square
    float sx[4] = {0, 1, 1, 0}, sy[4] = {0, 0, 1, 1};
    CHECK(near(shoelaceArea(sx, sy, 4), 1.0f, 0.01f));
    CHECK(near(polygonPerimeter(sx, sy, 4), 4.0f, 0.02f));
    // a line (2 points)
    float lx[2] = {0, 5}, ly[2] = {0, 0};
    CHECK(near(polygonPerimeter(lx, ly, 2), 5.0f, 0.01f));
    CHECK(shoelaceArea(lx, ly, 2) == 0);

    // MDS: 3 nodes, equilateral side 2. Recover distances and area (√3).
    float d3[9] = {0};
    d3[0 * 3 + 1] = d3[1 * 3 + 0] = 2;
    d3[0 * 3 + 2] = d3[2 * 3 + 0] = 2;
    d3[1 * 3 + 2] = d3[2 * 3 + 1] = 2;
    float x[16], y[16];
    CHECK(mdsLayout(d3, 3, x, y));
    alignLayout(x, y, 3, 0, 1, 0);  // node 0 at origin, node 1 on +x
    CHECK(near(x[0], 0, 0.05f) && near(y[0], 0, 0.05f));
    CHECK(near(x[1], 2.f, 0.12f) && near(y[1], 0, 0.12f));
    auto distij = [&](int i, int j) { return sqrtf((x[i] - x[j]) * (x[i] - x[j]) + (y[i] - y[j]) * (y[i] - y[j])); };
    CHECK(near(distij(0, 1), 2.f, 0.12f));
    CHECK(near(distij(0, 2), 2.f, 0.12f));
    CHECK(near(distij(1, 2), 2.f, 0.12f));
    CHECK(near(shoelaceArea(x, y, 3), 1.7320508f, 0.2f));

    // MDS: unit square (sides 1, diagonals √2)
    float d4[16] = {0};
    auto setd = [&](int i, int j, float v) { d4[i * 4 + j] = d4[j * 4 + i] = v; };
    setd(0, 1, 1);
    setd(1, 2, 1);
    setd(2, 3, 1);
    setd(3, 0, 1);
    setd(0, 2, 1.41421356f);
    setd(1, 3, 1.41421356f);
    CHECK(mdsLayout(d4, 4, x, y));
    alignLayout(x, y, 4, 0, 1, 0);
    CHECK(near(distij(0, 1), 1.f, 0.12f));
    CHECK(near(distij(1, 2), 1.f, 0.12f));
    CHECK(near(distij(0, 2), 1.414f, 0.15f));
    CHECK(near(shoelaceArea(x, y, 4), 1.f, 0.2f));
    CHECK(near(polygonPerimeter(x, y, 4), 4.f, 0.25f));

    // Grid: 4x4 over [0,4]x[0,4]. A segment (0.5,0.5)->(3.5,0.5) runs along row 0
    // through columns 0,1,2,3 — four cells.
    GridCfg gc;
    gc.kind = GRID_SQUARE;
    gc.nDiv = 4;
    gc.minX = 0;
    gc.minY = 0;
    gc.maxX = 4;
    gc.maxY = 4;
    CHECK(gridCellCount(gc) == 16);
    CHECK(gridCellAt(gc, 0.5f, 0.5f) == 0);
    CHECK(gridCellAt(gc, 3.5f, 0.5f) == 3);
    int crossed[16];
    int nc = gridCellsOnSegment(gc, 0.5f, 0.5f, 3.5f, 0.5f, crossed, 16);
    CHECK(nc == 4);
    // a diagonal from (0.5,0.5) to (3.5,3.5) hits the four diagonal cells
    nc = gridCellsOnSegment(gc, 0.5f, 0.5f, 3.5f, 3.5f, crossed, 16);
    CHECK(nc >= 4 && nc <= 12);
    auto has = [&](int id) { for (int i = 0; i < nc; i++) if (crossed[i] == id) return true; return false; };
    CHECK(has(0) && has(5) && has(10) && has(15));  // the four on-diagonal cells

    GridCell cells[kMaxGridCells];
    gridInitCells(gc, cells, kMaxGridCells);
    int four[4] = {0, 1, 2, 3};
    gridAddLink(cells, 16, four, 4, 8.f, 0);
    CHECK(near(cells[0].scoreMove, 2.f, 0.01f));  // 8 / 4 cells
    CHECK(near(cells[3].scoreMove, 2.f, 0.01f));
    // a second link through cell 0 and 4: cell 0 is boosted by the intersection
    int two[2] = {0, 4};
    gridAddLink(cells, 16, two, 2, 4.f, 0);
    CHECK(near(cells[0].scoreMove, 4.f, 0.01f));  // 2 + 4/2
    CHECK(near(cells[4].scoreMove, 2.f, 0.01f));
    CHECK(cells[5].scoreMove == 0);

    // Occupied vs movement classification + decay
    cells[0].scoreMove = 1.0f;
    cells[1].scoreMove = 0;
    cells[1].scoreOcc = 0.8f;
    cells[2].scoreMove = 0;
    cells[2].scoreOcc = 0;
    gridTick(cells, 16, 0, 0.4f, 0.3f);
    CHECK(cells[0].state == CELL_MOVE);
    CHECK(cells[1].state == CELL_OCCUPIED);
    CHECK(cells[2].state == CELL_IDLE);
    float before = cells[0].scoreMove;
    gridTick(cells, 16, 1000, 0.4f, 0.3f);
    CHECK(cells[0].scoreMove < before && cells[0].scoreMove > 0);

    // Pie: 4 wedges, 2 rings, centroid at origin, radius 10 (AABB -10..10)
    GridCfg pie;
    pie.kind = GRID_PIE;
    pie.nWedge = 4;
    pie.nRing = 2;
    pie.cx = 0;
    pie.cy = 0;
    pie.minX = -10;
    pie.minY = -10;
    pie.maxX = 10;
    pie.maxY = 10;
    CHECK(gridCellCount(pie) == 8);
    // a point on +x, near the origin: ring 0, wedge 0 (ang≈0)
    int p0 = gridCellAt(pie, 2.f, 0.1f);
    CHECK(p0 >= 0);
    // mid-radius along +x should be ring 0 or 1, same wedge as far +x
    int p1 = gridCellAt(pie, 8.f, 0.1f);
    CHECK(p1 >= 0 && p1 != p0);  // different rings
    CHECK((p0 % 4) == (p1 % 4));
    // a radial segment from the centre along +x crosses both rings of one wedge
    nc = gridCellsOnSegment(pie, 0.2f, 0.f, 9.0f, 0.1f, crossed, 16);
    CHECK(nc == 2);

    printf("geom: ranging, tape, MDS, shoelace/perimeter, square+pie grid scoring ok\n");
    if (fails) { printf("%d geom test(s) FAILED\n", fails); return 1; }
    printf("all geom tests passed\n");
    return 0;
}
