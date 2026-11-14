# CYD-CSI-SENSE license and attribution notice

**CYD-CSI-SENSE by JMSCNC**
Copyright (C) 2026 Rev. J. Money / JMSCNC (https://jmscnc.com)

Everything in this repository that Rev. J. Money / JMSCNC made is free software, licensed under the **GNU General
Public License version 3, or (at your option) any later version** (GPL-3.0-or-later). The full license text is in
[`LICENSE`](LICENSE). This covers:

- the shared signal-processing and sensing code and the PERIMETER mesh code (`src/common/`)
- the CYD receiver / touchscreen / HUD firmware (`src/cyd/`) and the helper / perimeter node firmware (`src/helper/`)
- the build and configuration files (`platformio.ini`, `include/`)
- the PC unit tests (`test/`) and the Python logging, plotting and training tool (`tools/`)
- the documentation and dev log (`README.md`, `docs/`)

## Attribution (additional term under GPLv3 section 7(b))

As permitted by section 7(b) of the GPL v3, the following additional term applies to the CYD-CSI-SENSE work:

> You must keep the author attribution **"CYD-CSI-SENSE by JMSCNC, Copyright (C) 2026 Rev. J. Money / JMSCNC
> (jmscnc.com)"** intact in every copy and every modified version: in the source file notices, in this NOTICE
> file, and in the boot/about screen, documentation or product listing of anything you build, flash, sell or
> share from it. You may add your own notice for your changes next to it, and you must mark your version as
> modified.

The attribution may not be removed, and it may not be used to suggest that JMSCNC endorses a modified version.
(The names CYD-CSI-SENSE and JMSCNC identify the original work; changed versions should say they are changed.)

## Other people's work in this repository

These parts are NOT by JMSCNC and keep their own authors' licenses and notices:

- **esp-csi** by Espressif Systems (Shanghai) Co., Ltd., Apache License 2.0
  (https://github.com/espressif/esp-csi). Adapted, with the original notice kept at each use:
  the LLTF-only CSI configuration and the "ping the router at a fixed rate" session from
  `examples/get-started/csi_recv_router`, the ESP-NOW sender setup and ESP-NOW PHY-rate choice from
  `examples/get-started/csi_send`, and the `CSI_DATA` raw serial line layout (so esp-csi's own
  `csi_data_read_parse.py` can read our raw logs). Files: `src/common/csi_radio.cpp` (config, ping, ESP-NOW), `src/cyd/engine.cpp`
  and `src/helper/main.cpp` (`CSI_DATA` lines).
- **LovyanGFX** by lovyan03 and contributors, FreeBSD (2-clause BSD) license
  (https://github.com/lovyan03/LovyanGFX). Fetched by PlatformIO at build time, not stored in this repository.
- **Arduino-ESP32** core and **ESP-IDF** by Espressif, LGPL-2.1+ / Apache-2.0. Fetched by PlatformIO, not stored here.

Used as reference only (ideas and published parameters, no code copied):

- **SipHash-2-4** by Jean-Philippe Aumasson and Daniel J. Bernstein (https://www.aumasson.jp/siphash/ ,
  reference code CC0). `src/common/perimeter.cpp` implements it from the published algorithm and checks the
  paper's test vector in `test/host/test_perimeter.cpp`.
- **ESPectre** by Francesco Pace, GPL-3.0-only (https://github.com/francescopace/espectre): its Hampel
  filter (raw window, 1.4826 MAD scale) and moving-variance motion segmentation confirmed our design choices.
  No ESPectre code is included, so this repository stays GPL-3.0-or-later.
- **ESP32-CSI-Tool** by Steven M. Hernandez, MIT (https://github.com/StevenMHernandez/ESP32-CSI-Tool): CSI buffer
  layout and logging conventions.
- **FluidDial** by Bart Dring (bdring), GPL-3.0 (https://github.com/bdring/FluidDial): the CYD panel/touch pin
  map and the ILI9341-vs-ST7789 probe (read register 0xDA) that `src/cyd/board.cpp` uses came from FluidDial's
  CYD support, by way of JMSCNC's own CYD-SINGLE-CELL-PET and axis-bbs `board.cpp`, which this file adapts.
  (Those JMSCNC repositories are by the same author, GPL-3.0.)


## Other JMSCNC projects used here

These are Jason's own repositories, also GPL-3.0-or-later with the same section 7(b) attribution term.
Nothing from them is under a different license.

- **LFD3K-SM** by Rev. J. Money / JMSCNC (https://github.com/revjmoney/lfd3k-sm). The 5x7 font
  (`src/common/font5x7.h`, originally `firmware/src/font5x7.h`), the 1-bit drawing primitives, and the
  CRT / Venetian-blinds / pixelate / glitch screen transitions in `src/common/bitbit.*` and the
  perimeter CYD node / retro theme UI (`src/cyd/node_ui.*`) are adapted from `firmware/src/panel_render.c`
  and `firmware/src/idle_show.c`. A modified version that shows Appropriate Legal Notices must also keep
  "Based on LFD3K-SM by Rev. J. Money / jmscnc.com" as LFD3K-SM's own section 7(b) term requires.
- **Axis Micro BBS** by Rev. J. Money / JMSCNC (https://github.com/revjmoney/axis-bbs). The amber-phosphor
  plus animated scanline presentation of the 1-bit screens follows the look of the Axis CYD CRT sysop
  screens (`src/platform/cyd/screen.*`, `ansi_screen.*`). The CYD panel/touch bring-up in `src/cyd/board.cpp`
  was already adapted from Axis / CYD-SINGLE-CELL-PET, as noted above.

## Your home, your data

CYD-CSI-SENSE senses radio reflections in a room. Use it only in a home or space you own or have permission to
monitor, tell the people who live there, and don't point it at neighbours. It stores fingerprints on the CYD only
and sends nothing to the internet.
