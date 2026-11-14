// SPDX-License-Identifier: GPL-3.0-or-later
// CYD-CSI-SENSE by JMSCNC, Copyright (C) 2026 Rev. J. Money / JMSCNC (jmscnc.com).
// Licensed GPL-3.0-or-later; keep this attribution (GPLv3 section 7(b), see NOTICE.md).
//
// Procedural 1-bit tripwire stick-figure animation and the tripped-alert word
// cycle (English / German / Spanish / EL WARNO / DE LA ALARMO NO QUIETO!).
// The figure is drawn from a small joint-angle keyframe table with line
// primitives; the string is a polyline / quadratic bezier. Portable (host-tested).
// Transitions (CRT, blinds, pixel, glitch, wipe, iris) come from bitbit, adapted
// from LFD3K-SM by Rev. J. Money / JMSCNC (jmscnc.com), GPL-3.0-or-later.
#pragma once
#include <stdint.h>
#include "bitbit.h"

namespace csi {
namespace trip {

// Scene only: stick figure, posts, tripwire string, ground. Time is milliseconds
// into the walk / catch / stumble / snap scene (wraps at tripAnimSceneMs()).
void animScene(bitbit::BitFb& f, uint32_t sceneMs);
uint32_t animSceneMs();

// Alert words in the cycle, including a multi-line last phrase ("\n" separates).
int alertCount();
const char* alertWord(int i);  // may contain '\n'

// Full tripped sequence: walk-in, shin catches the wire, stumble, then every
// alert word blinks in and out with a varied transition (never a hard cut). The
// switch between the figure and the text also uses a transition. Loops.
// scratchA / scratchB must be the same size as out (used during transitions).
void seqFrame(bitbit::BitFb& out, bitbit::BitFb& scratchA, bitbit::BitFb& scratchB, uint32_t tMs);
uint32_t seqPeriodMs();

// Stable header drawn on top of a frame (after transitions so it doesn't squash).
void chrome(bitbit::BitFb& f, uint8_t nodeNum);

// A word card (used by tests and the sequence). text may contain '\n'.
void wordCard(bitbit::BitFb& f, const char* text);

}  // namespace trip
}  // namespace csi
