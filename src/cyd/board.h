// SPDX-License-Identifier: GPL-3.0-or-later
// CYD-CSI-SENSE by JMSCNC, Copyright (C) 2026 Rev. J. Money / JMSCNC (jmscnc.com).
// Licensed GPL-3.0-or-later; keep this attribution (GPLv3 section 7(b), see NOTICE.md).
// ESP32-2432S028R ("Cheap Yellow Display") panel + touch.
// Adapted from JMSCNC's CYD-SINGLE-CELL-PET src/board.h (same author, GPL-3.0-or-later).
#pragma once
#define LGFX_USE_V1
#include <LovyanGFX.hpp>

extern lgfx::LGFX_Device tft;

const char* boardInit(uint8_t rotation, uint32_t spiHz);  // "ILI9341" or "ST7789"
bool boardTouch(int& x, int& y);

// All normal screens share the original layout; presentation selects color or static 1-bit.
lgfx::LovyanGFX& uiSurface();
bool boardUiMonochrome();
bool boardBeginUiFrame(bool monochrome);
void boardEndUiFrame();
void boardSkipUiFrame();
void boardCancelUiFrame();

void boardPushUiSprite(lgfx::LGFX_Sprite& sprite,int x,int y,int scaleX=1,int scaleY=1);

// One shared fixed transfer tile for every display path (four 320-pixel rows).
constexpr int kBoardScanRows=4;
uint16_t* boardScanBuffer();
