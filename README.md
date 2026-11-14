# CYD-CSI-SENSE by JMSCNC

**WiFi CSI presence, motion, breathing and zone sensing on a Cheap Yellow Display plus one helper ESP32.**
*Spin the stock. Read the signal.*

Made by **[JMSCNC](https://jmscnc.com)** (Rev. J. Money / Jason M. Shaner). Copyright (C) 2026 Rev. J. Money / JMSCNC.

**🌐 [jmscnc.com](https://jmscnc.com) · [Patreon](https://www.patreon.com/cw/jmscnc) · [X @stungod](https://x.com/stungod) ·
[YouTube @revjmoney](https://youtube.com/@revjmoney) · [revjmoney.com](https://revjmoney.com) · [GitHub](https://github.com/revjmoney) ·
[☕ Buy me a coffee](https://buymeacoffee.com/revjmoney)**

[![Buy me a coffee](https://cdn.buymeacoffee.com/buttons/v2/default-yellow.png)](https://buymeacoffee.com/revjmoney)

> **⚠ EXPERIMENTAL, untested on hardware.** Both firmwares build cleanly, and the signal-processing code passes
> unit tests and simulations on a PC, but nothing here has run on a real CYD yet. Expect to tune thresholds.
> See the [first-run checklist](#first-run-test-checklist).

![architecture](docs/media/architecture.png)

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

### Wiring

Nothing to wire beyond USB power. Optional: an LED on the helper's GPIO 2 (most dev boards already have one)
blinks with ESP-NOW traffic. Keep both boards' PCB antennas clear of metal, cables and the terminal-block screws.

## Field modes

| | ROUTER (default) | HOTSPOT | STANDALONE |
|---|---|---|---|
| transmitter | your home router | a phone hotspot | the helper (soft-AP + ESP-NOW) |
| helper | joins the router, pings it ~100/s | joins the hotspot, pings it 50–100/s so it never dozes | runs its own soft-AP on a fixed channel |
| CYD | listens on the router channel (joins too if it has the password, for the dashboard) | joins and pings the hotspot too if it has the password | answers with ESP-NOW at 50/s (CYD > helper link) and serves the dashboard on its own soft-AP |
| baseline | saved per router | saved per hotspot, with a **drift warning** if the phone moved | saved per helper |
| outside WiFi | yes | phone only | **none** |

Pick the mode in `include/csi_config.h` (`CFG_FIELD_MODE`) or on the CYD under **SETUP > MODE > APPLY**, or on
the dashboard. The helper follows the CYD's choice over ESP-NOW and reboots into it.

## Build and flash

1. Install [PlatformIO](https://platformio.org/install) (`pip install platformio`).
2. `cp include/csi_config.example.h include/csi_config.h` and edit it: the mode, your router's **fixed** channel,
   and the WiFi/hotspot passwords if you want pings and the dashboard. `csi_config.h` is gitignored: never commit it.
3. Build both: `pio run` (envs `cyd` and `helper`).
4. Flash:
   - CYD: `pio run -e cyd -t upload --upload-port <CYD port>`
   - helper: `pio run -e helper -t upload --upload-port <helper port>`
5. Monitor: `pio device monitor -e cyd` (921600 baud).

Toolchain: PlatformIO `espressif32@6.9.0`, Arduino-ESP32 2.0.17 (ESP-IDF 4.4.7), whose prebuilt WiFi library ships
with `CONFIG_ESP32_WIFI_CSI_ENABLED=y`, plus LovyanGFX 1.3.0. Build sizes as of v0.1.0:

| env | RAM (static) | flash |
|---|---|---|
| cyd | 17.8 % (58,440 B) | 52.4 % of a 1.9 MB app partition (`min_spiffs`, LittleFS for zones) |
| helper | 13.9 % (45,476 B) | 59.0 % |

PC unit tests for the DSP (no board needed): `test/host/run.sh`.

## Placement tips (they matter more than the code)

- **Lock your router to one channel** (1, 6 or 11, 20 MHz) in its WiFi settings. "Auto" makes it hop, and every
  link goes dark until the CYD finds it again.
- **Chest height** (about 1–1.3 m) for both boards. People are tallest there, sitting or standing.
- **Rigid mounts.** A board that wobbles on a cable reads as motion. Tape or screw them down; don't let them
  dangle.
- **Across the room:** put the router, the CYD and the helper so their three lines cross the area you care about
  (couch, desk, doorway). A person on a line between two radios disturbs it most.
- 2–6 m between boards works best. Too close and the direct path swamps everything; too far and the signal gets
  weak.
- **Calibrate empty:** the first 30 s after boot (or REBASELINE) must be an empty, still room. Fans, curtains
  in a draft and pets count as movement.
- **Hotspot mode:** park the phone somewhere it won't be picked up. If it moves, you'll get the drift warning.
  Rebaseline.
- Avoid metal shelves and microwaves right next to a board.
- **Field / CONTACT use:** put the helper a few metres away, out in the direction you're watching (a doorway, a
  path, the far side of a camp). The CYD-helper link line is the most sensitive "tripwire", so aim it across
  where someone would walk in.

## Using it

- **Boot:** the JMSCNC splash, then MOTION. It says CALIBRATING for 30 s, so leave the room.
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
  lights up green on the map, and only while someone is present.
- **SETUP:** mode, channel, `k MOVE` and `k STILL` sensitivity (lower = more sensitive), **SCAN** to pick your
  AP from heard beacons, REBASELINE, CSV mode, ABOUT. Mode and channel changes need **APPLY** (both boards
  reboot).
- **Dashboard:** `http://cyd-csi.local` (or the IP on the serial log) when the CYD joined your WiFi or hotspot.
  Otherwise join the CYD's own `CYD-CSI-xxxx` soft-AP (password = `CFG_STANDALONE_AP_PASS`) and open
  `http://192.168.4.1`.

### Serial and offline analysis

The CYD prints (921600 baud):

```
F,ms,link,rssi,rate,motion,dev,b0..b12,p0..p12,label   # 10 Hz per link (csv 1)
S,ms,state,level,bpm,zone,conf,drift,contact,trend,strength,link   # 1 Hz
CSI_DATA,...,"[imag,real,...]"                          # raw, esp-csi layout (csv 2)
```

Commands: `csv 0|1|2`, `label couch` / `label` (tag rows for training), `rebaseline`, `mode 0|1|2`,
`chan <n>`, `factory`. The helper takes `status`, `mode`, `tx <hz>`, `ping <hz>`, `chan`, `csv on|off`.

```
pip install -r tools/requirements.txt
python tools/csi_tool.py log /dev/ttyUSB0 -o room.log -s 300   # record
python tools/csi_tool.py plot room.log -o room.png              # links, motion, state, breathing
python tools/csi_tool.py raw raw.log -o raw.png                 # waterfall from csv 2
python tools/csi_tool.py train room.log                         # offline zone accuracy (kNN vs centroid)
```

## Honest limits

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

## Project layout

```
src/common/   portable DSP + sensing (csi_dsp, sensing), radio, settings, protocol
src/cyd/      CYD firmware: engine, touch UI, web dashboard, board init
src/helper/   helper firmware
web/          dashboard page (gzipped into the firmware at build time)
include/      csi_config.example.h (copy to csi_config.h)
test/host/    PC unit tests + synthetic log generator
tools/        csi_tool.py (log/plot/raw/train), make_media.py, demo_server.py, render_cyd_mock.py
docs/devlog/  dated build notes (TEASER / DEEPDIVE)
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
