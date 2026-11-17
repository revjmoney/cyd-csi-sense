// SPDX-License-Identifier: GPL-3.0-or-later
// CYD-CSI-SENSE by JMSCNC, Copyright (C) 2026 Rev. J. Money / JMSCNC (jmscnc.com).
// Licensed GPL-3.0-or-later; keep this attribution (GPLv3 section 7(b), see NOTICE.md).
// PERIMETER MODE runtime on an ESP32 (helper/node build and the CYD base): radio, beacons,
// CSI per neighbour, summaries, relaying. The logic lives in perimeter.* (host-tested).
#pragma once
// Plain C++ interface: radio and Arduino dependencies belong in perim_node.cpp.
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
    uint8_t nodeNum = 0;     // 0 = unassigned; persisted
    uint32_t joinSeq = 0;    // 0 = unassigned; persisted
    bool hasDisplay = false;
    bool displayOn = true;
};

using SummarySink = void (*)(const PSummaryHead& h, const PEntry* e, uint32_t nowMs);
using BeaconSink = void (*)(const PBeacon& b, uint32_t nowMs);
using OtherEspNow = void (*)(const uint8_t* mac, const uint8_t* data, int len);
using RoleSink = void (*)(bool isMaster, uint8_t nodeNum, uint32_t joinSeq);
using DispSink = void (*)(bool on);
using IdentSink = void (*)(uint8_t nodeNum, uint32_t joinSeq);  // persist numbering

// Brings up promiscuous CSI + ESP-NOW on cfg.channel (WiFi must already be in STA or AP_STA
// mode on that channel). The master/base gets every summary (its own included) through onSummary.
void nodeBegin(const NodeConfig& cfg, SummarySink onSummary, BeaconSink onBeacon, OtherEspNow other,
               RoleSink onRole = nullptr, DispSink onDisp = nullptr, IdentSink onIdent = nullptr);

struct NodeStats {
    uint16_t id;
    uint32_t group;
    uint8_t hops;
    int neighbors;
    uint16_t vbatMv;
    uint32_t beaconsTx, summariesTx, relayed, rejected, csi, dropped;
    uint8_t nodeNum;
    uint32_t joinSeq;
    bool isMaster, displayOn, hasDisplay;
};
NodeStats nodeStats();
// copies the neighbour table plus each link's score / rate (for status output and the UI)
struct LinkView { uint16_t id; float score, rssi, rate; bool calibrated; uint8_t hops; uint16_t vbat; };
int nodeLinks(LinkView* out, int max);
void nodeRebaseline();
uint16_t readVbatMv(int pin, float divider);
bool nodeIsMaster();
uint8_t nodeNumber();
uint32_t nodeJoinSeq();
uint16_t nodeMasterId();
bool nodeDisplayOn();
void nodeSetDisplay(bool on);                 // local, persisted by DispSink
void nodeSendDisplay(uint16_t target, bool on);  // 0 = all nodes; master broadcasts PC_DISP
const ClusterElect& nodeElect();

// Cached master layout (flooded PT_LAYOUT). Positions are centimetres relative
// to node 1; layout bearing is not a sensing direction.
struct LayoutCache {
    bool valid = false;
    uint16_t seq = 0, originId = 0;
    float bearingDeg = 0;
    RangeModel range;
    Units units = UNIT_M;  // master's units (local display units may differ)
    int n = 0;
    struct Row { uint16_t id; int16_t xcm, ycm; uint8_t nodeNum; } nodes[kMaxNodes];
};
bool nodeCopyLayout(LayoutCache& out);
void nodeSendLayout(const PLayoutHead& h, const PLayoutNode* nodes, int n);
void nodeSetOrient(float deg);   // local antenna / screen offset, persisted
float nodeOrient();
void nodeSetUnits(Units u);      // local display units, persisted
Units nodeUnits();

// ---- field-test features ----
// Master state (PT_STATE) as last heard; the master caches its own copy when it sends.
struct StateCache {
    bool valid = false;
    uint32_t rxMs = 0;
    PState s = {};
};
bool nodeCopyState(StateCache& out);           // false when never heard
bool nodeStateFresh(uint32_t nowMs, uint32_t maxAgeMs = 6000);
void nodeSendState(const PState& s);           // master: seal + flood; header filled here
using HealthSink = void (*)(const PHealth& h, uint32_t nowMs);   // master: node health (sink task)
using AlertSink = void (*)(uint8_t alertKind, const PState& s);  // any node: new alert (WiFi task, keep short)
using OutSink = void (*)(int pin, uint8_t kind, bool activeLow, uint16_t mask);  // PC_OUT for us (WiFi task)
void nodeSetFieldHooks(HealthSink onHealth, AlertSink onAlert, OutSink onOut);
void nodeSetOutInfo(int pin, uint8_t kind, bool activeLow);      // reported in PT_HEALTH
void nodeSendOut(uint16_t target, int pin, uint8_t kind, bool activeLow, uint16_t mask);
int nodeBestRssi();                             // strongest neighbour RSSI, 0 = none

}  // namespace perim
}  // namespace csi
