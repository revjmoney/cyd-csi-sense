// SPDX-License-Identifier: GPL-3.0-or-later
// CYD-CSI-SENSE by JMSCNC, Copyright (C) 2026 Rev. J. Money / JMSCNC (jmscnc.com).
// Licensed GPL-3.0-or-later; keep this attribution (GPLv3 section 7(b), see NOTICE.md).
#pragma once
namespace ui {
void splash();     // boot / about screen with the JMSCNC attribution
void begin();
void loop();       // call often; redraws at ~10 fps and handles touch
}
