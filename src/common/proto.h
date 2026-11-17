// SPDX-License-Identifier: GPL-3.0-or-later
// CYD-CSI-SENSE by JMSCNC, Copyright (C) 2026 Rev. J. Money / JMSCNC (jmscnc.com).
// Licensed GPL-3.0-or-later; keep this attribution (GPLv3 section 7(b), see NOTICE.md).
// ESP-NOW messages between the CYD and the helper, plus shared enums.
#pragma once
#include <stdint.h>
#include "csi_dsp.h"

namespace csi {

#define CSI_SENSE_VERSION "0.5.0"
#define CSI_SENSE_ATTRIB "CYD-CSI-SENSE by JMSCNC, Copyright (C) 2026 Rev. J. Money / JMSCNC (jmscnc.com)"

enum FieldMode : uint8_t { MODE_ROUTER = 0, MODE_HOTSPOT = 1, MODE_STANDALONE = 2, MODE_PERIMETER = 3, MODE_COUNT };
inline const char* modeName(uint8_t m) {
    return m == MODE_ROUTER ? "ROUTER" : m == MODE_HOTSPOT ? "HOTSPOT" : m == MODE_STANDALONE ? "STANDALONE"
         : m == MODE_PERIMETER ? "PERIMETER" : "?";
}
// link labels depend on the mode: in STANDALONE link 1 is CYD->helper (the CYD transmits)
inline const char* linkLabel(int id, uint8_t mode) {
    static const char* router[] = {"AP>CYD", "AP>HLP", "HLP>CYD"};
    static const char* alone[] = {"(none)", "CYD>HLP", "HLP>CYD"};
    if (id < 0 || id > 2) return "?";
    return mode == MODE_STANDALONE ? alone[id] : router[id];
}

constexpr uint32_t kMagic = 0x31495343;  // "CSI1" little-endian
constexpr uint8_t kProtoVer = 1;
enum MsgType : uint8_t { MSG_HELPER_FEAT = 1, MSG_CYD_CFG = 2 };

enum HelperFlags : uint8_t {
    HF_JOINED = 1,     // associated to the router / hotspot
    HF_PINGING = 2,
    HF_SOFTAP = 4,     // standalone soft-AP up
    HF_HAVE_BIN = 8,   // band/pd hold a fresh 10 Hz bin of the helper's receive link
};

struct __attribute__((packed)) HelperFeat {
    uint32_t magic;
    uint8_t type, ver, mode, flags;
    uint16_t seq;        // packet counter (100 Hz)
    uint16_t binSeq;     // increments once per 10 Hz bin
    uint8_t count;       // packets in the bin
    int8_t rssi;         // mean RSSI of the bin
    uint8_t channel;
    uint8_t apBssid[6];  // what the helper is listening to (router / hotspot BSSID)
    uint16_t pktRate;    // helper receive link, packets/s
    int16_t band[kBands];  // x 10000
    int16_t pd[kPdBands];  // x 10000 rad
};

struct __attribute__((packed)) CydCfg {
    uint32_t magic;
    uint8_t type, ver, mode, channel;
    uint8_t apBssid[6];
    uint16_t pingHz;
    uint32_t cfgId;      // changes whenever the CYD settings change; helper applies new ones
};

inline int16_t q16(float v) {
    float s = v * 10000.0f;
    return (int16_t)(s > 32767 ? 32767 : s < -32768 ? -32768 : s);
}
inline float dq16(int16_t v) { return v / 10000.0f; }

}  // namespace csi
