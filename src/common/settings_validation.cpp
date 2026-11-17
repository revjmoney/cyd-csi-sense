// CYD-CSI-SENSE by JMSCNC. Copyright (C) 2026 Rev. J. Money / JMSCNC.
// SPDX-License-Identifier: GPL-3.0-or-later; keep attribution, see NOTICE.md.
#include "settings.h"
#include <string.h>
namespace csi {
const char* credentialsProblem(const Credentials& c) {
    if (!memchr(c.wifiSsid,0,sizeof(c.wifiSsid)) || !memchr(c.hotspotSsid,0,sizeof(c.hotspotSsid))) return "SSID too long";
    const char* pass[] = {c.wifiPass,c.hotspotPass,c.apPass,c.group};
    for (int i=0;i<4;i++) {
        if (!memchr(pass[i],0,65)) return "Passphrase too long (max 64)";
        size_t n=strlen(pass[i]);
        if (i<2 && n && (n<8 || n>63)) return "WiFi password: empty or 8-63 chars";
        if (i==2 && (n<8 || n>63)) return "Dashboard AP password: 8-63 chars";
        if (i==3 && (n<8 || n>64)) return "Group passphrase: 8-64 chars";
    }
    return nullptr;
}
}
