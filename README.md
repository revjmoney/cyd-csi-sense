# CYD-CSI-SENSE by JMSCNC

**WiFi CSI presence, motion, breathing and zone sensing on a Cheap Yellow Display plus one helper ESP32.**
*Spin the stock. Read the signal.*

Made by **[JMSCNC](https://jmscnc.com)** (Rev. J. Money / Jason M. Shaner). Copyright (C) 2026 Rev. J. Money / JMSCNC.

**🌐 [jmscnc.com](https://jmscnc.com) · [Patreon](https://www.patreon.com/cw/jmscnc) · [X @stungod](https://x.com/stungod) ·
[YouTube @revjmoney](https://youtube.com/@revjmoney) · [revjmoney.com](https://revjmoney.com) · [GitHub](https://github.com/revjmoney) ·
[☕ Buy me a coffee](https://buymeacoffee.com/revjmoney)**

[![Buy me a coffee](https://cdn.buymeacoffee.com/buttons/v2/default-yellow.png)](https://buymeacoffee.com/revjmoney)

> **⚠ EXPERIMENTAL.** CYD boot, display and touch have passed an initial hardware check; field detection, range, multi-node operation and external alerts still require measured tests. The signal-processing code has host tests and simulations. Expect to tune thresholds.
> See the [first-run checklist](#first-run-test-checklist).

![architecture](docs/media/architecture.png)

## First boot: S3NS3M31 感美

Flash a CYD (`cyd` / `cyd-node`) or a bare ESP32 (`node`, or `helper` with fresh defaults). No local config file is required for camp use. First-boot mode is PERIMETER on channel 1 with shared starter credentials. The first unit becomes control center; a bare ESP32 can serve the same local web controls as a CYD.

- On a CYD, the first-time wizard offers guided setup, Use Defaults, or Later. Reopen it under SETUP > SETUP WIZARD / PASSWORDS.
- On a phone/laptop, join the control unit's `CYD-CSI-xxxx` Wi-Fi with password **csisense**, then open `http://192.168.4.1` (local dashboard, no internet needed). The web wizard has clickable steps and Save & Start.
- Choose camp mesh or solo Wi-Fi, full color or animated 1-bit, and network settings. The control center's display choice is sent to all CYDs.
- All four credentials are editable separately: router Wi-Fi password, phone-hotspot password, dashboard/AP password, and perimeter-group passphrase. Router and hotspot also have SSID fields. Save stores settings on that unit and reboots it. Reconnect after changing its AP password. Configure the same group passphrase on every unit; changes are not broadcast as plaintext credentials.
- FIELD > TEST and the web dashboard provide TEST DISPLAYS (25 seconds, visual only) and TEST ALERTS (visuals plus configured buzzer/relay outputs). Tests are logged as TEST. Discord, email, SMS and app delivery are future integrations; none is connected by these buttons yet.
- Auto uses an end-to-end line for two units. Larger kits keep the control unit at the center and place the other units around it. RSSI positions and dimensions remain estimates.

感美 is a coined brand pairing, offered here as “sense beauty”; S3NS3M31 is the English brand mark. The project attribution remains CYD-CSI-SENSE by JMSCNC.

See [the video references and hardware acceptance criteria](docs/SENSING_REFERENCE.md) for how this firmware relates to the demonstrations.

## What it does

Your router (or a phone hotspot, or the helper itself) is the transmitter. A human body full of water bends and
absorbs the WiFi signal, and the ESP32's **channel state information (CSI)** shows that as changes in the
amplitude and phase of 52 subcarriers on every packet. CYD-CSI-SENSE measures **three links** across the room:

| link | in ROUTER / HOTSPOT mode | in STANDALONE mode |
|---|---|---|
| 0 | AP > CYD (CYD overhears AP frames) | (none) |
| 1 | AP > helper (features sent to the CYD over ESP-NOW) | CYD > helper |
| 2 | helper > CYD (helper's ESP-NOW broadcasts) | helper > CYD |

and turns them into:

- **Presence:** EMPTY / STILL / MOVING, with a motion level and a 30 s empty-room baseline at boot that adapts
  slowly while the room is empty
- **Breathing rate** (6–30 per minute) when someone sits still near a strong link
- **Zone:** "couch", "desk" or "doorway", from fingerprints you record on the touchscreen, classified on the board
  with kNN
- a **HUD tab** (black / orange / grey / red, animated): every unit and link on a map, links lighting up
  amber to red when disturbed, and a **CONTACT** marker with a trail
- **PERIMETER MODE:** any number of battery ESP32 nodes (bare boards or extra CYDs) that auto-join, number
  themselves, elect a master, measure every link between them and relay per-link motion scores to the master's
  shape map — triangle, square, circle or octagon (see below)
- a live **CSI waterfall**, a **touch UI** on the CYD, and a **web dashboard** at `http://cyd-csi.local`
- **serial CSV** for offline work, with a Python tool to log, plot and test zone training

### Why two cheap ESP32s can do this without a shared clock

Each board's radio starts with a random phase, and the two crystals drift apart, so raw phase is garbage between
boards. CYD-CSI-SENSE never uses it. It uses:

- **amplitude divided by the packet's mean**, which removes AGC gain jumps
- **adjacent-subcarrier conjugate products** `H[k+1]·conj(H[k])`, de-sloped by their circular mean, which
  cancels the random common phase and the timing-offset slope

Details and the bugs found on the way are in [docs/devlog](docs/devlog/).

![simulated phase cancel](docs/media/sim-phase-cancel.png)
*Simulated: 25 packets with random phase, timing slope and gain. Raw phase (left) is noise; both features
(middle, right) land on one curve.*

## Hardware

- **CYD:** ESP32-2432S028R "Cheap Yellow Display" (ILI9341 or ST7789 320x240, XPT2046 touch). The receiver,
  brain and screen.
- **Helper:** any plain ESP32 dev board (ESP32-WROOM-32 DevKit), here on a screw-terminal breakout board. The
  transmitter and second receiver.
- USB power for both (a phone charger is fine). No wiring between them: they talk over ESP-NOW.

### Bill of materials

| qty | part | for | notes |
|---|---|---|---|
| 1 | ESP32-2432S028R "Cheap Yellow Display" (CYD) | receiver, screen, base station | ILI9341 or ST7789 version both work |
| 1 | ESP32 dev board (ESP32-WROOM-32 DevKit, 30/38-pin) | helper | any plain ESP32; not S2/S3/C3 (different CSI API, untested) |
| 1 | screw-terminal breakout for the dev board | helper | optional, makes mounting easy |
| 2 | USB cable + 5 V USB charger or power bank | power | a 1 A phone charger is plenty |
| – | double-sided tape / screws | rigid mounting at chest height | a board that wobbles reads as motion |
| | **PERIMETER MODE, per node** | | |
| 1 | ESP32 dev board; for range: **ESP32-WROOM-32U / -DA** with an external antenna | node | any count, 3+ to make a ring |
| 1 | 2.4 GHz dipole (2–5 dBi) + u.FL-to-SMA pigtail | node range | only for the -32U boards; recommended for longer links (range not yet measured with this project, see checklist step 26) |
| 1 | USB power bank, or 18650 cell + holder + TP4056-type charger/protection board | battery | about a day per 3000 mAh (not measured) |
| 2 | 100 kΩ resistors | battery voltage divider into GPIO35 | optional, enables the voltage readout |
| 1 | small weatherproof box | outdoor nodes | keep metal away from the antenna |

### Wiring

Nothing to wire beyond USB power. Optional: an LED on the helper's GPIO 2 (most dev boards already have one)
blinks with ESP-NOW traffic. Keep both boards' PCB antennas clear of metal, cables and the terminal-block screws.

## Field modes

| | ROUTER (default) | HOTSPOT | STANDALONE | PERIMETER |
|---|---|---|---|---|
| transmitter | your home router | a phone hotspot | the helper (soft-AP + ESP-NOW) | every unit (5 beacons/s each) |
| helper | joins the router, pings it ~100/s | joins the hotspot, pings it 50–100/s so it never dozes | runs its own soft-AP on a fixed channel | becomes a perimeter node (or flash the `node` env) |
| CYD | listens on the router channel (joins too if it has the password, for the dashboard) | joins and pings the hotspot too if it has the password | answers with ESP-NOW at 50/s (CYD > helper link) and serves the dashboard on its own soft-AP | base station: a node itself, plus the map, HUD and dashboard soft-AP |
| baseline | saved per router | saved per hotspot, with a **drift warning** if the phone moved | saved per helper | adaptive, per link, on every unit |
| outside WiFi | yes | phone only | **none** | **none** |

Pick the mode in `include/csi_config.h` (`CFG_FIELD_MODE`) or on the CYD under **SETUP > MODE > APPLY**, or on
the dashboard. The helper follows the CYD's choice over ESP-NOW and reboots into it.

## PERIMETER MODE

Ring a camp, a yard or a driveway with cheap battery ESP32s and watch the link lines on the CYD.

![PERIMETER simulation](docs/media/sim-perimeter-map.png)
*SIMULATED: 8 nodes on a 15 m ring, the CYD base inside it, one walker crossing, one stranger's unit with another
group key. Synthetic radio and CSI model: not measured data.*

**Protocol compatibility:** wire protocol v3 floods election identities and join/control messages across the mesh. Upgrade every unit in a kit together; v2 firmware cannot join a v3 group.

**How it works**

- **Units:** the CYD (base) plus any number of plain ESP32s running the `helper` firmware in PERIMETER mode, or
  the `node` env (same code, locked to PERIMETER). Battery-powered nodes are fine.
- **Auto-join:** every unit broadcasts a 26-byte ESP-NOW beacon on `CFG_PERIM_CHANNEL` a few times a second
  (`CFG_PERIM_BEACON_HZ`, default 5). Its ID comes from its MAC (last two bytes, shown in hex). Anyone who hears a
  valid beacon adds the sender to a neighbour table: no pairing, no setup. Units drop out after 10 s of silence.
- **Group key:** beacons and summaries carry a group ID and a SipHash-2-4 tag keyed from `CFG_PERIM_GROUP`, so
  other people's units, or a second group of your own, are ignored. It authenticates; it does **not** encrypt,
  and someone recording your frames could replay them. **Change the passphrase** and flash the same one everywhere.
- **Per-link scores:** every beacon is also a CSI probe. Each unit scores each neighbour link against that link's
  own adaptive baseline (20 s calibration after a neighbour appears, then slow tracking while quiet; a link that
  stays hot for minutes slowly re-learns). 1.0 = threshold (`CFG_PERIM_K`). **Scores travel, not raw CSI.**
- **Mesh relay:** twice a second each unit sends a summary (≤76 bytes: peer ID, score and RSSI per link, battery,
  hops). Summaries flood toward the base hop by hop with a TTL of 8 and (origin, sequence) de-duplication. Only
  units closer to the base than the copy's sender re-broadcast it (gradient flooding), which cut relay traffic
  about 6x in the simulation and still delivered 93% of summaries over up to 3 hops.
- **Base map:** the CYD collects every link, colours it by score, and estimates a **contact** from the disturbed
  link lines: where two disturbed links cross, the weighted crossing point; otherwise the weighted centre of the
  disturbed links. A trail and arrow show the direction of travel; "-> BASE / AWAY" is that trail measured
  against the base's spot on the map.
- **Layout shapes:** the default on a new install is **Auto**, which picks a polygon from the live node
  count (excluding the centered control node): 2 a line, 3 a triangle, 4 a square, 5 a pentagon, 6 a hexagon, 7 a heptagon,
  8 an octagon, more than 8 a circle. The map morphs when nodes join or leave. You can still pick an
  explicit shape on **SETUP > SHAPE**, on the dashboard, or with the `shape` serial command (saved on the
  CYD). Explicit triangle / square / circle / octagon still park the base in the middle unless you give it
  a slot, so older layouts stay put. With two units, Auto places them at the ends of a line. With three or more, Auto keeps the control node at the camp center and places the other units on perimeter vertices.
- **Tripwires:** every pair of units that hear each other is a tripwire — the outer edges and the interior
  chords / centre-lines. The HUD and dashboard draw all of those links.
- **Auto-arrange:** unlocked nodes are placed in nearest-neighbour ring order from the pairwise RSSI graph
  (falling back to MAC / id order), Metre estimates use a least-squares / MDS fit while the display keeps the control node centered. Positions
  are **approximate**. Manual slots and freeform taps override Auto and are saved in NVS. **AUTO** (was RING)
  clears manual spots and re-runs auto-arrange. Auto waits only until two live units are up.
- **Manual placement:** assign a node, by its node number, wire id or MAC, to a shape slot — **SETUP > SLOTS**,
  the dashboard slot list, or `slot <idhex> N` / `slotmac aa:bb:cc:dd:ee:ff N`. Or use **HUD > PLACE** and tap
  the map for a freeform x,y. Manual assignments override auto-arrange and are saved in NVS. No GPS.
- **Ranging and dimensions:** RSSI is turned into a distance with a log-distance model (`d = d0 · 10^((rssi0-rssi)/(10 n))`,
  default n = 2.5, a generic indoor guess, not a measurement of this project). Run **CAL** at a known tape
  distance (`cal <m> <rssi>` or the dashboard) or enter a per-link tape override (`tape <a> <b> <m>`).
  Figures are labelled **est. ±** (or **uncal. est. ±** before CAL). The master map shows side lengths,
  perimeter and shoelace area, with an **m / ft** toggle. Layout bearing is **relative to node 1**, not a
  sensing direction. A per-node orientation offset (`orient <deg>`) is subtracted only on that node's
  bearing page.
- **Grid mode:** the enclosed area can be split into a square grid (adjustable cell count) or pie / wedge
  sectors from the centroid (adjustable wedges, optional rings). Each cell is scored from the tripped
  links that cross it, weighted by the link's motion level and the inverse of how many cells the link
  crosses; intersections boost. Cells show **idle**, **MOVEMENT** (bright / blinking) or **OCCUPIED**
  (steady presence with low motion, using the existing mid-band score as a stand-in for the
  presence / breathing metric). Scores decay over a few seconds. The grid is **approximate**; resolution
  depends on link density. Toggle **links / grid / both** on the HUD, dashboard, or `view` serial command.
- **Node numbers and master:** each unit gives itself a stable number (node 1, 2, 3, …) the first time it
  joins, saved in NVS. The first node to boot becomes the **master** (lowest join time; ties broken by MAC).
  If the master disappears the remaining units elect a new one the same way; when the original comes back it
  reclaims the role. The master is the map sink and, if it is a CYD, runs the HUD and `cyd-csi.local`. A
  follower CYD (flash `cyd-node`, or a second `cyd` in PERIMETER) shows a node screen in the control center's selected color or 1-bit style, cycling its number, neighbour distances
  (est. ±) and layout bearings (relative to node 1, not sensing) with the same transitions.
  Bare nodes print those figures on serial `status`. When a tripwire trips, a stick
  figure walks in, its shin catches a taut string between two posts, the string bows and vibrates with the
  leg, and the figure stumbles. Then each alert word blinks in and out with a varied transition (CRT, blinds,
  pixel, glitch, wipe, iris — never a hard cut), including **TRIPPED / INTRUDER / ALERT!!!** (English),
  **ALARM!!! / ACHTUNG! / EINDRINGLING!** (German, the last wrapped to two lines), **ALERTA!!! / ¡INTRUSO!
  / ACTIVO** (Spanish), **EL WARNO**, and **DE LA ALARMO NO QUIETO!** (wrapped to two lines). The switch between the figure and the text also uses a transition. The string then snaps back
  and the loop repeats. The same sequence plays on the master's 1-bit theme for an armed alarm or a walk-test trip.
  A display-off command still blanks the panel.
- **Node displays:** from the **master** CYD, **SETUP > SCREENS ON/OFF** (or the dashboard, or
  `display all on|off`) broadcasts a display-on/off command over ESP-NOW, saved on each node. Per-node toggles
  are on the dashboard slot list and `display <idhex> 0|1`.
- **Kit theme:** **SETUP > THEME** or the dashboard selects full color or 1-bit for all CYDs.
  Normal screens keep the original layout and information; monochrome uses fixed stipple for dim details.
  The choice is saved in NVS and followers adopt the control center's selection.
- **Battery:** set `CFG_NODE_VBAT_PIN` (an ADC pin with a divider, e.g. GPIO35 + 2×100 kΩ, `CFG_NODE_VBAT_DIVIDER
  2.0`) and each node's voltage shows on the HUD (red under 3.4 V) and dashboard.
- **Low power:** `CFG_PERIM_LOW_POWER 1` drops the CPU to 80 MHz, beacons to 2/s and summaries to 1/s, and turns
  the LED off. The radio must stay on to hear neighbours, so the saving is modest: an ESP32 with its radio
  listening draws on the order of 100 mA, a bit less at 80 MHz (not yet measured on these boards). Think about a
  day per 3000 mAh 18650, not a week.

**What it can and can't do (honest)**

- Detection happens **along link lines**, roughly **1–2 m either side** of the line between two units. Spots no
  link crosses are blind: in the simulation the walker was flagged 77% of the time inside the ring, and the
  estimate was off by about 5 m on average, because a 15 m ring has big gaps between links. More nodes, or
  nodes across the middle, close the gaps.
- **Link range depends on antennas, and hasn't been measured with this project yet.** External-antenna boards
  (ESP32-WROOM-32U / -DA with a 2–5 dBi dipole), mounted up high with a clear line of sight, are recommended for
  longer links. ESP-NOW is commonly reported to reach tens of meters or more in the open, but this hasn't been
  measured with this project yet. PCB-antenna boards are expected to do less, especially through walls and bodies.
  See checklist step 30 for range testing. The CYD's PCB antenna is the weakest link: nodes it can't hear relay
  through the others.
- The contact marker is still a **guess from link geometry** (crossings / midpoints of disturbed links), not
  a tracked position. RSSI ranging and the grid are **estimates**, labelled as such; they are not a tape
  unless you entered a tape override, and layout bearing is not a sensing direction. The map is only as good
  as your placement, calibration and how many links actually hear each other.
- Wind in bushes, animals and cars on a road all move the signal. The adaptive baseline absorbs slow changes; it
  can't tell a deer from a person.
- Everything is on one channel. Busy 2.4 GHz neighbours raise the noise floor and cost packets.

**Setup:** flash the CYD (`cyd`, or `cyd-node` to lock it to PERIMETER) and the nodes (`node`, or `helper`
set to mode 3, or more CYDs with `cyd-node`) with the same `CFG_PERIM_GROUP` / `CFG_PERIM_CHANNEL`. On a CYD,
**SETUP > MODE PERIMETER > APPLY**. The first unit up becomes master and takes node 1; the others number in
join order. Pick a shape, wait until the HUD no longer says waiting for nodes, leave the area quiet ~25 s so
each link can calibrate, then walk it. Node serial `status` prints MASTER/follower, node number, id, hops,
neighbours, every link score, and estimated distance / bearing when a layout is available.

## Field-test tools (PERIMETER, master CYD)

Built for checking a kit outdoors in daylight. Step-by-step list: [`docs/FIELD_TEST.md`](docs/FIELD_TEST.md).
**Not run on hardware yet**; screenshots below are renders with DEMO values.

- **FIELD tab** on the master CYD (ARM / TEST / HEALTH / CAL / LOG) and matching dashboard cards.
- **Arm / disarm / quiet** with up to 4 schedule windows (needs a clock; the dashboard sends the browser's time
  because the PERIMETER soft-AP has no internet). Disarmed followers show a calm idle animation.
- **Walk test**: every trip flashes screens and LEDs and chirps once, logged as WALK, no alarm, no relay.
- **Daylight test mode**: full screen, backlight 100 %, big readouts, a bar per link, INVERT (black on white,
  also on follower 1-bit screens).
- **Health**: supply voltage (n/a without a divider), RSSI (est.), last seen, uptime per node; **NODE LOST** after
  12 s of silence, so a dead node never shows as CLEAR.
- **Per-link tuning**: sensitivity, threshold and time-to-clear per link, saved in NVS; **learn empty area**
  sets thresholds from a quiet window.
- **Calibration wizard** per node pair (stand at A, walk to B, tape + CAL), refits the range model; untaped
  distances stay **est. ±**.
- **Event log**: 96 events, web table, CSV download, 12 s grid-heatmap replay of the last trip.
- **Outputs**: one buzzer / piezo / relay GPIO per unit (master or bare node), a chirp pattern per alert kind.
- **Alerts**: the stick figure is joined by a cat, a raccoon and a ninja, picked at random and alternating with
  the multilingual alert words. Boot splash with **S3NS3M31 / 感美**, retaining the JMSCNC attribution.

A bare ESP32 can also become the control center and provide the web controls, arm state, log and outputs.
Reflash every unit: the new frames are not understood by older firmware. Serial on the
master: `arm | disarm | quiet | walk on|off | testmode on|off | invert on|off | learn <s> | tune <a> <b> <sens>
<thr> <clearms> | out <pin> <kind> [low] | outnode <id> <pin> <kind> | chirp <kind> | events | wiz ...`. On a bare
node: `out <pin> <buzzer|piezo|relay> [low] | chirp <kind> | vbat <pin> <divider>`.

| | | |
|---|---|---|
| ![arm](docs/media/cyd-field-arm-render.png) | ![test](docs/media/cyd-test-mode-render.png) | ![test inverted](docs/media/cyd-test-mode-invert-render.png) |
| ![health](docs/media/cyd-field-health-render.png) | ![cal](docs/media/cyd-field-cal-render.png) | ![log](docs/media/cyd-field-log-render.png) |
| ![critters](docs/media/critter-strip-render.png) | ![calm](docs/media/node-calm-disarmed-render.gif) | ![splash](docs/media/boot-splash-1bit-render.gif) |

*Renders, not photos. Colour screens: mock-ups at `ui_field.cpp` coordinates with DEMO values. 1-bit scenes:
drawn by the firmware's own `tripwire_anim.cpp`. Dashboard cards with DEMO data:
[web-field-demo.png](docs/media/web-field-demo.png).*

## Build and flash

1. Install [PlatformIO](https://platformio.org/install) (`pip install platformio`).
2. `cp include/csi_config.example.h include/csi_config.h` and edit it: the mode, your router's **fixed** channel,
   and the WiFi/hotspot passwords if you want pings and the dashboard. `csi_config.h` is gitignored: never commit it.
3. Build all: `pio run` (envs `cyd`, `helper`, `node` and `cyd-node`).
4. Flash:
   - CYD (master or follower): `pio run -e cyd -t upload --upload-port <CYD port>`
   - CYD locked to PERIMETER: `pio run -e cyd-node -t upload --upload-port <CYD port>`
   - helper: `pio run -e helper -t upload --upload-port <helper port>`
   - bare perimeter nodes: `pio run -e node -t upload --upload-port <node port>` (one per board)
5. Monitor: `pio device monitor -e cyd` (921600 baud).

Toolchain: PlatformIO `espressif32@6.9.0`, Arduino-ESP32 2.0.17 (ESP-IDF 4.4.7), whose prebuilt WiFi library ships
with `CONFIG_ESP32_WIFI_CSI_ENABLED=y`, plus LovyanGFX 1.3.0. Build sizes as of the field-test tools (devlog 12):

| env | RAM (static) | flash |
|---|---|---|
| cyd | 26.8 % (87,920 B) | 60.9 % (1,197,037 B) of a 1.9 MB app partition (`min_spiffs`, LittleFS for zones) |
| cyd-node | 25.9 % (84,896 B) | 60.3 % (1,184,801 B) of a 1.9 MB app partition (`min_spiffs`) |
| helper | 14.6 % (47,924 B) | 62.1 % (814,061 B) |
| node | 14.5 % (47,572 B) | 61.8 % (809,609 B) |

Static RAM on the CYD went down from 108,048 B because the 12 KB perimeter map copies moved to the heap; heap
use went up by about the same. Runtime heap depends on mode, networking and the open screen;
use serial `diagnostics` to inspect free heap and the largest allocatable block.

The [runtime controller](docs/RUNTIME_CONTROLLER.md) coordinates application workers, service time and large allocations.
HUD and WAVE retain one shared 20,004-byte guarded buffer. WAVE stores 52×98 samples and expands them to the
original 260×196 image, so switching tabs does not repeatedly allocate large sprites. Link trackers run outside
PERIMETER; the zone model loads only for saved zones or when adding a zone. Graphics share a fixed four-row
RGB transfer buffer, without an additional full-screen canvas. Monochrome preserves the original layouts
with fixed stipple. Boot uses braided waveforms, expanding radio pulses and S3NS3M31 / 感美 branding;
these are decorative animation, not measured RF data.

PC unit tests for the DSP, perimeter code, ranging / MDS / grid geometry and the 1-bit tripwire sequence (no board needed): `test/host/run.sh`.
It also builds the simulators (`sim_log`, `sim_perimeter`) and the tripwire frame renderer.

## Placement tips (they matter more than the code)

- **Lock your router to one channel** (1, 6 or 11, 20 MHz) in its WiFi settings. "Auto" makes it hop, and every
  link goes dark until the CYD finds it again.
- **Chest height** (about 1–1.3 m) for both boards. People are tallest there, sitting or standing.
- **Rigid mounts.** A board that wobbles on a cable reads as motion. Tape or screw them down; don't let them
  dangle.
- **Across the room:** put the router, the CYD and the helper so their three lines cross the area you care about
  (couch, desk, doorway). A person on a line between two radios disturbs it most.
- Start at **2–6 m to calibrate**, then spread out and use the **link health meter** (RSSI, received-packet rate, last seen and loss) to find your maximum usable distance. Range depends on antennas, placement and the environment; measure communication reach and repeatable crossing detection separately.
- **Calibrate empty:** the first 30 s after boot (or REBASELINE) must be an empty, still room. Fans, curtains
  in a draft and pets count as movement.
- **Hotspot mode:** park the phone somewhere it won't be picked up. If it moves, you'll get the drift warning.
  Rebaseline.
- Avoid metal shelves and microwaves right next to a board.
- **Field / CONTACT use:** put the helper a few metres away, out in the direction you're watching (a doorway, a
  path, the far side of a camp). The CYD-helper link line is the most sensitive "tripwire", so aim it across
  where someone would walk in.

## Device theme

The CYD and the dashboard use Jason's device theme: **pure black** background, **orange (#FF8C00) frames**, **light
grey (#C8C8C8) text**, **red (#FF2020)** for alerts, highlights and lock state. Signal plots (waterfall, meters,
links, motion trace) use an **orange-to-red ramp that stays grey when quiet**. The waterfall greys show the steady
amplitude, and orange to red marks subcarriers moving away from their own running mean. Animations: a scanline sweep at
boot and on the about screen, a reticle that closes in and **locks** on a contact (ACQUIRING, then a blinking
LOCK), the blinking red CONTACT bar, scrolling tapes under the meters, and marching dots on hot links. The UI is
capped at **25 fps** and runs at the lowest task priority, below the CSI pipeline. (Marketing images in
`docs/media/*-sim-*` and diagrams keep the BRAND.md style.)

| | | |
|---|---|---|
| ![boot](docs/media/cyd-splash-render.png) | ![scan](docs/media/cyd-boot-scan-render.png) | ![wave](docs/media/cyd-wave-render.png) |
| ![motion](docs/media/cyd-motion-render.png) | ![contact](docs/media/cyd-contact-render.png) | ![zones](docs/media/cyd-zones-render.png) |
| ![setup](docs/media/cyd-setup-render.png) | ![hud](docs/media/cyd-hud-classic-render.png) | ![perimeter](docs/media/cyd-hud-perimeter-render.png) |
| ![triangle](docs/media/cyd-hud-triangle-render.png) | ![square](docs/media/cyd-hud-square-render.png) | ![circle](docs/media/cyd-hud-circle-render.png) |
| ![octagon](docs/media/cyd-hud-octagon-render.png) | ![retro](docs/media/cyd-hud-retro-render.png) | ![setup perim](docs/media/cyd-setup-perim-render.png) |
| ![node idle](docs/media/cyd-node-idle-render.png) | ![node alert](docs/media/cyd-node-alert-render.png) | ![stickman](docs/media/tripwire-stickman-render.png) |
| ![dims](docs/media/cyd-hud-dims-render.png) | ![range](docs/media/cyd-node-range-render.png) | ![morph](docs/media/cyd-auto-morph-render.gif) |
| ![grid sq](docs/media/cyd-hud-grid-square-render.png) | ![grid pie](docs/media/cyd-hud-grid-pie-render.png) | |

*All layout RENDERS with DEMO values (the original perimeter HUD shows the SIMULATED ring), not photos.
Animations are shown as one frame; the node screens, the Auto-shape morph and the tripwire stickman also have GIFs
(and the stickman an upscaled MP4 and frame strips) in `docs/media/`. Auto-arrange positions, RSSI ranges and grid
cells are approximate; figures in these images are DEMO values, labelled est. ± where they show a range.* Dashboard: ![dashboard](docs/media/web-dashboard-demo.png)

## Solo control center

A lone CYD in ROUTER mode with no configured AP passively surveys nearby Wi-Fi and tries CSI sensing from the strongest AP. Use SETUP > SCAN to choose an AP you are authorized to monitor. No password or helper is required for passive frames, but detection needs enough compatible traffic; an idle AP may be too sparse for breathing. WAVE and MOTION show the actual data. SETUP provides the Wi-Fi survey and settings, and serial startup reports the AP survey, channel, dashboard address and free heap. A lone perimeter master offers SOLO WIFI on the HUD to reboot into this mode; select PERIMETER again when adding camp nodes.

## Using it

- **Boot:** the S3NS3M31 / 感美 splash, setup offer, then HUD. NO SIGNAL means there are no fresh CSI samples. Calibration starts after samples arrive; keep the area still for its 30 s baseline. A missing stream is not reported as an empty monitored area.
- **HUD:** the tactical view, in every mode. Units are dots (the CYD is the amber square, the router a triangle),
  links are lines: grey when quiet, amber, orange, then red as their score climbs, with dots marching along a
  disturbed link. A red corner-bracket target pings at the **contact estimate**, with a fading trail and an arrow
  for direction of travel; the side panel shows CONTACT / CLEAR, the trend and the strength. In PERIMETER, PLACE / AUTO arrange the map (Auto by live count, or an explicit polygon; auto positions are
  approximate). The side panel shows estimated area and perimeter, with m/ft and links/grid/both toggles.
  Each node shows its number and battery. The contact marker is still link geometry; RSSI ranges are est. ±
  and layout bearing is relative to node 1, not sensing. The grid is approximate and depends on link density.

  ![HUD perimeter render](docs/media/cyd-hud-perimeter-render.png)
  *HUD in PERIMETER: RENDER of the SIMULATED ring, not a photo.* Router mode:
  [render](docs/media/cyd-hud-classic-render.png) (DEMO values).
- **WAVE:** live amplitude waterfall (52 subcarriers, newest at the top). Tap to cycle links. A healthy link shows
  steady stripes that ripple when someone moves.
- **MOTION:** the state, a motion meter (the white mark is the threshold), per-link motion and static-change
  bars, breathing, and the zone.
- **CONTACT HUD:** when the disturbance rises above the empty-room baseline on any link, a red **CONTACT** bar
  appears under the tabs on every screen, and MOTION draws a red target box with the busiest link outlined. Next
  to it: **CLOSING** (signal disturbance getting stronger over the last ~4 s), **OPENING** (getting weaker) or
  nothing (steady), plus `x2.4` = disturbance relative to the threshold. This is **signal strength, not
  distance**: someone walking along the link line or waving their arms up close also reads CLOSING. The link
  label (AP>CYD, AP>HLP, HLP>CYD) is a rough "which side" hint, not a bearing. CONTACT holds 5 s after the
  disturbance drops, and it stays on while someone is sitting still in the room (that is still a change from
  the empty baseline). The dashboard shows the same banner.

  ![CONTACT HUD render](docs/media/cyd-contact-render.png)
  *Layout render with demo values, not a photo.*
- **ZONES:** **+ZONE**, pick a name, then tap where it is on the map. Select it, then **REC**, go stand or sit
  there: 3 s countdown, then about 20 s of fingerprints. Repeat for each zone (2 or more). The current zone
  lights up red on the map (with a pulsing target), and only while someone is present.
- **SETUP:** mode, channel, `k MOVE` and `k STILL` sensitivity (lower = more sensitive), **SCAN** to pick your
  AP from heard beacons, REBASELINE, CSV mode, ABOUT. In PERIMETER: **SHAPE**, **THEME** (colour or 1-bit retro),
  **SCREENS** (node displays on/off) and **SLOTS** (manual slot assignment). Mode and channel changes need
  **APPLY** (both boards reboot).
- **FIELD** (PERIMETER, master CYD): ARM / TEST / HEALTH / CAL / LOG pages, see
  [Field-test tools](#field-test-tools-perimeter-master-cyd).
- **Dashboard:** `http://cyd-csi.local` (or the IP on the serial log) when the CYD joined your WiFi or hotspot.
  Otherwise join the CYD's own `CYD-CSI-xxxx` soft-AP (password = `CFG_STANDALONE_AP_PASS`) and open
  `http://192.168.4.1`.

### Serial and offline analysis

On the touch **SETUP** screen, the bottom-right **THEME: COLOR / THEME: 1-BIT** button switches and saves the display style immediately in every mode. In camp mode, the control center sets the kit style.

The USB serial console uses **921600 baud**. Select the intended unit with `pio device list` and verify its boot banner before flashing; Windows port numbers can change. The `diagnostics` command reports mode, master/node status, heap, CSI count/drops, setup state and display style without passwords. `resources` reports allocation ownership, task stack headroom and service overruns; `uitest` checks 100 HUD/WAVE buffer swaps. `displaytest` runs the visual test; `alerttest` also operates configured outputs.

The CYD prints (921600 baud):

```
F,ms,link,rssi,rate,motion,dev,b0..b12,p0..p12,label   # 10 Hz per link (csv 1)
S,ms,state,level,bpm,zone,conf,drift,contact,trend,strength,link   # 1 Hz
CSI_DATA,...,"[imag,real,...]"                          # raw, esp-csi layout (csv 2)
```

Commands: `csv 0|1|2`, `label couch` / `label` (tag rows for training), `rebaseline`, `mode 0|1|2|3`,
`chan <n>`, `factory`, `shape triangle|square|circle|octagon`, `circlen N`, `slot <idhex> N`,
`unslot <idhex>`, `slotmac aa:bb:cc:dd:ee:ff N`, `auto`, `theme color|retro`, `display all on|off`,
`display <idhex> 0|1`. The helper takes `status`, `mode`, `tx <hz>`, `ping <hz>`, `chan`, `csv on|off`.

```
pip install -r tools/requirements.txt
python tools/csi_tool.py log /dev/ttyUSB0 -o room.log -s 300   # record
python tools/csi_tool.py plot room.log -o room.png              # links, motion, state, breathing
python tools/csi_tool.py raw raw.log -o raw.png                 # waterfall from csv 2
python tools/csi_tool.py train room.log                         # offline zone accuracy (kNN vs centroid)
```

## Honest limits

**S3NS3M31 detects crossings/motion; it does not identify or classify people, animals, or objects.** Optional trained zone labels describe locations, not identities or object types. Warning words such as INTRUDER are alert labels, not classification results.

- **Zone-level, not centimetres.** Expect "couch / desk / doorway" after training, not X/Y tracking. Rearranging
  furniture, opening doors or moving a board invalidates fingerprints; record them again.
- **Beacons only are about 10/s.** Without pings (no WiFi password), the router link is fine for presence but too
  thin for breathing. Breathing needs a stream of about 15 packets a second or more.
- **Breathing** only works sitting or lying still, near a link line, after about 26 s of no movement, and it can
  miss. It is not a medical device.
- **CONTACT has no range and no bearing.** Coverage is roughly the area around the CYD-helper link (and the
  router links, if any): a few metres either side of the line, and it varies a lot with antennas, walls and
  placement. CLOSING/OPENING is the slope of disturbance strength, which usually rises as someone approaches
  the link but can also rise for other reasons. True direction finding would need 2-3 helpers placed around
  you and comparing which links light up, or phase-coherent arrays (a future idea, not built).
- **One person.** Two people in the room mix their signatures.
- **ESP32 CSI** comes from cheap radios with AGC. Gain jumps are normalised out, but a nearby microwave, Bluetooth
  speaker or a busy neighbour on the same channel adds noise.
- **PERIMETER sees link lines, not areas:** roughly 1–2 m either side of each link, no distance or bearing
  beyond the link geometry, range set by antennas. Details in [PERIMETER MODE](#perimeter-mode).
- **Not tested on hardware yet** (see below). Thresholds are educated guesses until a bench test.

## Privacy note

This is for **your own home**. Radio sensing can tell when someone is in a room. Only use it where you live or
have permission, tell the people who live with you, and don't aim it at neighbours. Everything stays on the
devices: the CYD stores fingerprints in its own flash, serves the dashboard only on your local network, and
sends nothing to any cloud.

## First-run test checklist

Before you start: router on a fixed channel, `include/csi_config.h` filled in, both boards on USB.

**Helper**
1. [ ] `pio run -e helper -t upload`, then open the monitor. You should see the JMSCNC banner and a
   `[helper] ... mode=ROUTER ch=<n> joined=1 ping=1` status line every 10 s.
2. [ ] `rx-link` packets/s in the status line is about the ping rate (about 100). If it's 0, check the
   password and the channel.
3. [ ] The GPIO 2 LED blinks.

**CYD**
4. [ ] `pio run -e cyd -t upload`. Splash, then MOTION showing CALIBRATING. Note the `# heap free` line on serial
   (report it; we want more than 40 KB).
5. [ ] The status line under the tabs shows `HLP ok` within a few seconds.
6. [ ] SETUP: AP is "set". If not, SCAN and tap your router (the CYD reboots).
7. [ ] WAVE: all three links show a rate (MOTION screen: AP>CYD, AP>HLP and HLP>CYD about 100/s each with pings).
   Tap the waterfall to check each link. Walk through the room and watch the stripes ripple.
8. [ ] Touch: the tabs and buttons hit where you tap (if not, report it: the touch calibration comes from the
   Cell Pet board).

**Sensing**
9. [ ] Leave the room for 30 s, then come back: EMPTY, then MOVING.
10. [ ] Sit still for 30 s: STILL, and with luck a breathing number. Record which link it used.
11. [ ] Leave: back to EMPTY within about 10 s.
12. [ ] ZONES: add COUCH and DESK, REC each, then sit in each and check the map.
13. [ ] Dashboard at `http://cyd-csi.local` loads and updates.
14. [ ] `csv 1`, then `python tools/csi_tool.py log <port> -s 120 -o first.log` and
    `python tools/csi_tool.py plot first.log`. Send the plot back.

**Modes**
15. [ ] HOTSPOT: set the hotspot SSID and password, SETUP > MODE HOTSPOT > APPLY. Both reboot and join the
    phone. Move the phone after calibrating: the drift banner should show.
16. [ ] STANDALONE: SETUP > MODE STANDALONE > APPLY. HLP>CYD and CYD>HLP both alive, no router involved.

**CONTACT**
17. [ ] Calibrate empty with the helper ~3-4 m away. Walk toward the CYD-helper line: the red CONTACT bar shows,
    the busiest link is outlined, and **CLOSING** shows while you approach. Walk away: **OPENING**, then the bar
    clears about 5 s after you're out of range. Note roughly how far from the line it first triggered (report
    it; it depends on your antennas and placement).

**PERIMETER** (needs 3+ extra ESP32s; any count works)
18. [ ] Same `CFG_PERIM_GROUP` and `CFG_PERIM_CHANNEL` in `csi_config.h`; flash `pio run -e node -t upload` on each
    node. Node serial: `[node] ... id=XXXX group=... nbrs=0`, LED blinking fast (alone).
19. [ ] CYD: SETUP > MODE PERIMETER > APPLY. Serial shows `PERIMETER base id ... group ...` (the group must match the
    nodes'). HUD shows the CYD square; nodes pop in within a few seconds of power-up (LED slows to one blink / 2 s).
20. [ ] Node `status`: each link goes from `(calibrating)` to a score around 0.3–0.9 after ~25 s of quiet.
21. [ ] Walk between two nodes: that link turns orange/red, CONTACT pops, the marker sits on that line.
    Walk across two crossing links: the marker should jump to the crossing.
22. [ ] Carry one node out of the CYD's range (but in range of another node): it stays on the map, `hops` 2+.
23. [ ] Flash one node with a different `CFG_PERIM_GROUP`: it never appears, and the others' `rejected` count rises.
24. [ ] PLACE or SLOTS: assign each node to a shape slot (or a freeform spot); reboot the master CYD; the
    assignment is still there. AUTO restores auto-arrange (positions are approximate).
25. [ ] SHAPE: switch triangle / square / circle / octagon; the map and expected tripwires change. With too few
    nodes the HUD shows waiting for nodes x/N.
26. [ ] Numbers: the first unit up is node 1 / MASTER. Later units take 2, 3, … and keep that number after a
    reboot. Power off the master: another unit takes over; power it back: it reclaims master.
27. [ ] On a follower CYD (`cyd-node`): the 1-bit node screen is always moving; walk a link and the stick
    figure walks into the tripwire, then TRIPPED / INTRUDER / ALERT!!! / ALARM!!! / ACHTUNG! /
    EINDRINGLING! / ALERTA!!! / ¡INTRUSO! / ACTIVO / EL WARNO / DE LA ALARMO NO QUIETO! each blink in and
    out with a transition (no hard cuts). SETUP > SCREENS OFF on
    the master blanks it; SCREENS ON brings it back.
28. [ ] THEME on the master: COLOR and RETRO 1-bit, keeping the original normal-screen layout; it is still there after a reboot.
29. [ ] Battery: with `CFG_NODE_VBAT_PIN` set, the HUD shows each node's voltage; compare with a meter.
30. [ ] Low power (`CFG_PERIM_LOW_POWER 1`): measure the current draw and note how long a battery lasts. Report the
    link range you get between nodes with your antennas (open field and through a wall).
31. [ ] Field-test tools (arm / walk test / health / NODE LOST / calibration wizard / learn / outputs / event log /
    daylight test mode): work through [`docs/FIELD_TEST.md`](docs/FIELD_TEST.md) outdoors.

## Project layout

```
src/common/   portable DSP + sensing (csi_dsp, sensing), perimeter core (perimeter.*), radio,
              perimeter node runtime (perim_node.*), 1-bit drawing + transitions (bitbit.*, font5x7.h),
              tripwire stick-figure + critter sequences (tripwire_anim.*),
              field-test logic: arm/schedule, chirps, event log, replay, cal fit (field.*),
              buzzer/relay output driver (out_gpio.*),
              settings, protocol
src/cyd/      CYD firmware: engine, touch UI + HUD, perimeter base (perim_base.*), follower 1-bit
              node screen (node_ui.*), web dashboard, board init, field-test master logic
              (field_base.*), FIELD tab (ui_field.*), field HTTP API (web_field.*)
src/helper/   helper firmware (also the `node` env with -DCSI_NODE_ONLY)
web/          dashboard page (gzipped into the firmware at build time)
include/      csi_config.example.h (copy to csi_config.h)
test/host/    PC unit tests, synthetic log generator, perimeter ring simulator
tools/        csi_tool.py (log/plot/raw/train), make_media.py, render_perimeter.py, demo_server.py,
              render_cyd_mock.py, render_shapes.py, render_tripwire.py, render_field.py
              (+ render_critters.cpp)
docs/devlog/  dated build notes (TEASER / DEEPDIVE)
docs/FIELD_TEST.md  daylight field-test checklist
docs/media/   diagrams, simulated plots, renders (each labelled)
```

## Where the pieces came from

| piece | source | license |
|---|---|---|
| everything not listed below | JMSCNC, written for this project | GPL-3.0-or-later + attribution |
| CYD panel/touch init (`src/cyd/board.*`) | JMSCNC's own [CYD-SINGLE-CELL-PET](https://github.com/revjmoney/CYD-SINGLE-CELL-PET) / [axis-bbs](https://github.com/revjmoney/axis-bbs) (panel probe idea from bdring's FluidDial) | GPL-3.0 |
| UI style (amber on near-black, corner wordmark) | JMSCNC CYD projects and brand guide | — |
| LLTF-only CSI config, gateway ping session, ESP-NOW broadcast + PHY rate (`src/common/csi_radio.cpp`) | [Espressif esp-csi](https://github.com/espressif/esp-csi) get-started examples | Apache-2.0 |
| raw `CSI_DATA` serial layout | esp-csi / [ESP32-CSI-Tool](https://github.com/StevenMHernandez/ESP32-CSI-Tool) | Apache-2.0 / MIT |
| Hampel + moving-variance approach (reference only, no code copied) | [ESPectre](https://github.com/francescopace/espectre) by Francesco Pace | GPL-3.0-only |
| SipHash-2-4 (`src/common/perimeter.cpp`, written from the paper) | J.-P. Aumasson and D. J. Bernstein, reference design | CC0 / public domain |
| promiscuous-capture pattern (queue out of the WiFi callback) | JMSCNC's own simian-radar | GPL-3.0 |
| display library | [LovyanGFX](https://github.com/lovyan03/LovyanGFX) (fetched at build) | FreeBSD |

Full details in [NOTICE.md](NOTICE.md).

## License

**CYD-CSI-SENSE by JMSCNC, Copyright (C) 2026 Rev. J. Money / JMSCNC (jmscnc.com).** Everything JMSCNC made here
(firmware, DSP, tools, web page, docs and media) is licensed **GPL-3.0-or-later** ([`LICENSE`](LICENSE)) with one
added term under GPLv3 section 7(b): **keep the attribution** "CYD-CSI-SENSE by JMSCNC, Copyright (C) 2026
Rev. J. Money / JMSCNC (jmscnc.com)" in every copy, modified version, boot/about screen or product listing, and
mark your changes. Details and the list of other people's code are in [`NOTICE.md`](NOTICE.md).

## Support

If CYD-CSI-SENSE taught you something about radio, you can
**[buy me a coffee](https://buymeacoffee.com/revjmoney)** or join the **[JMSCNC Patreon](https://www.patreon.com/cw/jmscnc)**
for the deep dives. Also by JMSCNC: [RotatoCAM](https://rotatocam.com), 4-axis rotary CAM for DIY CNC. Thank you!

[![Buy me a coffee](https://cdn.buymeacoffee.com/buttons/v2/default-yellow.png)](https://buymeacoffee.com/revjmoney)

---
**CYD-CSI-SENSE by JMSCNC** · [jmscnc.com](https://jmscnc.com) · [X @stungod](https://x.com/stungod) ·
[YouTube @revjmoney](https://youtube.com/@revjmoney) · *Spin the stock. Read the signal.*
