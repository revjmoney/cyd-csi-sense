// SPDX-License-Identifier: GPL-3.0-or-later
// CYD-CSI-SENSE by JMSCNC, Copyright (C) 2026 Rev. J. Money / JMSCNC (jmscnc.com).
// Licensed GPL-3.0-or-later; keep this attribution (GPLv3 section 7(b), see NOTICE.md).
#include "json_esc.h"

#include <stdio.h>
#include <string.h>

namespace csi {

size_t jsonEscape(char* out, size_t n, const char* in) {
    if (!out || n == 0) return 0;
    size_t o = 0;
    for (const unsigned char* p = (const unsigned char*)(in ? in : ""); *p; p++) {
        char esc[8];
        size_t k;
        unsigned char c = *p;
        if (c == '"' || c == '\\') { esc[0] = '\\'; esc[1] = (char)c; k = 2; }
        else if (c == '\n') { memcpy(esc, "\\n", 2); k = 2; }
        else if (c == '\r') { memcpy(esc, "\\r", 2); k = 2; }
        else if (c == '\t') { memcpy(esc, "\\t", 2); k = 2; }
        else if (c < 0x20 || c == 0x7f) { snprintf(esc, sizeof(esc), "\\u%04x", c); k = 6; }
        else { esc[0] = (char)c; k = 1; }
        if (o + k >= n) break;  // keep room for the NUL, never split an escape
        memcpy(out + o, esc, k);
        o += k;
    }
    out[o] = 0;
    return o;
}

}  // namespace csi
