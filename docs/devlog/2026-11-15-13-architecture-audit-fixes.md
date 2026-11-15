# 13 — Architecture audit fixes: one-way modules, split hot spots, caps, cleanups

15 November 2026. CYD-CSI-SENSE by JMSCNC.

An architecture audit of the tree at `9abba04` (include graph, coupling, lizard complexity, buffer caps)
found four groups of issues. Jason asked to fix all four. This entry is the record. **Nothing was flashed or
run on hardware.** All four envs build, and the PC tests pass, including new ones that pin the old behaviour.
Apart from the cap changes and the new input checks, firmware behaviour is meant to be identical.

## 1. Module cycle `field_base <-> perim_base` removed

- `perim_base.cpp` no longer includes `field_base.h`. It exposes `PerimFieldHooks` (begin, onMap,
  onLearnDone, queueOut) and `perimSetFieldHooks()`, the same pattern `perim_node` already uses for its sinks.
- `field_base` registers its functions with `fieldInstall()`. `engine` calls it just before `perimBegin()`,
  and `perimBegin` still calls the field `begin` hook at the same point as before (before `nodeBegin`).
- `tools/include_graph.py` checks this now: 0 header cycles, 0 file cycles, 0 module cycles (it was 1).

## 2. The three CCN-100 functions are split into named steps

| Function | CCN before | CCN after | Steps |
|---|---:|---:|---|
| `ui::nodeUiLoop` | 108 | 13 | gather links + state, then one scene: trip, wizard, walk test, calm, CRT finish, idle pages (status / distances / bearings) |
| `PerimMap::applyMetricLayout` | 104 | 4 | clear, distances + MDS + anchors, ring, sides, area/perimeter, metre coordinates, Auto fit |
| `app::fieldOnMap` | 101 | 4 | pending actions, arm/schedule, trip edges, alarm, NODE LOST, heatmap frame, wizard samples, PT_STATE |
| `ui::drawHudMap` | 82 | 1 | backdrop, grid cells (square / pie), base pulse, links, trail, nodes, contact reticle |
| `ui::loop` | 76 | 15 | touch dispatch, retro HUD (header, grid, links/nodes), screen switch |

The largest new helper is 23 (`field::wizardPairs`). Trip-edge detection and the wizard pair list moved to
`src/common/field_map.*`, so they are host-tested now.

Proof that the metric layout did not change: `test/host/layout_trace.h` runs 28 scenarios (2–24 nodes,
every shape, RSSI with and without calibration, tapes, bearing, manual place/unplace, link recycling) and
prints every node position, the metric fit, the sides and the on-screen glide each tick. The golden file was
produced from the `9abba04` code. The new code prints the same 6,732 lines byte for byte.
`test_layout_golden` checks this on every run.

## 3. Caps aligned with `kMaxLinks = 128`

| Cap | Before | After | On overflow |
|---|---:|---:|---|
| `ReplayGeom.links` | 64 | `kMaxLinks` (128) | cannot overflow (static_assert) |
| `kWizMaxPairs` | 66 | `kMaxLinks` (128) | counted, logged on serial, shown on the CYD wizard ("+N skipped") and in `/api/field` `wiz.dropped` + dashboard |
| `kMaxTunes` | 48 | `kMaxLinks` (128) | `setTune` refuses, `PerimMap::tunesDropped` counts it, serial log, `/api/tune` `tunesDropped` + dashboard |

A 24-node yard has 276 possible pairs, so the wizard and tune tables can still fill up. That is now visible,
not silent. Saved tune blobs from before (up to 48 records) load unchanged.

## 4. Smaller cleanups

- `learnThreshold` moved from `field` to the map core (`perim_geom`). `perimeter.cpp` no longer includes
  `field.h`, and `field` re-exports it.
- `engine.h` no longer includes `csi_radio.h` (Arduino, ESP-NOW, esp_wifi). `ApSeen` lives in
  `radio_types.h`.
- The display glide (`dx/dy/mx0/my0/morphMs/hadPos`) moved out of `MapNode` into `MapMorph` (`map_morph.*`).
  - The map reports logical moves through a `MoveFn` observer.
  - `perim_base` owns the instance and ticks it right after `update()`, which is the same clock and place as
    the old `tickMorph`.
  - UI and web get a copy through `perimCopy(map, &disp)`.
  - The golden trace includes the glide positions, and they match frame for frame.
- Helper serial `tx` accepts only 10–200 Hz (the sender's own clamp) and `ping` only 10–100 Hz (the CydCfg
  range). Anything else is rejected with a message and is not saved.
- Zone names (`/api/state`) and the wizard message (`/api/field`) are JSON-escaped (`json_esc.*`).

## Memory (PlatformIO, ESP32)

| Env | RAM before | RAM after | Flash before | Flash after |
|---|---:|---:|---:|---:|
| cyd | 87,920 | 88,600 (+680) | 1,197,037 | 1,199,305 (+2,268) |
| helper | 47,924 | 47,924 (0) | 814,061 | 814,329 (+268) |
| node | 47,572 | 47,572 (0) | 809,609 | 809,865 (+256) |
| cyd-node | 84,896 | 85,568 (+672) | 1,184,801 | 1,187,105 (+2,304) |

Heap on a master CYD (allocated once):
- +536 B: `PerimMap` grows 12,056 → 12,324 B (128 tunes; `MapNode` shrinks 76 → 60 B), and there are two copies.
- +768 B: `ReplayGeom` grows 496 → 752 B, and there are three copies.
- +1,440 B: three 480 B `MapMorph`s.
- A 1 KB scratch buffer is allocated and freed while tunes load.

## Still to do

- Run it on hardware, using `docs/FIELD_TEST.md`.
- Other functions are still above CCN 30 but were outside this round: `ui::touchSetup` 65, `perim::onEspNow` 62,
  `ui::buildHud` 54, `PerimMap::update` 54, `engineSerialCommand` 53.
- `ui.cpp` and `web_field.cpp` still include `perim_node.h`, which pulls in Arduino and ESP-NOW. Only `engine.h`
  was slimmed in this round.
