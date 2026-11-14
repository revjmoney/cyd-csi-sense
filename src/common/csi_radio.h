// SPDX-License-Identifier: GPL-3.0-or-later
// CYD-CSI-SENSE by JMSCNC, Copyright (C) 2026 Rev. J. Money / JMSCNC (jmscnc.com).
// Licensed GPL-3.0-or-later; keep this attribution (GPLv3 section 7(b), see NOTICE.md).
// WiFi / CSI / ESP-NOW / ping plumbing shared by both boards (Arduino-ESP32 2.0.x, IDF 4.4).
#pragma once
#include <Arduino.h>
#include <esp_now.h>
#include <esp_wifi.h>
#include <freertos/FreeRTOS.h>
#include <freertos/queue.h>

namespace csi {

// One captured CSI packet, copied out of the WiFi task (keep it small: queue depth x size).
struct RawCsi {
    uint8_t link;          // LinkId decided by the filter
    uint8_t mac[6];
    int8_t rssi;
    int8_t noise;
    uint8_t channel, secondary, rate, sigMode, mcs, cwb, fwi;
    uint32_t localTs;      // rx_ctrl.timestamp (us)
    uint32_t ms;           // millis() at capture
    uint16_t len;
    int8_t buf[128];       // LLTF only
};

// returns the link id for a source MAC, or -1 to ignore the packet. Runs in the WiFi task.
using CsiLinkFilter = int (*)(const uint8_t* mac);

void radioCsiStart(QueueHandle_t q, CsiLinkFilter filter);
uint32_t radioCsiDropped();
uint32_t radioCsiSeen();
void radioPromiscuous(bool on);
void radioSetChannel(uint8_t ch);
uint8_t radioChannel();

bool radioPingStart(uint32_t gatewayIp, uint16_t hz);
void radioPingStop();
bool radioPinging();

bool radioEspNowStart(esp_now_recv_cb_t cb);
bool radioEspNowBroadcast(const void* data, size_t len);

// passive beacon scan (keeps promiscuous mode, hops 1..13). Fills up to max APs, strongest first.
struct ApSeen { uint8_t bssid[6]; char ssid[33]; uint8_t channel; int8_t rssi; };
int radioBeaconScan(ApSeen* out, int max, uint32_t dwellMs = 220);

}  // namespace csi
