// SPDX-License-Identifier: GPL-3.0-or-later
// CYD-CSI-SENSE by JMSCNC, Copyright (C) 2026 Rev. J. Money / JMSCNC (jmscnc.com).
// Licensed GPL-3.0-or-later; keep this attribution (GPLv3 section 7(b), see NOTICE.md).
// Pulls in include/config.h when present (local, gitignored), else the example defaults.
#pragma once
#if __has_include("config.h")
#include "config.h"
#else
#include "config.example.h"
#endif
