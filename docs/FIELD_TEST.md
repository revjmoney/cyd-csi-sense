# Daylight field-test checklist

CYD-CSI-SENSE by JMSCNC. Copyright (C) 2026 Rev. J. Money / JMSCNC (jmscnc.com). GPL-3.0-or-later.

This is the list for taking a PERIMETER kit outside in daylight and checking the field-test tools one at a
time. **Initial CYD boot/display/touch bring-up is confirmed; field sensing and range remain unverified.** Every number in the repo's renders, demo dashboard and
tests is simulation or DEMO data. Write down what you actually see. Where a step asks for a value, the box is
there for you to fill in. Complete the checks below on your own kit; do not treat simulated values as field results.

RSSI distances are estimates. They show as **est. ±** until a tape value replaces them. They are not a
measurement of where anyone is. The tripwire watches link lines between units, so it is not an area or
"through the wall" detector, and range depends heavily on antennas and placement.

## Before you go out

- [ ] Flash **every** unit from the same commit: master CYD (`cyd`), follower CYDs (`cyd-node`), and bare nodes
      (`node`, or `helper` in mode 3). The new PT_STATE / PT_HEALTH frames are not understood by older
      firmware.
- [ ] Use the same `CFG_PERIM_GROUP` and `CFG_PERIM_CHANNEL` on every unit.
- [ ] Charge the batteries. If you wired a voltage divider, set `CFG_NODE_VBAT_PIN` / `CFG_NODE_VBAT_DIVIDER` or
      run `vbat <pin> <divider>` on the node's serial. Without one, supply shows **n/a**, which is correct.
- [ ] Optional buzzer / piezo / relay: wire it to a free GPIO.
      - Bare nodes: 25, 26, 27, 32 or 33 are good choices. 2 is the status LED. 34–39 are input-only.
      - CYD: CN1 GPIO 22 or 27. The display, touch, SD and backlight pins are refused.
      - Drive a relay through a transistor or a relay module, never straight from the pin.
- [ ] Bring a phone or laptop for the dashboard, a tape measure, and something to write on.

## 1. Boot and join

- [ ] Each CYD shows the 1-bit **S3NS3M31 / 感美** boot splash: the wordmark cut in, a spinning stock, "Spin the stock.
      Read the signal.", then the colour about card.
- [ ] The master is the first unit up and takes node 1. The HUD stops saying "waiting for nodes".
- [ ] Join the master's `CYD-CSI-xxxx` soft-AP and open `http://192.168.4.1`. Opening the page sends the phone's
      clock to the CYD. On FIELD > ARM the clock line now says `browser`.
      - With no browser sync the log uses uptime (`+123s`). That is expected: the soft-AP has no internet.
      - Note what you saw: ____

## 1a. Wizard, saved settings and display tests

- [ ] On first boot, choose guided setup or Use Defaults. Confirm the wizard can be reopened from SETUP.
- [ ] Edit and save all four passwords separately; check SSID entries too. Reboot and verify they persist without being returned in the web setup JSON. Reconnect after changing the AP password; configure the same group on every unit.
- [ ] Boot a bare ESP32 first and a CYD later. Verify the bare node is control center and its local dashboard can change settings and display style.
- [ ] Select FULL COLOR, then ANIMATED 1-BIT at the control center. Confirm every CYD follows the selection.
- [ ] TEST DISPLAYS: verify all CYD LCDs temporarily wake and animate a trip for 25 seconds, without buzzer/relay activation.
- [ ] TEST ALERTS: verify visuals plus configured buzzer/relay outputs. Confirm a TEST event is logged, not a real intrusion. External Discord/email/SMS/app delivery is not implemented yet.

## 2. Daylight readability

- [ ] FIELD > TEST > **START TEST**. The screen goes full-screen with the backlight at 100%.
- [ ] In direct sun, compare the normal and **INVERT** themes (black on white).
      Which is readable from 2 m? ____ From 5 m? ____
- [ ] INVERT also flips the 1-bit screens on follower CYDs (ink on paper). Check one follower in the sun.
- [ ] Tap the top bar to leave test mode.

## 3. Health and NODE LOST

