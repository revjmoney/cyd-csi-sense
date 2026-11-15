# 12 — Field-test tools: arm, walk test, health, calibration wizard, event log

14 November 2026. CYD-CSI-SENSE by JMSCNC.

Jason asked for "all the features we can test in the daylight outside", so this round is about taking a
PERIMETER kit outdoors and checking it piece by piece. **Nothing was flashed or run on hardware.** The new code
builds for all four envs and has PC tests. Every number in the renders and the demo dashboard is simulation /
DEMO data. Results from a real field test will go in a later entry, using
[`docs/FIELD_TEST.md`](../FIELD_TEST.md).

## What's new

- **Arm / disarm / quiet** (FIELD > ARM, dashboard *Field* card, serial `arm` / `disarm` / `quiet`).
  - ARMED: a trip raises a 10 s alarm.
  - QUIET: trips are logged only.
  - DISARMED: nothing is raised, and followers show a calm idle scene (a sleeping critter, a slack wire and
    drifting z's), so it is obvious the system is off.
  - Up to four schedule windows: day mask, start/end (overnight is fine) and a mode. A manual press overrides the
    schedule until the next window edge. Without a valid clock, the schedule is ignored.
- **Walk test.** Every trip flashes the screens and LEDs and gives one short WALK chirp. It is logged as WALK,
  with no alarm and no relay.
- **Daylight test mode** (FIELD > TEST):
  - full screen, backlight forced to 100%
  - big mode readout
  - a bar per link with the 1.0 trip line
  - the last trip in large text
  - WALK / INVERT / CHIRP buttons
  - INVERT is a black-on-white theme for direct sun. It also flips the 1-bit palette on follower CYDs (ink on
    paper).
- **Health.** Nodes now send a small `PT_HEALTH` every 5 s with:
  - uptime
  - supply voltage (when a divider is wired, else 0, shown as n/a)
  - strongest neighbour RSSI
  - neighbour count
  - output pin/kind

  The master shows a table (CYD and web).
  - A node heard earlier and silent for 12 s becomes **NODE LOST**: blinking red on HEALTH, a red X on the HUD,
    and a NODE LOST block in the HUD panel ahead of CLEAR. A dead node never reads as CLEAR. Followers show
    `NODE LOST xN`.
  - A unit loaded from NVS but never heard this boot stays "waiting", not LOST.
- **Per-link tuning.** Each link now has:
  - a sensitivity (0.25–4)
  - a threshold (1–12)
  - a time-to-clear in ms

  `eff = raw × sens / thr`, and a link trips when eff > 1. The tunes are saved in NVS (`perimtune`), so they
  survive a reboot. **Learn empty area** runs a timed quiet window (≥ 5 s) that records each link's peak raw
  score, then sets `thr = peak × sens × 1.3` (clamped to 1–12). Contact and the grid use eff. clearMs defaults to
  0, so an untuned install behaves exactly as before.
- **Calibration wizard.** On the CYD and the web, it steps through every node pair (measured links first, then
  expected pairs):
  1. stand at A (A's screen says STAND HERE)
  2. walk to B (B says WALK TO ME; the walk peak and "tripped" are shown)
  3. at B, enter the tape distance and tap CAL

  CAL saves the tape override for that pair plus one RSSI sample. It then refits the log-distance model
  (least squares, n clamped to 1.6–4.5) and applies it to the range estimates. Untaped sides stay **est. ±**. The
  dashboard also has a tape-override table per pair.
- **Event log.**
  - A 96-entry ring on the master.
  - Each entry holds type, mode, link ids/numbers and strength, with a wall time when there is a clock, else
    uptime.
  - It is shown on FIELD > LOG, in a web table, and as `/api/events.csv`.
  - A 24-frame (12 s, 4 s before the trip) grid-heatmap replay of the last trip or walk event plays on a canvas
    on the dashboard.
- **Outputs.**
  - One GPIO per unit: buzzer, piezo (tone via LEDC) or relay, with optional active-low.
  - Each alert kind has its own pattern: intruder, walk, lost, arm, disarm, quiet, cal, learn, test, back.
  - By default the relay closes only for INTRUDER and TEST.
  - Pins that would fight the CYD's display, touch, SD or backlight, a bare node's LED, the flash pins or the
    input-only pins are refused.
  - Set it on the web (master, or a node over ESP-NOW `PC_OUT`) or over serial (`out 25 buzzer`).
- **Alert critters.** Alongside the stick figure there are now a cat, a raccoon and a ninja, all procedural 1-bit
  and all built from the same wire/post helpers.
  - An alarm plays critter A, the first half of the multilingual words, critter B, the rest of the words, then
    the snap.
  - The critters are picked at random per alarm and never repeat back to back.
  - Every scene change still goes through a transition. The host test checks the worst frame-to-frame change.
- **Boot splash.** The JMSCNC wordmark is cut in by a sweeping tool, then a spinning stock, the tagline typed out
  ("Spin the stock. Read the signal.") and a signal trace. After that comes the existing colour about card. The
  1-bit renderer's sprite is freed afterwards if the colour theme is in use.

## How the master tells everyone

A new `PT_STATE` frame (38 B, the same SipHash tag as everything else) floods from the master once a second, or
right away on a change. It carries:

- the effective mode
- flags: walk, alarm, invert, test, learn, schedule
- the newest alert kind with a sequence number
- the last tripped link and its strength
- the NODE LOST count
- the wizard step and pair

Every unit relays it once (deduped by sequence). Each unit chirps when the alert sequence changes. Follower
screens and bare-node outputs only react to this frame, so a node never raises an alarm on its own say-so. If no
fresh state has arrived for 6 s (an older master, or a bare node elected master), followers fall back to their
old local behaviour.

The protocol version stays 2. Old firmware would still mis-parse the new frame types, so **reflash every unit**.

## Memory

The new map fields made `PerimMap` about 12 KB, and five static copies overflowed DRAM by 11 KB. The fixes:

- the snapshot task now reads the map through a callback under the mutex instead of copying it
- the web copy lives on the heap
- the UI's shape/slot pages share the HUD's copy

Static RAM went *down*: cyd from 108,048 B to 87,920 B. Heap use went up by roughly the same amount. Free heap at
runtime has **not** been measured on a board.

| env | RAM (static) | flash |
|---|---|---|
| cyd | 26.8 % (87,920 B) | 60.9 % (1,197,037 B) |
| cyd-node | 25.9 % (84,896 B) | 60.3 % (1,184,801 B) |
| helper | 14.6 % (47,924 B) | 62.1 % (814,061 B) |
| node | 14.5 % (47,572 B) | 61.8 % (809,609 B) |

## Things a render caught

The first render of the daylight test screen drew seven link bars, and the seventh ran into the "LAST …" line at
y = 186. The firmware now shows six bars. The render is regenerated from the corrected layout.

## Tests

`test/host/test_field.cpp` covers:

- schedule windows, including overnight and Friday-night-into-Saturday
- the manual-override rules
- epoch → New York local time
- chirp timing and pin rules
- the event-log ring and CSV
- the replay pre-roll
- `calFit` on synthetic samples
- learn thresholds
- per-link sens / time-to-clear / learn in a `PerimMap`
- NODE LOST and "waiting"
- health ingest
- `PT_STATE` / `PT_HEALTH` sealing
- the critter picks and transition smoothness

All host tests pass. They use synthetic inputs only.

## Media (renders, not photos)

| | | |
|---|---|---|
| ![arm](../media/cyd-field-arm-render.png) | ![test](../media/cyd-test-mode-render.png) | ![test inverted](../media/cyd-test-mode-invert-render.png) |
| ![health](../media/cyd-field-health-render.png) | ![cal](../media/cyd-field-cal-render.png) | ![log](../media/cyd-field-log-render.png) |
| ![critters](../media/critter-strip-render.png) | ![calm](../media/node-calm-disarmed-render.gif) | ![splash](../media/boot-splash-1bit-render.gif) |

Also:

- `alert-mix-render.gif` (the full mixed alert sequence)
- `critter-cat-render.gif`, `critter-raccoon-render.gif`, `critter-ninja-render.gif`
- `node-walk-test-invert-render.png` (mock)
- `replay-heatmap-demo.gif` (DEMO frames)
- `web-field-demo.png` (dashboard cards with `tools/demo_server.py --field`, DEMO data)

The 1-bit scenes are drawn by the firmware's own `tripwire_anim.cpp` through `tools/render_critters.cpp`. The
colour screens are mock-ups at `ui_field.cpp` coordinates (`tools/render_field.py`).

## Open questions for the field day

- Is 1.3× over the quiet peak the right learn margin outdoors with wind?
- Are 12 s to NODE LOST and a 10 s alarm hold reasonable?
- How far away can the buzzer patterns be heard and told apart?
- Does INVERT actually read better in full sun on the CYD's TN panel?
