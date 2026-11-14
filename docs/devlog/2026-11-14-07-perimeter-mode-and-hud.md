# 2026-11-14 #07: PERIMETER MODE, a mesh of cheap ESP32s, and a HUD to watch it on

**Tag:** DEEPDIVE

Jason approved the big one: ring a camp or a yard with battery ESP32s, have them find each other, and put every
link on the CYD. Plus a proper HUD tab. Everything here is **built, compiles in all three envs and passes host
tests and a simulation. None of it has run on hardware yet.**

![PERIMETER simulation](../media/sim-perimeter-map.png)
*SIMULATED: 8-node ring, synthetic radio and CSI. Not measured data.*

## The HUD tab

A fifth tab, first in line, and the new boot screen. Black, amber/orange, greys, red, and it moves:

- each unit is a dot with a "breathing" ring; the base gets a heartbeat pulse every 2.5 s (deliberately **not** a
  rotating sweep, because a sweep implies bearing and we don't have bearing)
- links are grey when quiet, then amber, orange, orange-red, red as the score climbs; disturbed links go thick
  with white dots marching along them
- the contact marker is a pulsing corner-bracket target with an expanding ping, a trail that fades from dark red
  to red, and an arrow for direction of travel
- the side panel: CONTACT / CLEAR, the trend, the strength, PLACE / RING / REBASELINE

It draws into a 200×200 4-bit palette sprite (16 colours, 20 KB) at ~10 fps. The same renderer handles the old
modes: in ROUTER it's an AP triangle with the three links, and the contact estimate is the weighted centre of
the disturbed links.

![HUD perimeter render](../media/cyd-hud-perimeter-render.png)
*RENDER of the simulated ring at t = 78 s, not a photo. Router-mode render:
[cyd-hud-classic-render.png](../media/cyd-hud-classic-render.png) (demo values).*

**RAM:** the waterfall (25 KB) and HUD (20 KB) sprites now exist only while their tab is open. That freed more
than the HUD costs.

## The mesh, layer by layer

All the logic is in `src/common/perimeter.*`. It's portable C++, so the host tests and the simulator run the
exact code the boards run. `perim_node.cpp` is the thin ESP32 shell around it: queues, tasks, ESP-NOW and CSI.

**1. Auto-join.** Every unit broadcasts a 26-byte beacon (`PBeacon`) 5 times a second on one fixed channel:
ID, sequence, hops to the base, battery mV, neighbour count. Hearing a valid beacon is joining. The receiver adds
the sender's MAC to a 12-slot neighbour table, and the CSI filter only accepts frames from MACs in that table, so
strangers' traffic never reaches the DSP. Silent for 10 s means dropped. IDs are the MAC's last two bytes.

**2. Group key.** A passphrase becomes a 128-bit key (SipHash-stretched 1000 rounds) and a 32-bit group ID. Every
frame ends with a 64-bit SipHash-2-4 tag over the rest. Wrong group, wrong key or a flipped bit and it's dropped.
This keeps out other people's units and accidental cross-talk. It is **not** encryption, and a recorded frame could
be replayed. Good enough for "my nodes vs. the neighbour's", and I've said exactly that in the README.

**3. Per-link score.** Each beacon doubles as a CSI probe. The features are the 13 amplitude bands + 13 de-sloped
phase-difference bands from the room-sensing pipeline, cleaned by a Hampel filter. Each dimension keeps a
time-based exponential mean and variance (τ = 1.5 s, so the beacon rate doesn't matter). The link's "energy" is
the summed variance. A 20 s calibration learns the mean and standard deviation of log-energy. The score is
`exp(logE − (μ + k·σ))` with k = 3 and σ floored at 0.15, so **1.0 = threshold**. It adapts while quiet. A link
that stays hot for 2 minutes also creeps toward its new level, so a fan or wind in a bush can't latch it forever.

**4. Summaries, not CSI.** Every 0.5 s each unit sends `(peer, score×20, rssi)` for each calibrated link. Twelve
links fit in 76 bytes.

**5. Relay.** Flooding with a TTL of 8 and an (origin, seq) de-dup cache works, but it's chatty: every unit repeats
every summary. In the first simulation that was **15,768 relayed frames** in 110 s. So I switched to *gradient*
flooding: every unit knows its hop count to the base (min over neighbours + 1, advertised in beacons), and a copy
carries its sender's hop count. You only re-broadcast if you're closer to the base than whoever sent it. Unknown
hop counts fall back to plain flooding. The result: **2,593 relays (−84%)**, and 1,638 summaries reached the base
vs. 1,752 before. The far node at the top of the ring arrives over 3 hops.

**6. The base map.** `PerimMap` keeps nodes, undirected links (both directions' scores, using the larger fresh
one) and the contact estimate:

- disturbed links = score > 1, weight = min(score, 6) − 1
- if two disturbed links **cross** (and don't share a node), use the weighted crossing points. That is the
  strongest evidence we have.
- otherwise, use the weighted centre of the disturbed links' midpoints
- EMA-smooth the result, keep a 24-point trail at 2 Hz, hold CONTACT for 5 s after the last hot link
- "→ BASE / AWAY" = the trail's last ~2.5 s projected onto the direction to the base's map spot

Layout: the base sits in the centre and the others go round a ring in "chain" order (walk to the strongest
unvisited neighbour), which usually matches the physical ring. PLACE lets you tap the real spots in; they're
saved in NVS.

## The simulation (all synthetic)

`test/host/sim_perimeter.cpp` places an 8-node ring (r = 15 m) and the CYD 9 m below the centre. The CYD's
PCB antenna gets 16 m of range, the nodes 25 m. There's also one foreign unit with a different passphrase. A
walker crosses from (−24, 8) to (24, −2) at 1.2 m/s. A link "feels" the walker as feature wobble with a Gaussian
fall-off of ~1.2 m from the link line, plus noise and distance-dependent packet loss. Every unit runs the real
code: sealed frames, neighbour tables, PerimLink, gradient relay, PerimMap.

| | 8 nodes | 6 nodes |
|---|---|---|
| links on the map | 19 | 9 |
| summaries at the base (1/2/3 hops) | 627 / 794 / 217 | 590 / 357 / 211 |
| foreign frames rejected | 9,948 | 6,122 |
| walker inside the ring: CONTACT shown | 77 % | 60 % |
| mean estimate error while shown | 4.8 m | 7.0 m |
| quiet max score | ~0.85 | ~0.85 |

The honest reading: **it detects along link lines, and the middle of a sparse ring is blind.** With 8 nodes the
±2 chords exist (21 m < 25 m range) and cover more ground. With 6 nodes (15 m spacing) there are no chords,
and the walker vanishes for ten seconds in the middle. Want coverage? Add nodes or put some across the area.
Want accuracy? Make links cross where people walk.

## Things to check on real hardware

- Does `analogReadMilliVolts` + divider match a meter? What does a node draw at 240 vs 80 MHz?
- Real link range with PCB antennas vs. -32U boards with dipoles. ESP-NOW is commonly reported to reach tens of
  meters or more in the open, but this hasn't been measured with this project yet (README checklist step 26).
- Quiet-score margin outdoors (0.85 in the sim is closer to 1.0 than I'd like; `CFG_PERIM_K` is the knob).
- Whether the LovyanGFX palette sprite renders the HUD colours the way the PIL mock-up shows them.
- Beacon collisions with 10+ units at 5 Hz each (the ±10% jitter should spread them out).
