# 2026-11-14 · CYD firmware, and the 92,688 bytes that didn't fit

**Tag: DEEPDIVE**

## What was built

- `src/cyd/engine.cpp`: the CYD's sensing engine. It captures CSI promiscuously and keeps only the AP's BSSID
  and the helper's MAC (learned from its first ESP-NOW packet). A queue hands each packet to a 10 Hz pipeline
  task. That task runs three link trackers, presence fusion, breathing and the zone kNN, and also handles
  LittleFS zone storage, the per-AP baselines and serial CSV.
- `src/cyd/ui.cpp`: four touch screens.
  - **WAVE:** a live amplitude waterfall in a 4-bit palette sprite (tap to switch links).
  - **MOTION:** the state, a motion meter with the threshold mark, per-link motion and static-change bars,
    breathing, the zone, and the drift banner.
  - **ZONES:** name, place, record and delete zones on a room map.
  - **SETUP:** mode, channel, thresholds, a passive beacon scan to pick the AP, rebaseline, and CSV mode.
- **Boot splash and ABOUT screen** carrying the full JMSCNC attribution, the tagline and the links.
- **Helper hunt:** if the CYD hears neither the AP nor the helper for 15 s and isn't joined to anything, it
  hops channels 1–13 (400 ms each) until a helper packet shows up, then keeps that channel.
- **Display code** reused from my own CYD-SINGLE-CELL-PET / axis-bbs `board.cpp`, including the touch
  calibration already measured on these boards.

## What broke and how it was fixed

**The first CYD link failed:** `region 'dram0_0_seg' overflowed by 92688 bytes`.

What was eating static RAM:

- three link trackers, each holding 256 ticks x 26 floats of history (about 27 KB each)
- the zone model as floats (8 zones x 20 samples x 78 dims, about 50 KB)
- a 13 x 256 breathing buffer and 1024-point FFT scratch

The fixes:

- Each tracker now keeps the long 25.6 s history only for the 13 **amplitude** bands that the breathing FFT
  uses. The full 26 dims are kept for just the last 32 ticks, which is all the motion, profile and zone windows
  need.
- Zone fingerprints are stored as int16 (value x 10000), which halves them.
- The trackers, zones and breathing buffer moved to the heap. The FFT scratch is capped at 256 points.
- The waterfall sprite went from 8-bit to 4-bit with a 16-colour palette: 260 x 196 px in about 25 KB.

**Result:** CYD static RAM 17.8 % (58,440 B), flash 52.4 % (about 1.03 MB of the 1.9 MB app partition).
Both envs build with zero warnings under `-Wall`.

## Not tested yet

Heap headroom on the real board is the first thing to check: the CYD prints `# heap free` at boot. The touch
mapping on the new screens and the beacon-scan channel hop also still need to be tried on hardware.
