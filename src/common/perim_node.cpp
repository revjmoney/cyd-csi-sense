// SPDX-License-Identifier: GPL-3.0-or-later
// CYD-CSI-SENSE by JMSCNC, Copyright (C) 2026 Rev. J. Money / JMSCNC (jmscnc.com).
// Licensed GPL-3.0-or-later; keep this attribution (GPLv3 section 7(b), see NOTICE.md).
#include "runtime.h"
#include "perim_node.h"

#include <Arduino.h>
#include <WiFi.h>
#include <esp_wifi.h>
#include <Preferences.h>
#include <math.h>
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
static Dedupe s_ddCtrl, s_ddElect;
static uint16_t s_ctrlSeq = 0;
static Dedupe s_dd;
static PerimLink* s_links;  // heap, kMaxNbr
static QueueHandle_t s_csiQ, s_relayQ, s_sumQ;
static volatile uint16_t s_vbat = 0;
static volatile bool s_rebase = false;
static volatile uint32_t s_beaconsTx = 0, s_sumTx = 0, s_relayed = 0, s_rejected = 0;
static uint32_t s_resetMask = 0;  // slots (re)assigned in the WiFi task, reset in the CSI task
static ClusterElect s_el;
static RoleSink s_onRole;
static DispSink s_onDisp;
static IdentSink s_onIdent;
static volatile bool s_dispOn = true;
static bool s_sinkStarted = false;
static uint32_t s_lastJoinMs = 0, s_lastDispMs = 0;
static LayoutCache s_layout;
static uint16_t s_layoutSrc = 0;
static float s_orientDeg = 0;
static Units s_units = UNIT_M;
static StateCache s_state;
static uint16_t s_stateSeqTx = 0;
static uint16_t s_lastAlertSeq = 0;
static HealthSink s_onHealth;
static AlertSink s_onAlert;
static OutSink s_onOut;
static Dedupe s_ddH;  // health floods have their own (orig, seq) space
static volatile uint8_t s_outPin = 0xff, s_outKind = 0;

static void loadLocal() {
    Preferences pr;
    if (!pr.begin("perimloc", true)) return;
    s_orientDeg = pr.getFloat("orient", 0);
    s_units = pr.getUChar("units", 0) ? UNIT_FT : UNIT_M;
    pr.end();
}
static void saveLocal() {
    Preferences pr;
    pr.begin("perimloc", false);
    pr.putFloat("orient", s_orientDeg);
    pr.putUChar("units", (uint8_t)s_units);
    pr.end();
}

static void sendCtrl(uint8_t cmd, uint16_t target, uint8_t nodeNum, uint32_t joinSeq, uint8_t disp) {
    PCtrl c = {};
    c.h = {kMagicP, kPVer, PT_CTRL, s_key.id, s_id};
    portENTER_CRITICAL(&s_mux);
    c.seq = ++s_ctrlSeq;
    s_ddCtrl.seen(s_id, c.seq);
    portEXIT_CRITICAL(&s_mux);
    c.ttl = kTtl;
    c.cmd = cmd;
    c.nodeNum = nodeNum;
    c.target = target;
    c.joinSeq = joinSeq;
    c.disp = disp;
    sealFrame((uint8_t*)&c, sizeof(c), s_key);
    radioEspNowBroadcast(&c, sizeof(c));
}

struct Frame { uint16_t len; uint8_t buf[250]; };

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

// Validated frame handlers run on the WiFi task; keep locking and relay order local.
static void receiveBeacon(const uint8_t* mac, const uint8_t* data, uint32_t now) {
    PBeacon b;
    memcpy(&b, data, sizeof(b));
    if (b.h.src == s_id) return;
    bool nw = false;
    portENTER_CRITICAL(&s_mux);
    int slot = s_nt.find(mac);
    float rssi = slot >= 0 ? s_nt.n[slot].rssi : -70;
    slot = s_nt.upsert(mac, b, rssi, now, &nw);
    if (slot >= 0 && nw) s_resetMask |= 1u << slot;
    Announce an = {};
    an.used = true;
    an.id = b.h.src;
    memcpy(an.mac, mac, 6);
    an.nodeNum = b.nodeNum;
    an.joinSeq = b.joinSeq;
    an.flags = b.flags;
    s_el.hear(an, now);
    portEXIT_CRITICAL(&s_mux);
    if (s_onBeacon) s_onBeacon(b, now);
}

