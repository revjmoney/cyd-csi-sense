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

// ---- critters (field-test extras) ----
// Other 1-bit troublemakers that walk into the same wire, same posts / string / timing as
// the stick figure: a cat that bats the string, a raccoon that tumbles onto its back, and a
// ninja who sneaks in, hops, and still snags it. Procedural line / circle drawing.
enum Critter : uint8_t { CR_STICK = 0, CR_CAT = 1, CR_RACCOON = 2, CR_NINJA = 3, CR_COUNT = 4 };
const char* critterName(Critter c);
void critterScene(bitbit::BitFb& f, Critter c, uint32_t sceneMs);  // like animScene (>= animSceneMs() = snap)
// k-th pick of a run seeded with seed; never the same critter twice in a row.
Critter critterPick(uint32_t seed, uint32_t k);
// Random-critter sequence: critter A, half the alert words, critter B, the other half,
// snap; every loop picks new critters. seed 0 starts with the stick figure.
void seqFrameMix(bitbit::BitFb& out, bitbit::BitFb& scratchA, bitbit::BitFb& scratchB, uint32_t tMs, uint32_t seed);
uint32_t seqMixPeriodMs();
// Calm idle (disarmed): a sleeping critter with drifting "z"s, the wire slack and still.
void calmScene(bitbit::BitFb& f, uint32_t tMs, uint32_t seed);

// Stable header drawn on top of a frame (after transitions so it doesn't squash).
void chrome(bitbit::BitFb& f, uint8_t nodeNum);

// A word card (used by tests and the sequence). text may contain '\n'.
void wordCard(bitbit::BitFb& f, const char* text);

}  // namespace trip
}  // namespace csi

namespace csi {
namespace trip {
// 1-bit boot splash: JMSCNC wordmark cut in by a sweeping tool, a spinning stock, the
// tagline typed out, then the signal trace. Holds the last frame after kBootSplashMs.
constexpr uint32_t kBootSplashMs = 2400;
void bootSplash(bitbit::BitFb& f, uint32_t tMs, const char* version);
}  // namespace trip
}  // namespace csi
