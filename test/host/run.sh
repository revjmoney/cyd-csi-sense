#!/bin/sh
# CYD-CSI-SENSE by JMSCNC, Copyright (C) 2026 Rev. J. Money / JMSCNC (jmscnc.com). GPL-3.0-or-later, see NOTICE.md.
# Builds and runs the PC unit tests for src/common (no ESP32 needed).
set -e
cd "$(dirname "$0")/../.."
mkdir -p test/host/build
if [ -z "$CXX" ]; then
  if command -v g++ >/dev/null 2>&1; then CXX=g++; elif command -v clang++ >/dev/null 2>&1; then CXX=clang++; else CXX="python3 -m ziglang c++"; fi
fi
$CXX -std=gnu++17 -O2 -Wall -Wextra -Isrc/common src/common/csi_dsp.cpp src/common/sensing.cpp src/common/runtime.cpp test/host/test_dsp.cpp -o test/host/build/test_dsp -lm
./test/host/build/test_dsp
$CXX -std=gnu++17 -O2 -Wall -Wextra -Isrc/common src/common/csi_dsp.cpp src/common/perimeter.cpp src/common/perim_geom.cpp src/common/field.cpp src/common/bitbit.cpp test/host/test_perimeter.cpp -o test/host/build/test_perimeter -lm
./test/host/build/test_perimeter
$CXX -std=gnu++17 -O2 -Wall -Wextra -Isrc/common src/common/perim_geom.cpp test/host/test_geom.cpp -o test/host/build/test_geom -lm
./test/host/build/test_geom
$CXX -std=gnu++17 -O2 -Wall -Wextra -Isrc/common src/common/bitbit.cpp test/host/test_bitbit.cpp -o test/host/build/test_bitbit -lm
./test/host/build/test_bitbit
$CXX -std=gnu++17 -O2 -Wall -Wextra -Isrc/common src/common/bitbit.cpp src/common/tripwire_anim.cpp test/host/test_tripwire.cpp -o test/host/build/test_tripwire -lm
./test/host/build/test_tripwire
$CXX -std=gnu++17 -O2 -Wall -Wextra -Isrc/common src/common/csi_dsp.cpp src/common/perimeter.cpp src/common/perim_geom.cpp src/common/field.cpp src/common/bitbit.cpp src/common/tripwire_anim.cpp test/host/test_field.cpp -o test/host/build/test_field -lm
./test/host/build/test_field
# audit fixes: caps, JSON escape, helper rates, MapMorph glide, trip edges, wizard pairs
$CXX -std=gnu++17 -O2 -Wall -Wextra -Isrc/common src/common/csi_dsp.cpp src/common/perimeter.cpp src/common/perim_geom.cpp src/common/field.cpp src/common/field_map.cpp src/common/map_morph.cpp src/common/json_esc.cpp src/common/settings_validation.cpp test/host/test_audit_fixes.cpp -o test/host/build/test_audit_fixes -lm
./test/host/build/test_audit_fixes
# applyMetricLayout split + MapMorph move: same trace as before the split (golden file)
$CXX -std=gnu++17 -O2 -Wall -Wextra -Isrc/common -Itest/host src/common/csi_dsp.cpp src/common/perimeter.cpp src/common/perim_geom.cpp src/common/map_morph.cpp test/host/test_layout_golden.cpp -o test/host/build/test_layout_golden -lm
./test/host/build/test_layout_golden
# synthetic log generator for tools/csi_tool.py (optional)
$CXX -std=gnu++17 -O2 -Isrc/common src/common/csi_dsp.cpp src/common/sensing.cpp src/common/runtime.cpp test/host/sim_log.cpp -o test/host/build/sim_log -lm
# PERIMETER MODE simulator (6-8 node ring + walker) for tools/make_media.py
$CXX -std=gnu++17 -O2 -Wall -Isrc/common src/common/csi_dsp.cpp src/common/perimeter.cpp src/common/perim_geom.cpp src/common/field.cpp test/host/sim_perimeter.cpp -o test/host/build/sim_perimeter -lm

$CXX -std=gnu++17 -O2 -Wall -Wextra -Isrc/common src/common/runtime.cpp test/host/test_runtime.cpp -o test/host/build/test_runtime
./test/host/build/test_runtime