static void receiveAnnounce(const uint8_t* data, uint32_t now) {
    PAnnounce a;
    memcpy(&a, data, sizeof(a));
    if (a.h.src == s_id) return;
    portENTER_CRITICAL(&s_mux);
    bool dup = s_ddElect.seen(a.h.src, a.seq);
    if (!dup) {
        Announce an = {};
        an.used = true;
        an.id = a.h.src;
        memcpy(an.mac, a.mac, 6);
        an.nodeNum = a.nodeNum;
        an.joinSeq = a.joinSeq;
        an.flags = a.flags;
        s_el.hear(an, now);
    }
    portEXIT_CRITICAL(&s_mux);
    if (!dup && a.ttl > 1) {
        Frame f;
        a.ttl--;
        sealFrame((uint8_t*)&a, sizeof(a), s_key);
        f.len = sizeof(a);
        memcpy(f.buf, &a, sizeof(a));
        xQueueSend(s_relayQ, &f, 0);
    }
}

static void receiveControl(const uint8_t* data) {
    PCtrl c;
    memcpy(&c, data, sizeof(c));
    if (c.h.src == s_id) return;
    portENTER_CRITICAL(&s_mux);
    bool dup = s_ddCtrl.seen(c.h.src, c.seq);
    portEXIT_CRITICAL(&s_mux);
    if (dup) return;
    if (c.ttl > 1) {
        Frame f;
        PCtrl relay = c;
        relay.ttl--;
        sealFrame((uint8_t*)&relay, sizeof(relay), s_key);
        f.len = sizeof(relay);
        memcpy(f.buf, &relay, sizeof(relay));
        xQueueSend(s_relayQ, &f, 0);
    }
    if (c.cmd == PC_ASSIGN && c.target == s_id) {
        portENTER_CRITICAL(&s_mux);
        s_el.applyAssign(c.nodeNum, c.joinSeq);
        portEXIT_CRITICAL(&s_mux);
        if (s_onIdent) s_onIdent(c.nodeNum, c.joinSeq);
    } else if (c.cmd == PC_JOIN && C.isBase) {
        uint32_t js = 0;
        uint8_t num;
        portENTER_CRITICAL(&s_mux);
        num = s_el.assignNext(c.h.src, nullptr, &js);
        portEXIT_CRITICAL(&s_mux);
        sendCtrl(PC_ASSIGN, c.h.src, num, js, 0xff);
    } else if (c.cmd == PC_OUT && c.target == s_id) {
        if (s_onOut) s_onOut(c.nodeNum == 0xff ? -1 : (int)c.nodeNum, (uint8_t)(c.disp & 0x0f), (c.disp >> 4) & 1,
                             (uint16_t)(c.joinSeq & 0xffff));
    } else if (c.cmd == PC_DISP && (c.target == 0 || c.target == s_id)) {
        bool on = c.disp != 0;
        s_dispOn = on;
        if (s_onDisp) s_onDisp(on);
    }
}