- [ ] FIELD > HEALTH (and the dashboard's **Node health** card) lists every unit with:
      supply (or n/a), RSSI (est.), last seen, uptime and status.
- [ ] Unplug one node. After about 12 s it turns **LOST** (blinking red) on HEALTH and ARM, and the HUD shows a
      red X on it. The HUD panel shows **NODE LOST** instead of CLEAR. Followers show `NODE LOST xN`.
      Time to LOST: ____ s
- [ ] Plug it back in. It returns to ok, and the log records NODE_BACK.

## 3a. Range walk test: measure your real reach

- [ ] Start two units **2–6 m apart**, calibrate with the link quiet, then enable WALK (disarmed).
- [ ] Keep the control node fixed. Move the other unit farther out in measured steps. Mount both rigidly at the intended height and orientation; avoid carrying the antenna during a measurement.
- [ ] At each stop, allow the moved link to settle/recalibrate. Use the link health meter: record RSSI, packet rate, last-seen age, stale/LOST status and any dropped-packet counts available. Observe for at least 60 seconds.
- [ ] Cross the link ten times at normal pace, including near each end and in the middle. Record detections and false trips during a quiet minute. A reachable node is not proof of usable crossing detection.
- [ ] Continue until communication becomes intermittent or crossings are unreliable. Return to the last repeatable distance and leave operating margin. Repeat with foliage, obstacles and intended weather/antenna placement.
- [ ] Record actual results; **100 yards (91 m) is a test target, not a promised detection range**.

| separation (m) | antennas / height / obstacles | RSSI | packets/s | stale/lost or drops | crossings detected / 10 | quiet false trips/min |
|---|---|---|---|---|---|---|
| | | | | | | |
| | | | | | | |

Maximum stable communication distance: ____ m. Maximum repeatable crossing-detection distance: ____ m. Chosen operating separation with margin: ____ m.

S3NS3M31 detects crossings/motion. It does not identify or classify people, animals, or objects.

## 4. Calibration wizard (per pair)

- [ ] FIELD > CAL > **START WIZARD**, or START on the dashboard.
- [ ] For each pair:
      1. Stand at node A. Its screen says **STAND HERE**. Tap NEXT.
      2. Walk the straight line to B. B shows **WALK TO ME**. The link should show TRIPPED (peak x > 1). Tap NEXT.
      3. At B, step aside, measure A–B with the tape, set the distance (± buttons or the web box) and tap **CAL**.
- [ ] Record every pair:

| pair | tape (m) | walk peak x | tripped? | RSSI at CAL (dBm) |
|---|---|---|---|---|
| | | | | |
| | | | | |
| | | | | |

- [ ] After 2+ pairs at different distances, CAL shows a fit: rssi0 @1 m, n, rms. Note it: ____
      These are still estimates, so ranges stay **est. ±** except on the taped pairs.
- [ ] The dashboard's **Tape-measure overrides** table can set or fix any pair later.

## 5. Learn the empty area, then per-link tuning

- [ ] Everyone stands well clear. Tap FIELD > ARM > **LEARN 30s** (T cycles 30 / 60 / 120 s), or LEARN on the
      web. Wait until "learned N links" appears. N = ____
- [ ] On the dashboard's **Link tuning** card, check that each link's `eff` sits below 1.0 with nobody around.
- [ ] Set **clear ms** to about 1500 on each link and SET. Trips then hold briefly instead of flickering.
      (The default is 0, the old behaviour.)
- [ ] If a link false-trips in wind or traffic, lower its **sens** or raise **thr**. Note which: ____

## 6. Walk test (no alarm)

- [ ] Tap **WALK** (FIELD > ARM, test mode, or WALK TEST on the web).
- [ ] Walk each link at normal pace. On every trip:
      - the master's test screen flashes and the link bar goes red
      - followers flash their whole screen
      - bare-node LEDs flash
      - a configured buzzer gives one short WALK chirp
      - no INTRUDER alarm and no relay
- [ ] Record misses and false trips:

| link | walks | trips seen | false trips while standing still |
|---|---|---|---|
| | | | |

- [ ] Check the dashboard's **Event log** shows WALK rows with the link and strength. **download CSV** saves them.

## 7. Arm / disarm / quiet

- [ ] **DISARM**:
      - followers show the calm idle (a sleeping critter and a slack wire)
      - crossing a link logs nothing and plays no alarm
      - the HUD says "disarmed: no alarm"
- [ ] **QUIET**: a crossing is logged as TRIP, with no sound and no alarm screens.
- [ ] **ARM**:
      - a crossing raises the alarm for 10 s
      - the CYD shows a red ALARM bar
      - followers play the alert sequence: a random critter (stick figure / cat / raccoon / ninja), the blinking
        multilingual words, the other critter, then the snap
      - buzzers give the INTRUDER pattern; relays close
      - Note how many critters you saw over 3 alarms: ____
- [ ] Each mode change chirps (ARM / DISARM / QUIET patterns).
- [ ] Optional schedule: set a window on the dashboard. It needs the browser clock. A manual press overrides the
      window until the next window edge.

## 8. Outputs

- [ ] Dashboard **Outputs**: choose the target (master or a node), GPIO and kind, then SET. On the master, a bad
      pin is refused with a reason. On a node, check its serial for `[out] GPIO ...`.
- [ ] **CHIRP** each kind and check each one sounds different: intruder / walk / lost / arm / disarm / test.
- [ ] Relay: by default it only closes for INTRUDER and TEST, never for a walk test.
- [ ] Note the audible distance of the buzzer in the open: ____ m

## 9. Event log and replay

- [ ] The FIELD > LOG page lists the newest events.
- [ ] The dashboard's Event log card has a table, a CSV download and **REPLAY LAST EVENT**. The replay runs a
      12 s grid heatmap (4 s before and 8 s after the trip) with the tripped link in red.
- [ ] Check that the timestamps match your phone (browser-synced) or show as uptime.

## 10. Bring-home notes

- [ ] Battery levels at the end (if a divider is wired): ____
- [ ] Longest link that still tripped reliably (taped): ____ m with antennas: ____
- [ ] Anything that read wrong in sunlight: ____
- [ ] Attach the events CSV to the devlog entry for this test.

## Known limits of this build

- **The master must be a CYD.** If a bare node wins the election, there is no arm state, no log and no outputs,
  and the nodes fall back to their old local behaviour.
- **Wall-clock time.** In PERIMETER mode the CYD only runs a soft-AP, so time comes from the dashboard's browser
  sync. NTP is only attempted when the CYD has joined a router, which PERIMETER mode does not do.
- **PC_OUT is single-hop.** Output config sent from the web reaches nodes that hear the master directly. For a far
  node, configure it over its own serial (`out 25 buzzer`).
- **Every piece of this build is untested on hardware.** That includes the timing, the chirp patterns, the
  learn margin (1.3×), the 12 s LOST timeout and the 10 s alarm hold.
