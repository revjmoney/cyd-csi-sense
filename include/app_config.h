// SPDX-License-Identifier: GPL-3.0-or-later
// CYD-CSI-SENSE by JMSCNC, Copyright (C) 2026 Rev. J. Money / JMSCNC (jmscnc.com).
// Licensed GPL-3.0-or-later; keep this attribution (GPLv3 section 7(b), see NOTICE.md).
// Pulls in include/csi_config.h when present (local, gitignored), else the example defaults.
#pragma once
#if __has_include("csi_config.h")
#include "csi_config.h"
#else
#include "csi_config.example.h"
#endif

// defaults for settings added after your csi_config.h was made (copy them over to change)
#ifndef CFG_PERIM_GROUP
#define CFG_PERIM_GROUP "change-me-jmscnc"
#endif
#ifndef CFG_PERIM_CHANNEL
#define CFG_PERIM_CHANNEL 1
#endif
#ifndef CFG_PERIM_BEACON_HZ
#define CFG_PERIM_BEACON_HZ 5
#endif
#ifndef CFG_PERIM_LOW_POWER
#define CFG_PERIM_LOW_POWER 0
#endif
#ifndef CFG_PERIM_K
#define CFG_PERIM_K 3.0f
#endif
#ifndef CFG_NODE_VBAT_PIN
#define CFG_NODE_VBAT_PIN -1
#endif
#ifndef CFG_NODE_VBAT_DIVIDER
#define CFG_NODE_VBAT_DIVIDER 2.0f
#endif
