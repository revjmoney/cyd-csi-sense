// SPDX-License-Identifier: GPL-3.0-or-later
// CYD-CSI-SENSE by JMSCNC, Copyright (C) 2026 Rev. J. Money / JMSCNC (jmscnc.com).
// Licensed GPL-3.0-or-later; keep this attribution (GPLv3 section 7(b), see NOTICE.md).
//
// 1-bit retro screens for a CYD perimeter node (and the master's retro theme).
// Drawing and CRT / blinds / pixel / glitch transitions are adapted from LFD3K-SM
// by Rev. J. Money / JMSCNC (jmscnc.com), GPL-3.0-or-later. Scanline / phosphor
// presentation follows Axis Micro BBS CRT screens (same author, GPL-3.0-or-later).
#pragma once
#include <stdint.h>
#include "bitbit.h"

namespace ui {

// 160x120 1-bit working buffer, blitted 2x to the 320x240 panel in amber on black
// with animated scanlines.
void nodeUiBegin();
void nodeUiSetEnabled(bool on);  // backlight / display off
bool nodeUiEnabled();
void nodeUiDisplayTest(bool color);
void nodeUiLoop();  // follower CYD: full-screen node display, always moving

// Master retro theme: draw a 1-bit HUD (or setup) frame, optional CRT transition.
enum RetroScreen { RETRO_HUD, RETRO_SETUP };
void retroRelease(); // reset unused retro frame state when color mode resumes
void retroCapture();                  // snapshot the current 1-bit frame as transition "from"
void retroPresent(csi::bitbit::BitTrans tr);  // start a transition into the next drawn frame
bool retroBusy();                     // a transition is still running
void retroBlit();                     // push the current (or transitioning) frame to the panel

// Access the 160x120 working buffer (draw, then retroBlit / used by nodeUiLoop).
csi::bitbit::BitFb& retroFb();
void retroClear();

// Shared decorative bits (LFD3K-SM style breathing bar, walking "critter" mascot).
void retroMascot(csi::bitbit::BitFb& f, int x, int y, uint32_t nowMs);
void retroScanlineCrawl(csi::bitbit::BitFb& f, uint32_t nowMs);

// Draw one frame of the tripwire stick-figure / alert-word sequence into retroFb().
void retroTripSeq(uint32_t tMs);
// Same, with a random critter (stick figure / cat / raccoon / ninja) per half-cycle.
void retroTripSeqMix(uint32_t tMs, uint32_t seed);
// Sunlight-friendly inverted 1-bit palette (black pixels on white) for every retro blit.
void retroSetInvert(bool inv);
// 1-bit animated boot splash (JMSCNC wordmark + tagline). Frees its sprite afterwards
// when nothing else had started the 1-bit renderer.
void retroBootSplash(uint32_t durMs);

}  // namespace ui