static void receiveLayout(const uint8_t* data, int len) {
    PLayoutHead lh;
    memcpy(&lh, data, sizeof(lh));
    if (lh.h.src == s_id) return;
    bool seen = (s_layoutSrc == lh.h.src && s_layout.seq == lh.seq && s_layout.valid);
    if (!seen) {
        LayoutCache c;
        c.valid = true;
        c.seq = lh.seq;
        c.originId = lh.originId;
        c.bearingDeg = lh.bearingx10 / 10.f;
        c.range.rssi0 = lh.rssi0x10 / 10.f;
        c.range.pathN = lh.pathNx10 / 10.f;
        c.range.d0M = lh.d0cm / 100.f;
        c.range.calibrated = lh.cal != 0;
        c.units = lh.units ? UNIT_FT : UNIT_M;
        c.n = lh.n < kMaxNodes ? lh.n : kMaxNodes;
        const PLayoutNode* rows = (const PLayoutNode*)(data + sizeof(lh));
        for (int i = 0; i < c.n; i++)
            c.nodes[i] = {rows[i].id, rows[i].xcm, rows[i].ycm, rows[i].nodeNum};
        portENTER_CRITICAL(&s_mux);
        s_layout = c;
        s_layoutSrc = lh.h.src;
        uint8_t myHops = s_nt.hopsToBase(C.isBase);
        portEXIT_CRITICAL(&s_mux);
        if (!C.isBase && lh.ttl > 1 && shouldRelay(C.isBase, myHops, 0xff, lh.ttl)) {
            Frame f;
            f.len = (uint16_t)len;
            memcpy(f.buf, data, len);
            PLayoutHead* ph = (PLayoutHead*)f.buf;
            ph->ttl--;
            ph->h.src = s_id;
            sealFrame(f.buf, f.len, s_key);
            xQueueSend(s_relayQ, &f, 0);
        }
    }
}

static void receiveState(const uint8_t* data, int len, uint32_t now) {
    PState st;
    memcpy(&st, data, sizeof(st));
    if (st.h.src == s_id) return;
    portENTER_CRITICAL(&s_mux);
    bool seen = s_state.valid && s_state.s.seq == st.seq && now - s_state.rxMs < 3000;
    bool first = !s_state.valid;
    bool fire = false;
    if (!seen) {
        s_state.valid = true;
        s_state.rxMs = now;
        s_state.s = st;
        if (first) {
            s_lastAlertSeq = st.alertSeq;
            fire = (st.flags & SF_ALARM) && st.alertKind == 1;  // join mid-alarm: still sound it
        } else if (st.alertSeq != s_lastAlertSeq) {
            s_lastAlertSeq = st.alertSeq;
            fire = st.alertKind != 0;
        }
    }
    uint8_t myHops = s_nt.hopsToBase(C.isBase);
    portEXIT_CRITICAL(&s_mux);
    if (seen) return;
    if (fire && s_onAlert) s_onAlert(st.alertKind, st);
    if (!C.isBase && st.ttl > 1 && shouldRelay(C.isBase, myHops, 0xff, st.ttl)) {
        Frame f;
        f.len = (uint16_t)len;
        memcpy(f.buf, data, len);
        PState* ps = (PState*)f.buf;
        ps->ttl--;
        ps->h.src = s_id;
        sealFrame(f.buf, f.len, s_key);
        xQueueSend(s_relayQ, &f, 0);
    }
}

static void receiveHealth(const uint8_t* data, int len) {
    PHealth hh;
    memcpy(&hh, data, sizeof(hh));
    if (hh.orig == s_id) return;
    portENTER_CRITICAL(&s_mux);
    bool dup = s_ddH.seen(hh.orig, hh.seq);
    uint8_t myHops = s_nt.hopsToBase(C.isBase);
    portEXIT_CRITICAL(&s_mux);
    if (dup) return;
    Frame f;
    f.len = (uint16_t)len;
    memcpy(f.buf, data, len);
    if (C.isBase) xQueueSend(s_sumQ, &f, 0);
    if (shouldRelay(C.isBase, myHops, hh.txHops, hh.ttl)) {
        PHealth* ph = (PHealth*)f.buf;
        ph->ttl--;
        ph->h.src = s_id;
        ph->txHops = myHops;
        sealFrame(f.buf, f.len, s_key);
        xQueueSend(s_relayQ, &f, 0);
    }
}

