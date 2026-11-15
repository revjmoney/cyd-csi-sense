// SPDX-License-Identifier: GPL-3.0-or-later
// CYD-CSI-SENSE by JMSCNC, Copyright (C) 2026 Rev. J. Money / JMSCNC (jmscnc.com).
// Licensed GPL-3.0-or-later; keep this attribution (GPLv3 section 7(b), see NOTICE.md).
// FIELD tab on the master CYD: ARM / TEST / HEALTH / CAL wizard / LOG, plus the full-screen
// daylight test mode (max backlight, big high-contrast readouts, optional inverted theme).
#pragma once
namespace ui {
void fieldUiDraw(bool full);           // FIELD tab body (below the tabs + status line)
bool fieldUiTouch(int x, int y);       // returns true when a full redraw is needed
bool fieldUiFullscreen();              // daylight test mode owns the whole panel
void fieldUiFullscreenLoop(bool tapped, int x, int y);
}
