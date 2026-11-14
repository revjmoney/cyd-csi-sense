# 2026-11-14 · The helper board and three ways to get a transmitter

**Tag: DEEPDIVE**

## What was built

- `src/helper/main.cpp`: firmware for the plain ESP32 on the terminal board.
- `src/common/csi_radio.*`: CSI capture, ESP-NOW and ping plumbing shared by both boards. The LLTF-only CSI
  config, the "ping the gateway at a fixed rate" session and the ESP-NOW broadcast setup are adapted from
  Espressif's esp-csi examples (Apache-2.0, credited in the file and in NOTICE.md).
- `src/common/settings.*` and `proto.h`: NVS settings and the two ESP-NOW messages.

The helper does four jobs at once:

1. **Transmits** an ESP-NOW broadcast at a fixed rate (default 100/s). The CYD measures CSI on every one:
   that's the helper->CYD link.
2. **Pings the AP** 50–100 times a second when it has joined one. The replies come back as steady frames
   from the router, which gives the helper its own router->helper link. The CYD overhears the same frames,
   so the router->CYD link gets about 100/s instead of about 10 beacons a second.
3. **Measures CSI itself**, runs it through the same feature/Hampel/10 Hz binning code as the CYD, and packs
   the 26 numbers into every ESP-NOW packet (75-byte payload). So the CYD gets a third link for free.
4. **Follows the CYD's settings**: the CYD broadcasts its mode, channel and AP choice. When the config id
   changes, the helper saves it and reboots into the new mode.

## Field modes

| Mode | Transmitter | Links | Needs |
|---|---|---|---|
| ROUTER | your router | AP>CYD, AP>HLP, HLP>CYD | router on a fixed channel; the WiFi password if you want pings |
| HOTSPOT | a phone hotspot | same three | hotspot SSID and password, pinged at 50–100/s |
| STANDALONE | the helper's own soft-AP + ESP-NOW | HLP>CYD and CYD>HLP | nothing |

- **HOTSPOT:** phones put their hotspot radio to sleep between packets, and beacons alone are slow and irregular.
  Pinging it 50–100 times a second keeps it awake and makes the packet timing steady. The empty-room baseline is
  saved per AP (keyed by its BSSID in NVS). At the next calibration it is compared with the saved one, and if
  they differ by more than 2.5 RMS-z, or the adaptive baseline wanders that far during the session, the CYD
  shows "BASELINE DRIFT: phone moved?".
- **STANDALONE:** the helper runs a soft-AP on a fixed channel and keeps broadcasting. The CYD answers with
  ESP-NOW at 50/s, so both directions between the two boards are measured, with no outside WiFi at all.

## What broke and how it was fixed

- **`config.h` was silently ignored.** The build said `CFG_WIFI_SSID was not declared` even though
  `__has_include("config.h")` was true. Another `config.h` somewhere on the framework's include path won.
  The local file is now `include/csi_config.h` (gitignored), with `include/csi_config.example.h` as the template.
- **First helper build:** RAM 13.9 % (45,476 B), flash 59.0 % (773,741 B). It compiled clean with `-Wall`.

## Not tested yet

None of this has run on hardware yet. The ESP-NOW rate, the ping rate a phone actually tolerates, and the
helper's channel-follow reboot all need a bench test.
