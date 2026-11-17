// SPDX-License-Identifier: GPL-3.0-or-later
// CYD-CSI-SENSE by JMSCNC, Copyright (C) 2026 Rev. J. Money / JMSCNC (jmscnc.com).
// Licensed GPL-3.0-or-later; keep this attribution (GPLv3 section 7(b), see NOTICE.md).
//
// Portions adapted from Espressif esp-csi (https://github.com/espressif/esp-csi),
// examples/get-started/csi_recv_router and csi_send:
//   SPDX-FileCopyrightText: Espressif Systems (Shanghai) CO LTD
//   SPDX-License-Identifier: Apache-2.0
// (LLTF-only CSI configuration, the fixed-rate ping session to the gateway, and the
//  ESP-NOW broadcast peer + PHY rate setup.) Changes: Arduino-ESP32 wrapper, queue hand-off,
//  MAC-to-link filter, channel filter off so neighbouring subcarriers stay independent.
#include "runtime.h"
#include "csi_radio.h"

#include <string.h>

#include "lwip/ip_addr.h"
#include "ping/ping_sock.h"

namespace csi {

static QueueHandle_t s_q = nullptr;
static CsiLinkFilter s_filter = nullptr;
static volatile uint32_t s_dropped = 0, s_seen = 0;
static esp_ping_handle_t s_ping = nullptr;

static void csiCb(void*, wifi_csi_info_t* info) {
    if (!info || !info->buf || info->len < 128 || !s_filter) return;
    int link = s_filter(info->mac);
    if (link < 0) return;
    s_seen++;
    RawCsi r;
    r.link = (uint8_t)link;
    memcpy(r.mac, info->mac, 6);
    const wifi_pkt_rx_ctrl_t& rx = info->rx_ctrl;
    r.rssi = rx.rssi;
    r.noise = rx.noise_floor;
    r.channel = rx.channel;
    r.secondary = rx.secondary_channel;
    r.rate = rx.rate;
    r.sigMode = rx.sig_mode;
    r.mcs = rx.mcs;
    r.cwb = rx.cwb;
    r.fwi = info->first_word_invalid;
    r.localTs = rx.timestamp;
    r.ms = millis();
    r.len = 128;
    memcpy(r.buf, info->buf, 128);
    if (xQueueSend(s_q, &r, 0) != pdTRUE) s_dropped++;
}

static void promiscCb(void*, wifi_promiscuous_pkt_type_t) {}  // CSI arrives via csiCb

void radioCsiStart(QueueHandle_t q, CsiLinkFilter filter) {
    s_q = q;
    s_filter = filter;
    // esp-csi csi_recv_router: "only LLTF sub-carriers are selected" for router compatibility
    wifi_csi_config_t cfg = {};
    cfg.lltf_en = true;
    cfg.htltf_en = false;
    cfg.stbc_htltf2_en = false;
    cfg.ltf_merge_en = false;
    cfg.channel_filter_en = false;  // keep adjacent subcarriers independent for the phase-difference features
    cfg.manu_scale = false;
    cfg.shift = 0;
    ESP_ERROR_CHECK(esp_wifi_set_csi_config(&cfg));
    ESP_ERROR_CHECK(esp_wifi_set_csi_rx_cb(csiCb, nullptr));
    ESP_ERROR_CHECK(esp_wifi_set_csi(true));
}

uint32_t radioCsiDropped() { return s_dropped; }
uint32_t radioCsiSeen() { return s_seen; }

void radioPromiscuous(bool on) {
    if (on) {
        wifi_promiscuous_filter_t f = {WIFI_PROMIS_FILTER_MASK_MGMT | WIFI_PROMIS_FILTER_MASK_DATA};
        esp_wifi_set_promiscuous_filter(&f);
        esp_wifi_set_promiscuous_rx_cb(promiscCb);
    }
    esp_wifi_set_promiscuous(on);
}

void radioSetChannel(uint8_t ch) { esp_wifi_set_channel(ch, WIFI_SECOND_CHAN_NONE); }

uint8_t radioChannel() {
    uint8_t p = 0;
    wifi_second_chan_t s;
    esp_wifi_get_channel(&p, &s);
    return p;
}

// esp-csi csi_recv_router: wifi_ping_router_start()
bool radioPingStart(uint32_t gatewayIp, uint16_t hz) {
    radioPingStop();
    if (!gatewayIp || hz == 0) return false;
    if (hz > 100) hz = 100;
    esp_ping_config_t pc = ESP_PING_DEFAULT_CONFIG();
    pc.count = ESP_PING_COUNT_INFINITE;
    pc.interval_ms = 1000 / hz;
    pc.timeout_ms = 1000;
    pc.data_size = 1;
    pc.task_stack_size = runtime::pingStackBytes();
    pc.target_addr.type = IPADDR_TYPE_V4;
    pc.target_addr.u_addr.ip4.addr = gatewayIp;
    esp_ping_callbacks_t cbs = {};
    if (esp_ping_new_session(&pc, &cbs, &s_ping) != ESP_OK) { s_ping = nullptr; return false; }
    esp_ping_start(s_ping);
    return true;
}

void radioPingStop() {
    if (!s_ping) return;
    esp_ping_stop(s_ping);
    esp_ping_delete_session(s_ping);
    s_ping = nullptr;
}

bool radioPinging() { return s_ping != nullptr; }

static const uint8_t kBcast[6] = {0xff, 0xff, 0xff, 0xff, 0xff, 0xff};

// esp-csi csi_send: broadcast peer, HT MCS0 rate so the receiver also gets a clean LLTF
bool radioEspNowStart(esp_now_recv_cb_t cb) {
    if (esp_now_init() != ESP_OK) return false;
    esp_wifi_config_espnow_rate(WIFI_IF_STA, WIFI_PHY_RATE_MCS0_SGI);
    esp_now_peer_info_t peer = {};
    memcpy(peer.peer_addr, kBcast, 6);
    peer.channel = 0;  // current channel
    peer.ifidx = WIFI_IF_STA;
    peer.encrypt = false;
    if (!esp_now_is_peer_exist(kBcast) && esp_now_add_peer(&peer) != ESP_OK) return false;
    if (cb) esp_now_register_recv_cb(cb);
    return true;
}

bool radioEspNowBroadcast(const void* data, size_t len) {
    return esp_now_send(kBcast, (const uint8_t*)data, len) == ESP_OK;
}

// ---- passive beacon scan: hop channels in promiscuous mode, parse beacon SSIDs ----
static ApSeen* s_scan = nullptr;
static volatile int s_scanN = 0;
static int s_scanMax = 0;
static portMUX_TYPE s_scanMux = portMUX_INITIALIZER_UNLOCKED;

static void scanCb(void* buf, wifi_promiscuous_pkt_type_t type) {
    if (type != WIFI_PKT_MGMT) return;
    const wifi_promiscuous_pkt_t* p = (const wifi_promiscuous_pkt_t*)buf;
    const uint8_t* f = p->payload;
    int len = p->rx_ctrl.sig_len;
    if (len < 38 || ((f[0] >> 4) & 0xF) != 8) return;  // beacons only
    const uint8_t* bssid = f + 16;
    portENTER_CRITICAL(&s_scanMux);
    int i = 0;
    for (; i < s_scanN; i++) if (memcmp(s_scan[i].bssid, bssid, 6) == 0) break;
    if (i == s_scanN && s_scanN < s_scanMax) {
        ApSeen& a = s_scan[s_scanN++];
        memset(&a, 0, sizeof(a));
        memcpy(a.bssid, bssid, 6);
        a.rssi = -127;
        // first information element after 24 header + 12 fixed bytes is normally the SSID
        if (f[36] == 0 && f[37] <= 32 && 38 + f[37] <= len) memcpy(a.ssid, f + 38, f[37]);
        if (!a.ssid[0]) strcpy(a.ssid, "(hidden)");
        a.channel = p->rx_ctrl.channel;
    }
    if (i < s_scanN && p->rx_ctrl.rssi > s_scan[i].rssi) { s_scan[i].rssi = p->rx_ctrl.rssi; s_scan[i].channel = p->rx_ctrl.channel; }
    portEXIT_CRITICAL(&s_scanMux);
}

int radioBeaconScan(ApSeen* out, int max, uint32_t dwellMs) {
    uint8_t keep = radioChannel();
    s_scan = out;
    s_scanMax = max;
    s_scanN = 0;
    wifi_promiscuous_filter_t f = {WIFI_PROMIS_FILTER_MASK_MGMT | WIFI_PROMIS_FILTER_MASK_DATA};
    esp_wifi_set_promiscuous_filter(&f);
    esp_wifi_set_promiscuous_rx_cb(scanCb);
    esp_wifi_set_promiscuous(true);
    for (uint8_t ch = 1; ch <= 13; ch++) {
        esp_wifi_set_channel(ch, WIFI_SECOND_CHAN_NONE);
        delay(dwellMs);
    }
    esp_wifi_set_promiscuous_rx_cb(promiscCb);
    radioSetChannel(keep);
    int n = s_scanN;
    s_scan = nullptr;
    for (int i = 1; i < n; i++)  // strongest first
        for (int j = i; j > 0 && out[j].rssi > out[j - 1].rssi; j--) { ApSeen t = out[j]; out[j] = out[j - 1]; out[j - 1] = t; }
    return n;
}

}  // namespace csi