static void receiveSummary(const uint8_t* data, int len) {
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

static void onEspNow(const uint8_t* mac, const uint8_t* data, int len) {
    if (len < 2 || data[0] != (kMagicP & 0xff) || data[1] != (kMagicP >> 8)) {
        if (s_other) s_other(mac, data, len);
        return;
    }
    uint8_t type = openFrame(data, len, s_key);
    if (!type) { s_rejected++; return; }
    uint32_t now = millis();
    switch (type) {
        case PT_BEACON: receiveBeacon(mac, data, now); break;
        case PT_ANNOUNCE: receiveAnnounce(data, now); break;
        case PT_CTRL: receiveControl(data); break;
        case PT_LAYOUT: receiveLayout(data, len); break;
        case PT_STATE: receiveState(data, len, now); break;
        case PT_HEALTH: receiveHealth(data, len); break;
        case PT_SUMMARY: receiveSummary(data, len); break;
        default: break;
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
        portENTER_CRITICAL(&s_mux);
        b.flags = (C.isBase ? PF_BASE : 0) | (C.lowPower ? PF_LOWPOWER : 0) | (C.nodeBuild ? PF_NODE_BUILD : 0)
                | (C.hasDisplay ? PF_HAS_DISPLAY : 0) | (s_dispOn ? PF_DISP_ON : 0);
        b.hops = s_nt.hopsToBase(C.isBase);
        b.nNbr = (uint8_t)s_nt.count();
        b.nodeNum = s_el.self.nodeNum;
        b.joinSeq = s_el.self.joinSeq;
        portEXIT_CRITICAL(&s_mux);
        b.vbatMv = s_vbat;
        b.hz = hz;
        b.pad = 0;
        if (b.seq % hz == 0) {
            PAnnounce a = {};
            a.h = {kMagicP, kPVer, PT_ANNOUNCE, s_key.id, s_id};
            a.seq = b.seq;
            a.ttl = kTtl;
            esp_read_mac(a.mac, ESP_MAC_WIFI_STA);
            a.nodeNum = b.nodeNum;
            a.joinSeq = b.joinSeq;
            a.flags = b.flags;
            sealFrame((uint8_t*)&a, sizeof(a), s_key);
            radioEspNowBroadcast(&a, sizeof(a));
        }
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
        // node health every ~5 s (uptime, supply, strongest neighbour, output pin)
        static uint32_t nextHealth = 0;
        static uint16_t hseq = 0;
        if ((int32_t)(now - nextHealth) >= 0) {
            nextHealth = now + 5000;
            PHealth hh = {};
            hh.h = {kMagicP, kPVer, PT_HEALTH, s_key.id, s_id};
            hh.orig = s_id;
            hh.seq = ++hseq;
            hh.ttl = kTtl;
            hh.txHops = h.hops;
            hh.upS = now / 1000;
            hh.vbatMv = s_vbat;
            int best = 0;
            int nn = 0;
            for (int i = 0; i < kMaxNbr; i++) {
                if (!nb[i].used) continue;
                nn++;
                int r = (int)lroundf(nb[i].rssi);
                if (r < 0 && (best == 0 || r > best)) best = r;
            }
            hh.rssiBest = (int8_t)best;
            hh.outPin = s_outPin;
            hh.outKind = s_outKind;
            hh.nNbr = (uint8_t)nn;
            hh.flags = (C.isBase ? PF_BASE : 0) | (C.lowPower ? PF_LOWPOWER : 0) | (C.nodeBuild ? PF_NODE_BUILD : 0)
                     | (C.hasDisplay ? PF_HAS_DISPLAY : 0);
            portENTER_CRITICAL(&s_mux);
            s_ddH.seen(hh.orig, hh.seq);
            portEXIT_CRITICAL(&s_mux);
            sealFrame((uint8_t*)&hh, sizeof(hh), s_key);
            radioEspNowBroadcast(&hh, sizeof(hh));
            if (C.isBase && s_onHealth) s_onHealth(hh, now);
        }
    }
}

static void sinkTask(void*) {  // base only: hand summaries to the map outside the WiFi task
    Frame f;
    for (;;) {
        if (xQueueReceive(s_sumQ, &f, portMAX_DELAY) != pdTRUE) continue;
        if (f.len >= sizeof(PHeader) && f.buf[3] == PT_HEALTH) {
            PHealth hh;
            memcpy(&hh, f.buf, sizeof(hh));
            if (s_onHealth) s_onHealth(hh, millis());
            continue;
        }
        PSummaryHead h;
        memcpy(&h, f.buf, sizeof(h));
        if (s_onSummary) s_onSummary(h, (const PEntry*)(f.buf + sizeof(h)), millis());
    }
}


static void electTask(void*) {
    TickType_t last = xTaskGetTickCount();
    for (;;) {
        vTaskDelayUntil(&last, pdMS_TO_TICKS(250));
        uint32_t now = millis();
        portENTER_CRITICAL(&s_mux);
        uint8_t ev = s_el.tick(now);
        bool master = s_el.isMaster();
        uint8_t num = s_el.self.nodeNum;
        uint32_t js = s_el.self.joinSeq;
        // assign any unassigned live peers
        Announce need[kMaxNodes];
        int nn = 0;
        if (master) {
            for (int i = 0; i < kMaxNodes; i++)
                if (s_el.peers[i].used && s_el.peers[i].nodeNum == 0) need[nn++] = s_el.peers[i];
        }
        bool wantJoin = (ev & 8) && !master && s_el.self.joinSeq == 0;
        portEXIT_CRITICAL(&s_mux);
        if (ev & 6) {  // became or left master
            C.isBase = master;
            if (s_onRole) s_onRole(master, num, js);
            Serial.printf("[perim] %s  node %u  joinSeq %u  id %04X\n",
                          master ? "MASTER" : "follower", num, (unsigned)js, s_id);
        }
        if (ev & 1 && s_onIdent && num) s_onIdent(num, js);
        if (master) {
            for (int i = 0; i < nn; i++) {
                uint32_t ajs = 0;
                uint8_t an;
                portENTER_CRITICAL(&s_mux);
                an = s_el.assignNext(need[i].id, need[i].mac, &ajs);
                portEXIT_CRITICAL(&s_mux);
                sendCtrl(PC_ASSIGN, need[i].id, an, ajs, 0xff);
            }
            if (now - s_lastDispMs > 5000) {
                s_lastDispMs = now;
                sendCtrl(PC_DISP, 0, 0, 0, s_dispOn ? 1 : 0);
            }
        } else if (wantJoin && now - s_lastJoinMs > 1000) {
            s_lastJoinMs = now;
            sendCtrl(PC_JOIN, 0, 0, 0, 0xff);
        }
        if (ev & 7) Serial.printf("[perim] election stack minimum free %u B\n",
                                 (unsigned)uxTaskGetStackHighWaterMark(nullptr));
    }
}

void nodeBegin(const NodeConfig& cfg, SummarySink onSummary, BeaconSink onBeacon, OtherEspNow other,
              RoleSink onRole, DispSink onDisp, IdentSink onIdent) {
    C = cfg;
    C.isBase = false;  // election decides; first-boot listen starts us as a follower
    s_key = groupKeyFrom(cfg.group);
    s_onSummary = onSummary;
    s_onBeacon = onBeacon;
    s_other = other;
    s_onRole = onRole;
    s_onDisp = onDisp;
    s_onIdent = onIdent;
    s_dispOn = cfg.displayOn;
    loadLocal();
    uint8_t mac[6];
    esp_read_mac(mac, ESP_MAC_WIFI_STA);
    s_id = nodeIdFromMac(mac);
    s_el.reset();
    uint8_t fl = (cfg.hasDisplay ? PF_HAS_DISPLAY : 0) | (cfg.displayOn ? PF_DISP_ON : 0);
    s_el.setSelf(s_id, mac, cfg.nodeNum, cfg.joinSeq, fl);
    s_el.setListenUntil(millis() + kElectListenMs);
    s_links = runtime::makeArray<PerimLink>(runtime::Memory::MeshLinks,kMaxNbr);
    if(!s_links){Serial.println("# resource fault: mesh links unavailable");return;}
    for (int i = 0; i < kMaxNbr; i++) s_links[i].k = C.kSigma;
    if (C.lowPower) setCpuFrequencyMhz(80);
    if (C.vbatPin >= 0) { analogSetPinAttenuation(C.vbatPin, ADC_11db); s_vbat = readVbatMv(C.vbatPin, C.vbatDivider); }
    s_csiQ = static_cast<QueueHandle_t>(runtime::createQueue(runtime::Queue::MeshCsi,sizeof(RawCsi)));
    s_relayQ = static_cast<QueueHandle_t>(runtime::createQueue(runtime::Queue::Relay,sizeof(Frame)));
    s_sumQ = static_cast<QueueHandle_t>(runtime::createQueue(runtime::Queue::Sink,sizeof(Frame)));
    radioSetChannel(C.channel);
    esp_wifi_set_ps(WIFI_PS_NONE);  // we must hear every neighbour's beacon
    if(!s_csiQ || !s_relayQ || !s_sumQ){Serial.println("# resource fault: mesh queues unavailable");return;}
    radioCsiStart(s_csiQ, csiFilter);
    radioPromiscuous(true);
    if (!radioEspNowStart(onEspNow)) Serial.println("[perim] ESP-NOW init failed");
    runtime::startTask(runtime::Task::MeshCsi,csiTask);
    runtime::startTask(runtime::Task::Beacon,beaconTask);
    runtime::startTask(runtime::Task::Relay,relayTask);
    // always start the summary sink so a node that is later elected master can ingest
    runtime::startTask(runtime::Task::Sink,sinkTask);
    s_sinkStarted = true;
    // Role/identity callbacks load NVS and start mDNS on this task.
    // A hardware canary failure confirmed that 3 KB is insufficient.
    runtime::startTask(runtime::Task::Election,electTask);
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
    portENTER_CRITICAL(&s_mux);
    s.nodeNum = s_el.self.nodeNum;
    s.joinSeq = s_el.self.joinSeq;
    s.isMaster = s_el.isMaster();
    portEXIT_CRITICAL(&s_mux);
    s.displayOn = s_dispOn;
    s.hasDisplay = C.hasDisplay;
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

bool nodeIsMaster() { return s_el.isMaster(); }
uint8_t nodeNumber() { return s_el.self.nodeNum; }
uint32_t nodeJoinSeq() { return s_el.self.joinSeq; }
uint16_t nodeMasterId() { return s_el.masterId_; }
bool nodeDisplayOn() { return s_dispOn; }
void nodeSetDisplay(bool on) {
    s_dispOn = on;
    if (s_onDisp) s_onDisp(on);
}
void nodeSendDisplay(uint16_t target, bool on) {
    sendCtrl(PC_DISP, target, 0, 0, on ? 1 : 0);
    if (target == 0 || target == s_id) {
        s_dispOn = on;
        if (s_onDisp) s_onDisp(on);
    }
}
const ClusterElect& nodeElect() { return s_el; }

bool nodeCopyLayout(LayoutCache& out) {
    portENTER_CRITICAL(&s_mux);
    out = s_layout;
    portEXIT_CRITICAL(&s_mux);
    return out.valid;
}

void nodeSendLayout(const PLayoutHead& h0, const PLayoutNode* nodes, int n) {
    if (n < 0) n = 0;
    if (n > kMaxNodes) n = kMaxNodes;
    Frame f;
    PLayoutHead h = h0;
    h.h.magic = kMagicP;
    h.h.ver = kPVer;
    h.h.type = PT_LAYOUT;
    h.h.group = s_key.id;
    h.h.src = s_id;
    h.n = (uint8_t)n;
    if (h.ttl == 0) h.ttl = kTtl;
    memcpy(f.buf, &h, sizeof(h));
    if (n && nodes) memcpy(f.buf + sizeof(h), nodes, n * sizeof(PLayoutNode));
    f.len = (uint16_t)layoutSize(n);
    sealFrame(f.buf, f.len, s_key);
    radioEspNowBroadcast(f.buf, f.len);
    // cache our own copy
    LayoutCache c;
    c.valid = true;
    c.seq = h.seq;
    c.originId = h.originId;
    c.bearingDeg = h.bearingx10 / 10.f;
    c.range.rssi0 = h.rssi0x10 / 10.f;
    c.range.pathN = h.pathNx10 / 10.f;
    c.range.d0M = h.d0cm / 100.f;
    c.range.calibrated = h.cal != 0;
    c.units = h.units ? UNIT_FT : UNIT_M;
    c.n = n;
    for (int i = 0; i < n; i++)
        c.nodes[i] = {nodes[i].id, nodes[i].xcm, nodes[i].ycm, nodes[i].nodeNum};
    portENTER_CRITICAL(&s_mux);
    s_layout = c;
    s_layoutSrc = s_id;
    portEXIT_CRITICAL(&s_mux);
}

void nodeSetOrient(float deg) {
    while (deg > 180) deg -= 360;
    while (deg < -180) deg += 360;
    s_orientDeg = deg;
    saveLocal();
}
float nodeOrient() { return s_orientDeg; }
void nodeSetUnits(Units u) {
    s_units = u;
    saveLocal();
}
Units nodeUnits() { return s_units; }

// ---------------- field-test features ----------------
bool nodeCopyState(StateCache& out) {
    portENTER_CRITICAL(&s_mux);
    out = s_state;
    portEXIT_CRITICAL(&s_mux);
    return out.valid;
}

bool nodeStateFresh(uint32_t nowMs, uint32_t maxAgeMs) {
    portENTER_CRITICAL(&s_mux);
    bool f = s_state.valid && nowMs - s_state.rxMs < maxAgeMs;
    portEXIT_CRITICAL(&s_mux);
    return f;
}

void nodeSendState(const PState& s0) {
    PState s = s0;
    s.h = {kMagicP, kPVer, PT_STATE, s_key.id, s_id};
    s.seq = ++s_stateSeqTx;
    if (!s.ttl) s.ttl = kTtl;
    sealFrame((uint8_t*)&s, sizeof(s), s_key);
    radioEspNowBroadcast(&s, sizeof(s));
    portENTER_CRITICAL(&s_mux);
    s_state.valid = true;
    s_state.rxMs = millis();
    s_state.s = s;
    s_lastAlertSeq = s.alertSeq;
    portEXIT_CRITICAL(&s_mux);
}

void nodeSetFieldHooks(HealthSink onHealth, AlertSink onAlert, OutSink onOut) {
    s_onHealth = onHealth;
    s_onAlert = onAlert;
    s_onOut = onOut;
}

void nodeSetOutInfo(int pin, uint8_t kind, bool activeLow) {
    s_outPin = pin < 0 ? 0xff : (uint8_t)pin;
    s_outKind = (uint8_t)((kind & 0x0f) | (activeLow ? 0x10 : 0));
}

void nodeSendOut(uint16_t target, int pin, uint8_t kind, bool activeLow, uint16_t mask) {
    for (int i = 0; i < 3; i++) {  // single hop, best effort: repeat a little
        sendCtrl(PC_OUT, target, pin < 0 ? 0xff : (uint8_t)pin, mask, (uint8_t)((kind & 0x0f) | (activeLow ? 0x10 : 0)));
        delay(15);
    }
}

int nodeBestRssi() {
    Neighbor nb[kMaxNbr];
    portENTER_CRITICAL(&s_mux);
    memcpy(nb, s_nt.n, sizeof(nb));
    portEXIT_CRITICAL(&s_mux);
    int best = 0;
    for (int i = 0; i < kMaxNbr; i++) {
        if (!nb[i].used) continue;
        int r = (int)lroundf(nb[i].rssi);
        if (r < 0 && (best == 0 || r > best)) best = r;
    }
    return best;
}

}  // namespace perim
}  // namespace csi
