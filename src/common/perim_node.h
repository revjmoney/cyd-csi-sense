// SPDX-License-Identifier: GPL-3.0-or-later
// CYD-CSI-SENSE by JMSCNC, Copyright (C) 2026 Rev. J. Money / JMSCNC (jmscnc.com).
// Licensed GPL-3.0-or-later; keep this attribution (GPLv3 section 7(b), see NOTICE.md).
// PERIMETER MODE runtime on an ESP32 (helper/node build and the CYD base): radio, beacons,
// CSI per neighbour, summaries, relaying. The logic lives in perimeter.* (host-tested).
#pragma once
#include <Arduino.h>
#include <esp_now.h>

#include "perimeter.h"

namespace csi {
namespace perim {

struct NodeConfig {
    bool isBase = false;
    bool nodeBuild = false;
    uint8_t channel = 1;
    uint8_t beaconHz = 5;      // 2 in low-power
    bool lowPower = false;     // 80 MHz CPU, 2 Hz beacons, 1 s summaries, LED off
    int vbatPin = -1;          // ADC pin for battery voltage (-1 = off)
    float vbatDivider = 2.0f;  // resistor divider ratio
    float kSigma = 3.0f;       // per-link threshold (log-sd units)
    const char* group = "";
};

using SummarySink = void (*)(const PSummaryHead& h, const PEntry* e, uint32_t nowMs);
using BeaconSink = void (*)(const PBeacon& b, uint32_t nowMs);
using OtherEspNow = void (*)(const uint8_t* mac, const uint8_t* data, int len);

// Brings up promiscuous CSI + ESP-NOW on cfg.channel (WiFi must already be in STA or AP_STA
// mode on that channel). The base gets every summary (its own included) through onSummary.
void nodeBegin(const NodeConfig& cfg, SummarySink onSummary, BeaconSink onBeacon, OtherEspNow other);

struct NodeStats {
    uint16_t id;
    uint32_t group;
    uint8_t hops;
    int neighbors;
    uint16_t vbatMv;
    uint32_t beaconsTx, summariesTx, relayed, rejected, csi, dropped;
};
NodeStats nodeStats();
// copies the neighbour table plus each link's score / rate (for status output and the UI)
struct LinkView { uint16_t id; float score, rssi, rate; bool calibrated; uint8_t hops; uint16_t vbat; };
int nodeLinks(LinkView* out, int max);
void nodeRebaseline();
uint16_t readVbatMv(int pin, float divider);

}  // namespace perim
}  // namespace csi
