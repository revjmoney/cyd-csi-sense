#!/bin/sh
# CYD-CSI-SENSE by JMSCNC, Copyright (C) 2026 Rev. J. Money / JMSCNC (jmscnc.com). GPL-3.0-or-later, see NOTICE.md.
# Builds and runs the PC unit tests for src/common (no ESP32 needed).
set -e
cd "$(dirname "$0")/../.."
mkdir -p test/host/build
if [ -z "$CXX" ]; then
  if command -v g++ >/dev/null 2>&1; then CXX=g++; elif command -v clang++ >/dev/null 2>&1; then CXX=clang++; else CXX="python3 -m ziglang c++"; fi
fi
$CXX -std=gnu++17 -O2 -Wall -Wextra -Isrc/common src/common/csi_dsp.cpp src/common/sensing.cpp test/host/test_dsp.cpp -o test/host/build/test_dsp -lm
./test/host/build/test_dsp
# synthetic log generator for tools/csi_tool.py (optional)
$CXX -std=gnu++17 -O2 -Isrc/common src/common/csi_dsp.cpp src/common/sensing.cpp test/host/sim_log.cpp -o test/host/build/sim_log -lm
