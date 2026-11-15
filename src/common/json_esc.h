// SPDX-License-Identifier: GPL-3.0-or-later
// CYD-CSI-SENSE by JMSCNC, Copyright (C) 2026 Rev. J. Money / JMSCNC (jmscnc.com).
// Licensed GPL-3.0-or-later; keep this attribution (GPLv3 section 7(b), see NOTICE.md).
// Tiny JSON string escaper for the dashboard (zone names, wizard messages). Portable,
// host-tested. Escapes " \ and control characters; other bytes (UTF-8) pass through.
#pragma once
#include <stddef.h>

namespace csi {

// Writes the escaped form of in (without surrounding quotes) into out, always
// NUL-terminated when n > 0. Never splits an escape sequence: if the next escaped
// character does not fit, output stops there. Returns the number of chars written.
size_t jsonEscape(char* out, size_t n, const char* in);

// Worst-case buffer for an input of len chars (every char -> \u00XX) plus NUL.
constexpr size_t jsonEscCap(size_t len) { return len * 6 + 1; }

}  // namespace csi
