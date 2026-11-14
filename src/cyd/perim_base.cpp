// SPDX-License-Identifier: GPL-3.0-or-later
// CYD-CSI-SENSE by JMSCNC, Copyright (C) 2026 Rev. J. Money / JMSCNC (jmscnc.com).
// Licensed GPL-3.0-or-later; keep this attribution (GPLv3 section 7(b), see NOTICE.md).
#include "perim_base.h"

#include <Arduino.h>
#include <Preferences.h>
#include <esp_wifi.h>

#include "app_config.h"
#include "perim_node.h"

using namespace csi;
using namespace csi::perim;

namespace app {

static PerimMap* s_map;  // heap (~3 KB)
static SemaphoreHandle_t s_mux;
static bool s_active = false;
static uint16_t s_self;
static uint32_t s_group;

struct SavedPos { uint16_t id; int16_t x, y; };

static void savePositions() {
    SavedPos p[kMaxNodes];
    int n = 0;
    for (auto& m : s_map->nodes) if (m.used && m.placed) p[n++] = {m.id, m.x, m.y};
    Preferences pr;
    pr.begin("perimpos", false);
    pr.putBytes("pos", p, n * sizeof(SavedPos));
    pr.end();
}

static void loadPositions() {
    SavedPos p[kMaxNodes];
    Preferences pr;
    pr.begin("perimpos", true);
    size_t len = pr.getBytes("pos", p, sizeof(p));
    pr.end();
    for (size_t i = 0; i < len / sizeof(SavedPos); i++) {
        s_map->touchNode(p[i].id, 0, 0xff, 0, 0);  // known from last time: shown grey until heard
        s_map->place(p[i].id, p[i].x, p[i].y);
    }
}

static void onSummary(const PSummaryHead& h, const PEntry* e, uint32_t now) {
    xSemaphoreTake(s_mux, portMAX_DELAY);
    s_map->ingest(h, e, now);
    xSemaphoreGive(s_mux);
}

static void onBeacon(const PBeacon& b, uint32_t now) {  // WiFi task: keep it short
    if (xSemaphoreTake(s_mux, 0) != pdTRUE) return;
    s_map->touchNode(b.h.src, b.vbatMv, b.hops, b.flags, now);
    xSemaphoreGive(s_mux);
}

static void mapTask(void*) {
    TickType_t last = xTaskGetTickCount();
    for (;;) {
        vTaskDelayUntil(&last, pdMS_TO_TICKS(500));
        uint32_t now = millis();
        xSemaphoreTake(s_mux, portMAX_DELAY);
        s_map->touchNode(s_self, 0, 0, PF_BASE, now);
        s_map->update(now);
        xSemaphoreGive(s_mux);
    }
}

void perimBegin() {
    s_map = new PerimMap;
    s_mux = xSemaphoreCreateMutex();
    uint8_t mac[6];
    esp_read_mac(mac, ESP_MAC_WIFI_STA);
    s_self = nodeIdFromMac(mac);
    s_map->reset(s_self);
    loadPositions();
    NodeConfig nc;
    nc.isBase = true;
    nc.channel = CFG_PERIM_CHANNEL;
    nc.beaconHz = CFG_PERIM_BEACON_HZ;
    nc.lowPower = false;  // the base has a screen to run anyway
    nc.kSigma = CFG_PERIM_K;
    nc.group = CFG_PERIM_GROUP;
    nodeBegin(nc, onSummary, onBeacon, nullptr);
    s_group = nodeStats().group;
    xTaskCreatePinnedToCore(mapTask, "pmap", 4096, nullptr, 4, nullptr, 1);
    s_active = true;
}

bool perimActive() { return s_active; }

void perimCopy(PerimMap& out) {
    if (!s_active) return;
    xSemaphoreTake(s_mux, portMAX_DELAY);
    out = *s_map;
    xSemaphoreGive(s_mux);
}

void perimPlace(uint16_t id, int x, int y) {
    xSemaphoreTake(s_mux, portMAX_DELAY);
    s_map->place(id, x, y);
    savePositions();
    xSemaphoreGive(s_mux);
}

void perimRingLayout() {
    xSemaphoreTake(s_mux, portMAX_DELAY);
    s_map->unplaceAll();
    savePositions();
    xSemaphoreGive(s_mux);
}

void perimRebaseline() { nodeRebaseline(); }
uint16_t perimSelfId() { return s_self; }
uint32_t perimGroupId() { return s_group; }

}  // namespace app
