# 11 — Auto shape, RSSI ranging, dimensions and grid mode

14 November 2026. CYD-CSI-SENSE by JMSCNC.

Follow-on to the tripwire stick-figure / multilingual alert work. Still **not run on hardware**. These notes are about the firmware and host-tested geometry, not field results.

## Auto shape

New installs default to **Auto**. The live node count, including the base, picks the polygon: 2 a line, 3 a triangle, 4 a square, 5 a pentagon, 6 a hexagon, 7 a heptagon, 8 an octagon, more than 8 a circle. Display positions lerp over about a second when the count changes. Manual slot and freeform overrides stay put.

Saved NVS shape values were not renumbered (0–3 stay triangle / square / circle / octagon) so an older install that saved “circle” still comes up as a circle. Auto is 4; line / pentagon / hexagon / heptagon follow.

Explicit triangle / square / circle / octagon still park the base in the middle unless it has a manual slot, so the existing layout tests and older maps keep working. Auto puts every live unit, including the base, on a vertex.

## Every hearing pair is a tripwire

`shapeExpectedPairs` is now the complete graph of the slots (edges plus interior chords / centre-lines). The HUD and dashboard already drew every measured `MapLink`; expected pairs fill in the grey “not yet scored” lines. An octagon is K8 (28 pairs), not the old 20-pair subset. The map allows up to 128 undirected links (a complete graph of 12 units is 66; 24-node complete will not fit).

Contact is still estimated from disturbed-link crossings and midpoints. That part is still link geometry, not range or bearing.

## Ranging, MDS, dimensions

RSSI is turned into a length with the usual log-distance model, `d = d0 · 10^((rssi0 − rssi)/(10 n))`. Default `n = 2.5` is a generic indoor guess, **not** a measurement of this project. Uncalibrated estimates get a wider ± band and must be labelled **uncal. est. ±**. A CAL step at a known distance, or a per-link tape override, replaces that guess (tape uncertainty is zero). Distances are clamped to a hobby-radio window; that is not a measured max range.

When enough pairwise lengths exist, iterative stress relaxation (a least-squares / MDS sketch, at most 16 points) places the units, then the figure is aligned so node 1 sits at the origin and the direction toward another unit matches the layout bearing (clockwise from +x, y down / screen). That bearing is **layout only, relative to node 1**, not a sensing direction. Each node can store a local orientation offset, subtracted only on its own bearing page.

The master map reports ring side lengths, perimeter and shoelace area, with an m / ft toggle. A two-node “polygon” is one open segment (area 0). Metric coordinates are fitted into the 0…1000 map so the figure stays on screen. Followers get a compact `PT_LAYOUT` flood (protocol version stays 2; beacon and summary sizes are unchanged) so they can show estimated distance and bearing.

## Grid mode

The enclosed area can be a square grid (adjustable division, capped at 64 cells) or pie / wedge sectors from the centroid (adjustable wedges, optional rings). A tripped link contributes its motion weight, or a mid-band presence weight (0.35 ≤ score ≤ 1.0, since the summaries still have no separate “still” field), split by the inverse of how many cells the segment crosses. Two links that share a cell add, so intersections boost. Cells decay (about 2.2 s for movement, 4 s for occupied) and show idle, MOVEMENT (bright / blinking) or OCCUPIED (steady). The HUD, the 1-bit retro map and the web dashboard all honour a links / grid / both toggle.

The grid is **approximate**. Resolution depends on how many links actually cross the space. It is not a heat map from hardware we have not run.

## Node screens and serial

A follower CYD cycles, with the same CRT / blinds / wipe / iris / pixel / glitch transitions, through its number page, a neighbour-distance page (est. ±) and a bearing page (rel. n1, not sensing). Bare nodes print the same figures on serial `status`. Local units and orientation live in NVS (`perimloc`).

Master serial and the dashboard also gained `units`, `bearing`, `cal`, `tape`, `grid`, `gridn` / `wedges` / `rings`, and `view`.

## Tests and renders

`test/host/test_geom.cpp` covers log-distance, tape overrides, MDS, shoelace / perimeter, square-grid Liang-Barsky intersection, inverse-n scoring, intersection boost, movement / occupied / idle decay, and a pie-sector radial segment. `test_perimeter.cpp` covers Auto-from-count (line, square including the base, pentagon, circle), kept manual slots when a node joins, complete-graph pair counts, and the `PT_LAYOUT` frame size / tag check. Legacy square-around-centre and ring-order tests still pass.

Layout RENDERS (not photos, DEMO values) are in `docs/media/`: `cyd-hud-dims-render.png`, `cyd-node-range-render.png`, `cyd-auto-morph-render.gif`, `cyd-hud-grid-square-render.png`, `cyd-hud-grid-pie-render.png`.

Host tests pass. Firmware builds are recorded in the README size table after `pio run`.

## Follow-up (same day): panel / area / grid status

A review of `cyd-hud-grid-pie-render.png` found a pentagon drawn with a side panel that still said "units 4/4 links 6", "A -- P --" and CLEAR. That copy was leftover demo state in `tools/render_layout.py` (hardcoded panel, dim edge labels). The script now takes counts, hot links, CONTACT/MOVEMENT and area/perimeter from the figure it actually drew. Shape HUD renders were also switched to the complete graph so they match the firmware tripwires.

Checking the firmware against those symptoms also found two real bugs, now covered by host tests:

- Auto area could come out as 0 when MDS was given only a ring of equal taped sides (a 4-cycle is under-constrained and can collapse). The map now falls back to the regular-polygon estimate when the MDS area is degenerate. Perimeter from the tapes was already fine.
- Grid cells on the first `update()` never left IDLE, because `gridTick` was skipped when `dt` was 0, and a typical tripped link split across a 6×6 grid landed below the 0.4 movement threshold. Classification now always runs, and the working thresholds are 0.12 / 0.08 so a single trip still lights MOVEMENT. The HUD contact block also shows MOVEMENT or OCCUPIED from grid hits instead of CLEAR when cells are lit.

These remain estimates. No hardware run.
