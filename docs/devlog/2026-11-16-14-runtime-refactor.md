# 14: Runtime handlers and hardware-independent node interface

16 November 2026. CYD-CSI-SENSE / S3NS3M31 by JMSCNC.

Completed the five-function cleanup listed in entry 13. Existing uncommitted setup,
display, and sensing changes were retained. No firmware was flashed for this work.

## Changes

| Function | CCN before this change | CCN after |
|---|---:|---:|
| `ui::touchSetup` | 66 | 18 |
| `perim::onEspNow` | 69 | 13 |
| `ui::buildHud` | 54 | 3 |
| `PerimMap::update` | 54 | 2 |
| `app::engineSerialCommand` | 55 | 9 |

All extracted helpers are CCN 18 or less, below the existing limit of 30.

- Setup touch handlers separate scan and slot modals, mode/channel controls,
  perimeter controls, and classic sensing controls. Hit-target priority is preserved.
- The ESP-NOW callback validates frames before dispatching to one handler per frame
  type. Existing lock boundaries, duplicate checks, relay order, and callbacks are retained.
- HUD construction separates perimeter topology and expected edges from classic
  links and their contact trail.
- Map updates retain the sequence: layout, lost nodes, link scores, learning completion,
  contact selection/position, contact trend, and grid. Scratch storage remains map-owned.
- Serial commands are grouped by settings, layout, placement, display, ranging, and
  grid controls. Parser precedence and the field-command/help fallback are preserved.
- `perim_node.h` no longer includes Arduino or ESP-NOW headers. Its public types and
  signatures need only the existing plain C++ map interface. UI/web callers keep the
  same API. `perim_node.cpp` includes Arduino explicitly; radio SDK types remain in
  the radio implementation/interface. Host audit tests now include `perim_node.h`,
  so an accidental transitive hardware dependency fails the normal host compile.
- Removed ten resolved complexity exemptions, including earlier completed splits.
  Limits for other existing functions were not raised.

## Verification

- All eight host test suites pass, including the 28-scenario layout golden check.
- Dashboard setup JavaScript test passes.
- Additional before/after map characterization matches byte for byte across 48,507
  lines and 28 scenarios: contacts, trips, lost nodes, trails, grid state and layout.
- Six extracted receive-handler bodies match their prior statements after whitespace
  normalization, including lock and relay ordering.
- Include graph: zero header, file, or module cycles.
- Complexity gate passes with zero new functions above CCN 30. Existing warnings in
  other functions are retained rather than hidden by increasing their exemptions.

All four firmware variants (`cyd`, `helper`, `node`, `cyd-node`) built successfully
from an isolated source/dependency snapshot. Shared `.pio/build` output was being
changed by another active chat, so the successful builds used a separate directory
under F:\CodexStorage\Migration\Temp. All 35 refactored functions/helpers and both
edited headers match that snapshot. Later election-stack debugging changes made
by the other chat were retained and are outside this snapshot's validation scope.

## Remaining work

Hardware field testing remains outstanding; follow `docs/FIELD_TEST.md`. Initial
CYD boot/display/touch bring-up was previously confirmed, but sensing and usable
range still require measurements on a real multi-unit kit.
