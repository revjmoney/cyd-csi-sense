// SPDX-License-Identifier: GPL-3.0-or-later
// CYD-CSI-SENSE by JMSCNC, Copyright (C) 2026 Rev. J. Money / JMSCNC (jmscnc.com).
// Licensed GPL-3.0-or-later; keep this attribution (GPLv3 section 7(b), see NOTICE.md).
#include "perim_node.h"

#include <WiFi.h>
#include <esp_wifi.h>
#include <string.h>

#include "csi_dsp.h"
#include "csi_radio.h"

namespace csi {
namespace perim {

static NodeConfig C;
static GroupKey s_key;
static uint16_t s_id;
static SummarySink s_onSummary;
static BeaconSink s_onBeacon;
static OtherEspNow s_other;
static portMUX_TYPE s_mux = portMUX_INITIALIZER_UNLOCKED;  // neighbour table + dedupe
static NeighborTable s_nt;
static Dedupe s_dd;
static PerimLink* s_links;  // heap, kMaxNbr
static QueueHandle_t s_csiQ, s_relayQ, s_sumQ;
static volatile uint16_t s_vbat = 0;
static volatile bool s_rebase = false;
static volatile uint32_t s_beaconsTx = 0, s_sumTx = 0, s_relayed = 0, s_rejected = 0;
static uint32_t s_resetMask = 0;  // slots (re)assigned in the WiFi task, reset in the CSI task

struct Frame { uint16_t len; uint8_t buf[summarySize(kMaxEntries)]; };

uint16_t readVbatMv(int pin, float divider) {
    if (pin < 0) return 0;
    uint32_t mv = 0;
    for (int i = 0; i < 8; i++) mv += analogReadMilliVolts(pin);
    return (uint16_t)(mv / 8 * divider);
}

// WiFi task: which neighbour slot does this CSI packet belong to?
static int csiFilter(const uint8_t* mac) {
    portENTER_CRITICAL(&s_mux);
    int s = s_nt.find(mac);
    portEXIT_CRITICAL(&s_mux);
    return s;
}

static void onEspNow(const uint8_t* mac, const uint8_t* data, int len) {
    if (len < 2 || data[0] != (kMagicP & 0xff) || data[1] != (kMagicP >> 8)) {
        if (s_other) s_other(mac, data, len);
        return;
    }
    uint8_t type = openFrame(data, len, s_key);
    if (!type) { s_rejected++; return; }
    uint32_t now = millis();
    if (type == PT_BEACON) {
        PBeacon b;
        memcpy(&b, data, sizeof(b));
        if (b.h.src == s_id) return;
        bool nw = false;
        portENTER_CRITICAL(&s_mux);
        int slot = s_nt.find(mac);
        float rssi = slot >= 0 ? s_nt.n[slot].rssi : -70;
        slot = s_nt.upsert(mac, b, rssi, now, &nw);
        if (slot >= 0 && nw) s_resetMask |= 1u << slot;
        portEXIT_CRITICAL(&s_mux);
        if (s_onBeacon) s_onBeacon(b, now);
        return;
    }
    PSummaryHead h;
    memcpy(&h, data, sizeof(h));
    if (h.orig == s_id) return;
    portENTER_CRITICAL(&s_mux);
    bool dup = s_dd.seen(h.orig, h.seq);
    uint8_t myHops = s_nt.hopsToBase(C.isBase);
    portEXIT_CRITICAL(&s_mux);
    if (dup) return;
    Frame f;
    f.len = (uint16_t)len;
    memcpy(f.buf, data, len);
    if (C.isBase) xQueueSend(s_sumQ, &f, 0);
    if (shouldRelay(C.isBase, myHops, h.txHops, h.ttl)) {
        PSummaryHead* ph = (PSummaryHead*)f.buf;
        ph->ttl--;
        ph->h.src = s_id;
        ph->txHops = myHops;
        sealFrame(f.buf, f.len, s_key);
        xQueueSend(s_relayQ, &f, 0);
    }
}

static void beaconTask(void*) {
    PBeacon b = {};
    b.h = {kMagicP, kPVer, PT_BEACON, s_key.id, s_id};
    TickType_t last = xTaskGetTickCount();
    for (;;) {
        uint8_t hz = C.lowPower ? 2 : (C.beaconHz < 1 ? 1 : C.beaconHz > 20 ? 20 : C.beaconHz);
        // +-10% jitter so neighbours don't stay in lock-step and collide forever
        uint32_t ms = 1000 / hz;
        ms = ms * 9 / 10 + esp_random() % (ms / 5 + 1);
        vTaskDelayUntil(&last, pdMS_TO_TICKS(ms));
        b.seq++;
        b.flags = (C.isBase ? PF_BASE : 0) | (C.lowPower ? PF_LOWPOWER : 0) | (C.nodeBuild ? PF_NODE_BUILD : 0);
        portENTER_CRITICAL(&s_mux);
        b.hops = s_nt.hopsToBase(C.isBase);
        b.nNbr = (uint8_t)s_nt.count();
        portEXIT_CRITICAL(&s_mux);
        b.vbatMv = s_vbat;
        b.hz = hz;
        sealFrame((uint8_t*)&b, sizeof(b), s_key);
        if (radioEspNowBroadcast(&b, sizeof(b))) s_beaconsTx++;
    }
}

static void relayTask(void*) {
    Frame f;
    for (;;) {
        if (xQueueReceive(s_relayQ, &f, portMAX_DELAY) != pdTRUE) continue;
        vTaskDelay(pdMS_TO_TICKS(3 + esp_random() % 18));  // de-synchronise relays
        if (radioEspNowBroadcast(f.buf, f.len)) s_relayed++;
    }
}

// CSI per neighbour -> PerimLink; every 0.5 s (1 s low-power) a summary goes out
static void csiTask(void*) {
    RawCsi r;
    PacketFeatures pf;
    uint32_t nextSum = millis() + 1000, nextVbat = 0;
    uint16_t seq = 0;
    for (;;) {
        if (xQueueReceive(s_csiQ, &r, pdMS_TO_TICKS(20)) == pdTRUE) {
            if (r.link < kMaxNbr && extractLltf(r.buf, r.len, r.fwi, pf)) {
                portENTER_CRITICAL(&s_mux);
                uint32_t m = s_resetMask;
                s_resetMask = 0;
                if (s_nt.n[r.link].used) s_nt.n[r.link].rssi += 0.1f * (r.rssi - s_nt.n[r.link].rssi);
                portEXIT_CRITICAL(&s_mux);
                for (int i = 0; i < kMaxNbr; i++) if (m & (1u << i)) { s_links[i].reset(); s_links[i].k = C.kSigma; }
                s_links[r.link].push(pf, r.rssi, r.ms);
            }
        }
        uint32_t now = millis();
        if (now >= nextVbat) { nextVbat = now + 10000; s_vbat = readVbatMv(C.vbatPin, C.vbatDivider); }
        if ((int32_t)(now - nextSum) < 0) continue;
        nextSum = now + (C.lowPower ? 1000 : 500);
        if (s_rebase) {
            s_rebase = false;
            for (int i = 0; i < kMaxNbr; i++) { s_links[i].reset(); s_links[i].k = C.kSigma; }
        }
        Frame f;
        PSummaryHead h = {};
        h.h = {kMagicP, kPVer, PT_SUMMARY, s_key.id, s_id};
        h.orig = s_id;
        h.seq = ++seq;
        h.ttl = kTtl;
        h.vbatMv = s_vbat;
        h.flags = (C.isBase ? PF_BASE : 0) | (C.lowPower ? PF_LOWPOWER : 0);
        PEntry* e = (PEntry*)(f.buf + sizeof(h));
        portENTER_CRITICAL(&s_mux);
        uint32_t freed = s_nt.expire(now);
        h.hops = h.txHops = s_nt.hopsToBase(C.isBase);
        Neighbor nb[kMaxNbr];
        memcpy(nb, s_nt.n, sizeof(nb));
        s_dd.seen(h.orig, h.seq);
        portEXIT_CRITICAL(&s_mux);
        for (int i = 0; i < kMaxNbr; i++) {
            if (freed & (1u << i)) { s_links[i].reset(); s_links[i].k = C.kSigma; continue; }
            if (!nb[i].used) continue;
            s_links[i].tick(now);
            if (!s_links[i].calibrated() || !s_links[i].fresh(now)) continue;
            e[h.n++] = {nb[i].id, qScore(s_links[i].score()), (int8_t)s_links[i].rssi()};
        }
        memcpy(f.buf, &h, sizeof(h));
        f.len = (uint16_t)summarySize(h.n);
        sealFrame(f.buf, f.len, s_key);
        if (radioEspNowBroadcast(f.buf, f.len)) s_sumTx++;
        if (C.isBase) xQueueSend(s_sumQ, &f, 0);
    }
}

static void sinkTask(void*) {  // base only: hand summaries to the map outside the WiFi task
    Frame f;
    for (;;) {
        if (xQueueReceive(s_sumQ, &f, portMAX_DELAY) != pdTRUE) continue;
        PSummaryHead h;
        memcpy(&h, f.buf, sizeof(h));
        if (s_onSummary) s_onSummary(h, (const PEntry*)(f.buf + sizeof(h)), millis());
    }
}

void nodeBegin(const NodeConfig& cfg, SummarySink onSummary, BeaconSink onBeacon, OtherEspNow other) {
    C = cfg;
    s_key = groupKeyFrom(cfg.group);
    s_onSummary = onSummary;
    s_onBeacon = onBeacon;
    s_other = other;
    uint8_t mac[6];
    esp_read_mac(mac, ESP_MAC_WIFI_STA);
    s_id = nodeIdFromMac(mac);
    s_links = new PerimLink[kMaxNbr];
    for (int i = 0; i < kMaxNbr; i++) s_links[i].k = C.kSigma;
    if (C.lowPower) setCpuFrequencyMhz(80);
    if (C.vbatPin >= 0) { analogSetPinAttenuation(C.vbatPin, ADC_11db); s_vbat = readVbatMv(C.vbatPin, C.vbatDivider); }
    s_csiQ = xQueueCreate(24, sizeof(RawCsi));
    s_relayQ = xQueueCreate(8, sizeof(Frame));
    s_sumQ = xQueueCreate(16, sizeof(Frame));
    radioSetChannel(C.channel);
    esp_wifi_set_ps(WIFI_PS_NONE);  // we must hear every neighbour's beacon
    radioCsiStart(s_csiQ, csiFilter);
    radioPromiscuous(true);
    if (!radioEspNowStart(onEspNow)) Serial.println("[perim] ESP-NOW init failed");
    xTaskCreatePinnedToCore(csiTask, "pcsi", 6144, nullptr, 5, nullptr, 1);
    xTaskCreatePinnedToCore(beaconTask, "pbcn", 3072, nullptr, 6, nullptr, 1);
    xTaskCreatePinnedToCore(relayTask, "prly", 3072, nullptr, 6, nullptr, 1);
    if (C.isBase) xTaskCreatePinnedToCore(sinkTask, "psink", 4096, nullptr, 4, nullptr, 1);
}

NodeStats nodeStats() {
    NodeStats s = {};
    s.id = s_id;
    s.group = s_key.id;
    portENTER_CRITICAL(&s_mux);
    s.hops = s_nt.hopsToBase(C.isBase);
    s.neighbors = s_nt.count();
    portEXIT_CRITICAL(&s_mux);
    s.vbatMv = s_vbat;
    s.beaconsTx = s_beaconsTx;
    s.summariesTx = s_sumTx;
    s.relayed = s_relayed;
    s.rejected = s_rejected;
    s.csi = radioCsiSeen();
    s.dropped = radioCsiDropped();
    return s;
}

int nodeLinks(LinkView* out, int max) {
    Neighbor nb[kMaxNbr];
    portENTER_CRITICAL(&s_mux);
    memcpy(nb, s_nt.n, sizeof(nb));
    portEXIT_CRITICAL(&s_mux);
    int n = 0;
    uint32_t now = millis();
    for (int i = 0; i < kMaxNbr && n < max; i++) {
        if (!nb[i].used) continue;
        out[n++] = {nb[i].id, s_links[i].fresh(now) ? s_links[i].score() : 0.0f, nb[i].rssi, s_links[i].rate(),
                    s_links[i].calibrated(), nb[i].hops, nb[i].vbat};
    }
    return n;
}

void nodeRebaseline() { s_rebase = true; }

}  // namespace perim
}  // namespace csi
