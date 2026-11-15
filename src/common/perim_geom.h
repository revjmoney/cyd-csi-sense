// SPDX-License-Identifier: GPL-3.0-or-later
// CYD-CSI-SENSE by JMSCNC, Copyright (C) 2026 Rev. J. Money / JMSCNC (jmscnc.com).
// Licensed GPL-3.0-or-later; keep this attribution (GPLv3 section 7(b), see NOTICE.md).
//
// Portable ranging, MDS / least-squares layout, polygon measures and grid scoring
// for PERIMETER MODE. Host-tested. RSSI distances are estimates (label "est. ±");
// layout bearing is relative to node 1, not a sensing direction. Grid cells are
// approximate; resolution depends on link density.
#pragma once
#include <stdint.h>

namespace csi {
namespace perim {

constexpr int kMdsMax = 16;
constexpr int kMaxGridCells = 64;
constexpr int kMaxTapes = 32;
constexpr float kFtPerM = 3.2808399f;
constexpr float kPi = 3.14159265f;

enum Units : uint8_t { UNIT_M = 0, UNIT_FT = 1 };
enum GridKind : uint8_t { GRID_SQUARE = 0, GRID_PIE = 1 };
enum MapView : uint8_t { VIEW_LINKS = 0, VIEW_GRID = 1, VIEW_BOTH = 2 };
enum CellState : uint8_t { CELL_IDLE = 0, CELL_MOVE = 1, CELL_OCCUPIED = 2 };

const char* unitLenSuffix(Units u);
const char* unitAreaSuffix(Units u);
float toDispLen(float meters, Units u);
float toDispArea(float m2, Units u);
float fromDispLen(float disp, Units u);

// Log-distance path loss: rssi(d) = rssi0 - 10 n log10(d / d0).
// Default n = 2.5 is a generic indoor guess, not a measurement of this project.
struct RangeModel {
    float d0M = 1.0f;
    float rssi0 = -45.f;
    float pathN = 2.5f;
    bool calibrated = false;
    float rssiSd = 4.0f;  // 1-sigma RSSI scatter used for the ± band
};

float rssiToMeters(float rssi, const RangeModel& m);
float rangeRelUncert(const RangeModel& m);  // 1-sigma fraction of d
inline float rangeAbsUncert(float dM, const RangeModel& m) { return dM * rangeRelUncert(m); }

struct TapeOv {
    bool used = false;
    uint16_t a = 0, b = 0;
    float meters = 0;
};
int findTape(const TapeOv* t, int n, uint16_t a, uint16_t b);
bool setTape(TapeOv* t, int* n, int max, uint16_t a, uint16_t b, float meters);
void clearTape(TapeOv* t, int* n, uint16_t a, uint16_t b);

struct LinkRange {
    bool valid = false;
    bool tape = false;
    bool calibrated = false;
    float meters = 0;
    float uncert = 0;  // ± metres, 1-sigma estimate
};
LinkRange linkRange(uint16_t a, uint16_t b, float rssi, const RangeModel& m, const TapeOv* tapes, int nTapes);

// Place up to kMdsMax points from a pairwise distance matrix (n*n row-major metres;
// d <= 0 means missing). Iterative least-squares / stress relaxation, then optional
// classical MDS polish when the matrix is dense enough. Returns false if n < 2 or
// there are no usable distances.
bool mdsLayout(const float* dist, int n, float* x, float* y);
// originIdx at (0,0); the vector toward dirIdx is rotated to bearingDeg (clockwise
// from +x, y down / screen convention so it matches the map). Layout bearing only;
// not a sensing direction.
void alignLayout(float* x, float* y, int n, int originIdx, int dirIdx, float bearingDeg);

float shoelaceArea(const float* x, const float* y, int n);      // m^2, absolute
float polygonPerimeter(const float* x, const float* y, int n);  // m, closed ring

struct GridCfg {
    GridKind kind = GRID_SQUARE;
    uint8_t nDiv = 6;    // square: nDiv x nDiv, clamped so count <= kMaxGridCells
    uint8_t nWedge = 8;  // pie wedges
    uint8_t nRing = 2;   // pie rings (>=1)
    float minX = 0, minY = 0, maxX = 1000, maxY = 1000;
    float cx = 500, cy = 500;
};

struct GridCell {
    uint8_t a = 0, b = 0;  // square: col,row; pie: wedge,ring
    float scoreMove = 0, scoreOcc = 0;
    CellState state = CELL_IDLE;
};

int gridCellCount(const GridCfg& c);
void gridInitCells(const GridCfg& c, GridCell* cells, int max);
int gridCellAt(const GridCfg& c, float x, float y);  // -1 if outside
// Cell indices the segment crosses (unique). Returns the count.
int gridCellsOnSegment(const GridCfg& c, float x0, float y0, float x1, float y1, int* idx, int maxIdx);
// Split a link's weight across the cells it crosses (inverse of the count). Two
// links that cross the same cell add, so intersections boost.
void gridAddLink(GridCell* cells, int nCells, const int* crossed, int nCrossed, float motionW, float occW);
void gridTick(GridCell* cells, int n, uint32_t dtMs, float moveThr = 0.4f, float occThr = 0.3f);

// Per-link "learn empty area" threshold: quiet peak x sens x margin, clamped to 1..12.
float learnThreshold(float quietPeak, float sens, float margin = 1.3f);

}  // namespace perim
}  // namespace csi
