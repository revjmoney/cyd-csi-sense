# 2026-11-14 #08: Black, orange, grey, red

**Tag:** TEASER

Jason's call for the device: **pure black, orange frames, light grey text, red for alerts and lock.** That
overrides the brand guide's green signal plots on the CYD and the dashboard (marketing images keep BRAND.md).

![HUD perimeter render](../media/cyd-hud-perimeter-render.png)
*RENDER of the SIMULATED ring, not a photo.*

- **Every tab:** HUD, WAVE, MOTION, ZONES, SETUP and the boot/about screen. Inactive tabs and buttons are black
  with orange frames, values are #C8C8C8, and the current zone, recording, CONTACT and LOCK are red.
- **Signals:** one ramp everywhere, grey (quiet) → dark orange → orange → orange-red → red, keyed to value / threshold.
  The waterfall got smarter on the way: greys show each subcarrier's steady amplitude, and orange → red shows how far
  it moved from its own running mean, so motion lights up and a quiet room stays grey.
  ![wave render](../media/cyd-wave-render.png)
- **Animations:**
  - a scanline sweep reveals the boot/about screen, 6 px at a time under an orange line
  - the contact reticle closes in over 0.6 s (ACQUIRING), then pulses and blinks **LOCK**
  - the CONTACT bar blinks red
  - tick tapes scroll under the motion meter and the HUD contact block, faster as the disturbance rises
- **Frame cap:** every screen is limited to 25 fps (`kFrameMs = 40`). The UI runs in the Arduino loop task
  (priority 1), and the CSI pipeline (priority 5) and perimeter tasks (4–6) pre-empt it, so drawing can't starve
  CSI.
- **Dashboard:** same palette, orange corner-bracket cards, a scanline under the header, scrolling tapes in the bars,
  the same grey/orange/red waterfall rule, and an ACQUIRING → LOCK reticle on the perimeter map. The perimeter map
  now animates at 25 fps from data fetched every 0.5 s, so the CYD's web server doesn't get hammered.
  ![dashboard](../media/web-dashboard-demo.png)

Still to check on the real panel: whether the 4-bit palette sprites show these colours as rendered here, and how
smooth 25 fps actually is over the CYD's SPI bus.
