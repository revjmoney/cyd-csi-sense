// SPDX-License-Identifier: GPL-3.0-or-later
// CYD-CSI-SENSE by JMSCNC, Copyright (C) 2026 Rev. J. Money / JMSCNC (jmscnc.com).
// Licensed GPL-3.0-or-later; keep this attribution (GPLv3 section 7(b), see NOTICE.md).
#include "runtime.h"
#include "engine.h"

#include <Arduino.h>
#include <ESPmDNS.h>
#include <FS.h>
#include <LittleFS.h>
#include <WiFi.h>
#include <esp_wifi.h>
#include <string.h>

#include "app_config.h"
#include "csi_radio.h"
#include "field_base.h"
#include "out_gpio.h"
#include "perim_base.h"
#include "perim_node.h"

using namespace csi;

namespace app {

// ---------------- state ----------------
static Settings S;
static QueueHandle_t s_q;
static LinkFrontEnd s_fe[kNumLinks];        // [1] unused on the CYD (helper does it)
static LinkTracker* s_links;                // heap: ~17 KB each, too big for .bss
static PresenceEngine s_pe;
static ZoneModel* s_zones=nullptr;  // enabled only in classic sensing modes
static SemaphoreHandle_t s_zoneMux;
static portMUX_TYPE s_snapMux = portMUX_INITIALIZER_UNLOCKED;
static Snapshot s_snap;
static float s_wave[kNumLinks][kSubcarriers];
static uint32_t s_waveSeq[kNumLinks];
static uint8_t s_motionHist[120];
static int s_motionHead = 0, s_motionN = 0;

static volatile uint8_t s_apMac[6], s_helperMac[6];
static volatile bool s_haveAp = false, s_haveHelper = false;

// helper link via ESP-NOW
static portMUX_TYPE s_hlpMux = portMUX_INITIALIZER_UNLOCKED;
static HelperFeat s_hlp;
static volatile uint32_t s_hlpMs = 0;
static volatile bool s_hlpNew = false;
static uint16_t s_hlpLastBin = 0xffff;

static bool s_joined = false, s_softAp = false;
static uint8_t s_bootMode = 0;
static bool s_hunting = false;
static uint32_t s_lastApPktMs = 0;
static volatile bool s_rebaseline = false;
static bool s_driftWarn = false, s_apMoved = false;
static ZoneResult s_zr;
static uint32_t s_zoneMs = 0;

// recording
static volatile int s_recZone = -1;
static volatile bool s_recCancel = false;
static uint32_t s_recStart = 0, s_recLastSample = 0;
static int s_recN = 0;
static constexpr uint32_t kRecCountdownMs = 3000;

Settings& settings() { return S; }
ZoneModel* zones() { return s_zones; }
void zonesLock() { if(s_zoneMux)xSemaphoreTake(s_zoneMux, portMAX_DELAY); }
void zonesUnlock() { if(s_zoneMux)xSemaphoreGive(s_zoneMux); }

static bool macEq(const volatile uint8_t* a, const uint8_t* b) {
    for (int i = 0; i < 6; i++) if (a[i] != b[i]) return false;
    return true;
}
static void setVol(volatile uint8_t* d, const uint8_t* s) { for (int i = 0; i < 6; i++) d[i] = s[i]; }

// WiFi task: which link does this packet belong to?
static int linkFilter(const uint8_t* mac) {
    if (s_haveHelper && macEq(s_helperMac, mac)) return LINK_HELPER_CYD;
    if (s_haveAp && macEq(s_apMac, mac)) return LINK_ROUTER_CYD;
    return -1;
}

static void onEspNow(const uint8_t* mac, const uint8_t* data, int len) {
    if (len != (int)sizeof(HelperFeat)) return;
    const HelperFeat* p = (const HelperFeat*)data;
    if (p->magic != kMagic || p->type != MSG_HELPER_FEAT || p->ver != kProtoVer) return;
    if (!s_haveHelper || !macEq(s_helperMac, mac)) {
        setVol(s_helperMac, mac);
        s_haveHelper = true;
    }
    portENTER_CRITICAL(&s_hlpMux);
    memcpy(&s_hlp, p, sizeof(s_hlp));
    s_hlpMs = millis();
    s_hlpNew = true;
    portEXIT_CRITICAL(&s_hlpMux);
}

// ---------------- zones storage ----------------
static const char* kZoneFile = "/zones.bin";
static constexpr uint32_t kZoneMagic = 0x5a4e4531;  // "ZNE1"

static bool validZoneHeader(const uint32_t* header){
    return header[0]==kZoneMagic && header[1]==(uint32_t)kZoneDims && header[2]>0 && header[2]<=(uint32_t)kMaxZones;
}
static void zonesRestore(ZoneModel& model){
    File f=LittleFS.open(kZoneFile,"r");if(!f)return;
    uint32_t header[3];
    if(f.read((uint8_t*)header,sizeof(header))==sizeof(header) && validZoneHeader(header)){
        int n=0;
        for(uint32_t i=0;i<header[2];i++)
            if(f.read((uint8_t*)&model.zones[n],sizeof(Zone))==sizeof(Zone))n++;
        model.count=n;model.retrain();
    }
}
static bool zonesEnsure(){
    if(S.mode==MODE_PERIMETER || !s_zoneMux)return false;
    zonesLock();
    if(!s_zones){
        s_zones=runtime::make<ZoneModel>(runtime::Memory::Zones);
        if(s_zones)zonesRestore(*s_zones);
    }
    bool ready=s_zones!=nullptr;zonesUnlock();return ready;
}

static void zonesSave() {
    if(!s_zones)return;
    File f = LittleFS.open(kZoneFile, "w");
    if (!f) return;
    uint32_t hdr[3] = {kZoneMagic, (uint32_t)kZoneDims, s_zones->count};
    f.write((const uint8_t*)hdr, sizeof(hdr));
    for (int z = 0; z < s_zones->count; z++) f.write((const uint8_t*)&s_zones->zones[z], sizeof(Zone));
    f.close();
}

static void zonesLoad() {
    if(S.mode==MODE_PERIMETER)return;
    File f=LittleFS.open(kZoneFile,"r");if(!f)return;
    uint32_t header[3];
    bool saved=f.read((uint8_t*)header,sizeof(header))==sizeof(header) && validZoneHeader(header);
    f.close();if(saved)zonesEnsure();
}

int zoneAdd(const char* name, uint16_t x, uint16_t y) {
    if(!zonesEnsure())return -1;
    zonesLock();
    int idx = -1;
    if (s_zones->count < kMaxZones) {
        idx = s_zones->count++;
        Zone& z = s_zones->zones[idx];
        memset(&z, 0, sizeof(z));
        strncpy(z.name, name, kZoneNameLen - 1);
        z.x = x;
        z.y = y;
        zonesSave();
    }
    zonesUnlock();
    return idx;
}

void zoneDelete(int idx) {
    if(!s_zones)return;
    zonesLock();
    if (idx >= 0 && idx < s_zones->count) {
        for (int i = idx; i < s_zones->count - 1; i++) s_zones->zones[i] = s_zones->zones[i + 1];
        s_zones->count--;
        s_zones->retrain();
        zonesSave();
    }
    zonesUnlock();
}

void zonesClear() {
    if(!s_zones){LittleFS.remove(kZoneFile);return;}
    zonesLock();
    s_zones->count = 0;
    zonesSave();
    zonesUnlock();
}

bool zoneRecord(int idx) {
    if(!s_zones)return false;
    if (idx < 0 || idx >= s_zones->count) return false;
    s_recCancel = false;
    s_recStart = millis();
    s_recLastSample = 0;
    s_recN = 0;
    s_recZone = idx;
    return true;
}

void zoneRecordCancel() { s_recCancel = true; }

// ---------------- serial ----------------
static char s_label[16] = "";

static void serialFeature(int l, const Bin& b, uint32_t now) {
    if (S.csvMode == 0) return;
    const LinkTracker& k = s_links[l];
    Serial.printf("F,%u,%d,%.0f,%.0f,%.5f,%.3f", (unsigned)now, l, b.rssi, k.rate(), k.motion(), k.deviation());
    for (int i = 0; i < kBands; i++) Serial.printf(",%.4f", b.band[i]);
    for (int i = 0; i < kPdBands; i++) Serial.printf(",%.4f", b.pd[i]);
    Serial.printf(",%s\n", s_label);
}

static void serialRaw(const RawCsi& r, uint32_t seq) {
    // esp-csi / ESP32-CSI-Tool compatible CSI_DATA line (see NOTICE.md)
    Serial.printf("CSI_DATA,%u,%02x:%02x:%02x:%02x:%02x:%02x,%d,%u,%u,%u,%u,0,0,0,0,0,0,%d,0,%u,%u,%u,0,0,%u,128,%u,\"[",
                  (unsigned)seq, r.mac[0], r.mac[1], r.mac[2], r.mac[3], r.mac[4], r.mac[5], r.rssi, r.rate, r.sigMode,
                  r.mcs, r.cwb, r.noise, r.channel, r.secondary, (unsigned)r.localTs, (unsigned)r.ms, r.fwi);
    for (int i = 0; i < 128; i++) Serial.printf(i ? ",%d" : "%d", r.buf[i]);
    Serial.print("]\"\n");
}

// ---------------- per-AP baseline profiles ----------------
static const uint8_t* profileKeyMac() {
    static uint8_t k[6];
    for (int i = 0; i < 6; i++) k[i] = S.mode == MODE_STANDALONE ? s_helperMac[i] : s_apMac[i];
    return k;
}

static void onCalibrated() {
    BaselineSnap now[kNumLinks], saved[kNumLinks];
    for (int l = 0; l < kNumLinks; l++) s_links[l].snapshot(now[l]);
    const uint8_t* key = profileKeyMac();
    s_apMoved = false;
    if (profileLoad(key, saved, kNumLinks)) {
        for (int l = 0; l < kNumLinks; l++) {
            float d = s_links[l].profileDistance(saved[l]);
            if (S.csvMode) Serial.printf("# profile distance link %d vs saved: %.2f\n", l, d);
            if (d > 2.5f) s_apMoved = true;
        }
    }
    profileSave(key, now, kNumLinks);
}

// ---------------- 10 Hz pipeline task ----------------
static void pipelineTask(void*) {
    RawCsi r;
    uint32_t nextTick = millis() + 100;
    uint32_t rawSeq = 0;
    Bin pending[kNumLinks];
    bool havePending[kNumLinks] = {};
    for (;;) {
        int32_t wait = (int32_t)(nextTick - millis());
        if (wait < 0) wait = 0;
        if (xQueueReceive(s_q, &r, pdMS_TO_TICKS(wait)) == pdTRUE) {
            if (r.link < kNumLinks) {
                s_fe[r.link].push(r.buf, r.len, r.fwi, r.rssi, r.ms);
                if (r.link == LINK_ROUTER_CYD) s_lastApPktMs = r.ms;
                if (S.csvMode == 2) serialRaw(r, rawSeq++);
            }
            continue;
        }
        uint32_t now = millis();
        if ((int32_t)(now - nextTick) < 0) continue;
        nextTick += 100;
        if ((int32_t)(now - nextTick) > 500) nextTick = now + 100;  // fell behind: resync

        if (s_rebaseline) {
            s_rebaseline = false;
            for (int l = 0; l < kNumLinks; l++) s_links[l].reset();
            s_pe.begin(now, (uint32_t)S.baselineSec * 1000);
        }
        // local links
        for (int l : {LINK_ROUTER_CYD, LINK_HELPER_CYD}) {
            havePending[l] = s_fe[l].poll(now, pending[l]);
        }
        // helper's receive link arrives pre-binned over ESP-NOW
        havePending[LINK_ROUTER_HELPER] = false;
        HelperFeat h;
        bool hn;
        portENTER_CRITICAL(&s_hlpMux);
        hn = s_hlpNew;
        s_hlpNew = false;
        h = s_hlp;
        portEXIT_CRITICAL(&s_hlpMux);
        if (hn && (h.flags & HF_HAVE_BIN) && h.binSeq != s_hlpLastBin) {
            s_hlpLastBin = h.binSeq;
            Bin& b = pending[LINK_ROUTER_HELPER];
            b = Bin();
            b.tMs = now;
            b.count = h.count;
            b.rssi = h.rssi;
            for (int i = 0; i < kBands; i++) b.band[i] = dq16(h.band[i]);
            for (int i = 0; i < kPdBands; i++) b.pd[i] = dq16(h.pd[i]);
            for (int i = 0; i < kSubcarriers; i++) b.amp[i] = b.band[i / 4];  // waterfall: bands expanded
            havePending[LINK_ROUTER_HELPER] = true;
        }
        // learn the AP BSSID from the helper if we don't know it yet
        if (hn && !s_haveAp && S.mode != MODE_STANDALONE && !macIsZero(h.apBssid)) {
            setVol(s_apMac, h.apBssid);
            memcpy(S.apBssid, h.apBssid, 6);
            s_haveAp = true;
            settingsSave(S);
        }
        for (int l = 0; l < kNumLinks; l++) {
            s_links[l].tick(havePending[l] ? &pending[l] : nullptr, now);
            if (havePending[l]) {
                memcpy(s_wave[l], pending[l].amp, sizeof(s_wave[l]));
                s_waveSeq[l]++;
                serialFeature(l, pending[l], now);
            }
        }
        Thresholds th;
        th.kMove = S.kMove;
        th.kStill = S.kStill;
        const PresenceOut& po = s_pe.update(s_links, th, now);
        if (po.justCalibrated) onCalibrated();
        s_driftWarn = po.drift > 2.5f;

        s_motionHist[s_motionHead] = (uint8_t)po.motionLevel;
        s_motionHead = (s_motionHead + 1) % (int)sizeof(s_motionHist);
        if (s_motionN < (int)sizeof(s_motionHist)) s_motionN++;

        // zones: classify once a second while someone is there
        if (now - s_zoneMs >= 1000) {
            s_zoneMs = now;
            ZoneVec v;
            makeZoneVec(s_links, v);
            zonesLock();
            if(s_zones){
                if (po.state == Presence::Still || po.state == Presence::Moving) s_zr = classifyZone(*s_zones, v);
                else s_zr = ZoneResult();
                // recording
                int rz = s_recZone;
                if (rz >= 0) {
                    if (s_recCancel || rz >= s_zones->count) {
                        s_recZone = -1;
                    } else if (now - s_recStart >= kRecCountdownMs && v.mask) {
                        Zone& Z = s_zones->zones[rz];
                        if (s_recN == 0) Z.n = 0;
                        Z.s[Z.n++] = v;
                        s_recN++;
                        if (Z.n >= kZoneSamples) {
                            s_zones->retrain();
                            zonesSave();
                            s_recZone = -1;
                            if (S.csvMode) Serial.printf("# zone '%s' recorded (%d samples)\n", Z.name, Z.n);
                        }
                    }
                }
            }else s_zr=ZoneResult();
            zonesUnlock();
            if (S.csvMode)
                Serial.printf("S,%u,%s,%d,%.1f,%d,%.2f,%.2f,%d,%d,%.2f,%d\n", (unsigned)now, presenceName(po.state),
                              po.motionLevel, po.bpmSmooth, s_zr.zone, s_zr.confidence, po.drift, po.contact, po.trend,
                              po.strength, po.contactLink);
        }

        // snapshot for UI / web
        Snapshot sn;
        sn.state = po.state;
        sn.motionLevel = po.motionLevel;
        sn.calibPct = po.calibPercent;
        for (int l = 0; l < kNumLinks; l++) {
            sn.ratio[l] = po.ratio[l];
            sn.devRatio[l] = po.devRatio[l];
            sn.fresh[l] = s_links[l].fresh();
            sn.rate[l] = l == LINK_ROUTER_HELPER ? (s_links[l].fresh() ? h.pktRate : 0) : s_links[l].rate();
            sn.rssi[l] = s_links[l].rssi();
        }
        sn.bpm = po.bpmSmooth;
        sn.breathSnr = po.breath.snr;
        sn.breathLink = po.breathLink;
        sn.drift = po.drift;
        sn.driftWarn = s_driftWarn;
        sn.apMovedSinceLast = s_apMoved;
        sn.contact = po.contact;
        sn.contactAgeMs = po.contact ? now - po.contactSinceMs : 0;
        sn.strength = po.strength;
        sn.trend = po.trend;
        sn.contactLink = po.contactLink;
        sn.zone = s_zr.zone;
        sn.zoneConf = s_zr.confidence;
        sn.mode = S.mode;
        sn.channel = radioChannel();
        sn.joined = s_joined;
        sn.softAp = s_softAp;
        sn.helperSeen = s_hlpMs != 0 && now - s_hlpMs < 3000;
        sn.helperAgeMs = s_hlpMs ? now - s_hlpMs : 0xffffffff;
        sn.helperFlags = h.flags;
        sn.hunting = s_hunting;
        int rz = s_recZone;
        sn.recording = rz >= 0;
        sn.recZone = rz;
        sn.recCountdown = rz >= 0 && now - s_recStart < kRecCountdownMs ? (int)((kRecCountdownMs - (now - s_recStart)) / 1000 + 1) : 0;
        sn.recPct = rz >= 0 ? s_recN * 100 / kZoneSamples : 0;
        sn.csiSeen = radioCsiSeen();
        sn.csiDropped = radioCsiDropped();
        sn.uptimeS = now / 1000;
        portENTER_CRITICAL(&s_snapMux);
        s_snap = sn;
        portEXIT_CRITICAL(&s_snapMux);
    }
}

void engineSnapshot(Snapshot& out) {
    portENTER_CRITICAL(&s_snapMux);
    out = s_snap;
    portEXIT_CRITICAL(&s_snapMux);
}

uint32_t engineWaveRow(int link, float* out52) {
    if (link < 0 || link >= kNumLinks) return 0;
    portENTER_CRITICAL(&s_snapMux);  // short copy; a torn row is harmless anyway
    memcpy(out52, s_wave[link], sizeof(s_wave[link]));
    uint32_t q = s_waveSeq[link];
    portEXIT_CRITICAL(&s_snapMux);
    return q;
}

int engineMotionHistory(uint8_t* out, int max) {
    int n = s_motionN < max ? s_motionN : max;
    int start = (s_motionHead - n + (int)sizeof(s_motionHist)) % (int)sizeof(s_motionHist);
    for (int i = 0; i < n; i++) out[i] = s_motionHist[(start + i) % (int)sizeof(s_motionHist)];
    return n;
}

// ---------------- CYD -> helper config / CSI beacon ----------------
static void cfgTask(void*) {
    CydCfg c = {};
    c.magic = kMagic;
    c.type = MSG_CYD_CFG;
    c.ver = kProtoVer;
    TickType_t last = xTaskGetTickCount();
    for (;;) {
        // STANDALONE: the CYD is a transmitter too (CYD->helper link), 50 Hz. Otherwise 1 Hz.
        vTaskDelayUntil(&last, pdMS_TO_TICKS(S.mode == MODE_STANDALONE ? 20 : 1000));
        c.mode = S.mode;
        c.channel = radioChannel();
        memcpy(c.apBssid, S.apBssid, 6);
        c.pingHz = S.pingHz;
        c.cfgId = S.cfgId;
        radioEspNowBroadcast(&c, sizeof(c));
    }
}

// ---------------- helper hunt: find the helper's channel when nothing is heard ----------------
static void huntTask(void*) {
    uint8_t ch = 1;
    for (;;) {
        vTaskDelay(pdMS_TO_TICKS(400));
        uint32_t now = millis();
        bool helperQuiet = s_hlpMs == 0 || now - s_hlpMs > 15000;
        bool apQuiet = s_lastApPktMs == 0 || now - s_lastApPktMs > 15000;
        if (s_joined || S.mode == MODE_STANDALONE || !helperQuiet || !apQuiet || now < 20000) {
            if (s_hunting) {
                s_hunting = false;
                if (s_hlpMs && now - s_hlpMs < 1000) {  // found it: keep this channel
                    S.channel = radioChannel();
                    settingsSave(S);
                } else {
                    radioSetChannel(S.channel);
                }
            }
            continue;
        }
        s_hunting = true;
        ch = ch % 13 + 1;
        radioSetChannel(ch);
    }
}

// ---------------- bring-up ----------------
static void radioUp() {
    WiFi.persistent(false);
    WiFi.setAutoReconnect(true);
    const char* ssid = S.mode == MODE_HOTSPOT ? credentials().hotspotSsid : S.mode == MODE_ROUTER ? credentials().wifiSsid : "";
    const char* pass = S.mode == MODE_HOTSPOT ? credentials().hotspotPass : credentials().wifiPass;
    WiFi.mode(WIFI_STA);
    if (ssid && *ssid) {
        Serial.printf("[cyd] joining AP (%s mode) for the dashboard%s...\n", modeName(S.mode),
                      " and sensing pings");
        WiFi.begin(ssid, pass);
        uint32_t t0 = millis();
        while (WiFi.status() != WL_CONNECTED && millis() - t0 < 15000) delay(100);
        s_joined = WiFi.status() == WL_CONNECTED;
    }
    if (s_joined) {
        configTime(0, 0, "pool.ntp.org", "time.nist.gov");  // wall clock for event timestamps (UTC; tz from the dashboard)
        S.channel = WiFi.channel();
        if (macIsZero(S.apBssid)) memcpy(S.apBssid, WiFi.BSSID(), 6);
        // A lone receiver needs regular packets too: quiet routers otherwise
        // leave CSI timing dependent on unrelated household traffic.
        if (!radioPingStart((uint32_t)WiFi.gatewayIP(), S.pingHz < 50 ? 50 : S.pingHz))
            Serial.println("# sensing pings unavailable; CSI depends on existing AP traffic");
    } else {
        // dashboard soft-AP on the sensing channel (beacons only add another quiet transmitter)
        uint8_t m[6];
        esp_read_mac(m, ESP_MAC_WIFI_STA);
        char apName[20];
        snprintf(apName, sizeof(apName), "CYD-CSI-%02X%02X", m[4], m[5]);
        uint8_t ch = S.channel >= 1 && S.channel <= 13 ? S.channel : 6;
        WiFi.disconnect(false, false);
        WiFi.mode(WIFI_AP_STA);
        s_softAp = WiFi.softAP(apName, credentials().apPass, ch, 0, 2);
        radioSetChannel(ch);
    }
    esp_wifi_set_ps(WIFI_PS_NONE);
    if (!macIsZero(S.apBssid) && S.mode != MODE_STANDALONE) { setVol(s_apMac, S.apBssid); s_haveAp = true; }
    if (!macIsZero(S.helperMac)) { setVol(s_helperMac, S.helperMac); s_haveHelper = true; }
    // In PERIMETER only the elected master advertises cyd-csi.local (avoids a clash
    // when more than one CYD is on the same group).
    if (S.mode != MODE_PERIMETER) {
        MDNS.begin("cyd-csi");
        MDNS.addService("http", "tcp", 80);
    }
}

// PERIMETER: the base runs the perimeter node + map; this task feeds the shared Snapshot
struct PerimSnapCtx {
    perim::ContactEst c;
    int nodes, links, freshLinks;
};
static void perimSnapPeek(perim::PerimMap& m, void* ctx) {
    PerimSnapCtx* p = (PerimSnapCtx*)ctx;
    p->c = m.contact;
    p->freshLinks=0;
    uint32_t now=millis();
    for(const auto& link:m.links) if(link.used && ((link.tAB && now-link.tAB<3500)||(link.tBA && now-link.tBA<3500)))p->freshLinks++;
    p->nodes = m.nodeCount();
    p->links = m.linkCount();
}

static void perimSnapTask(void*) {
    TickType_t last = xTaskGetTickCount();
    uint32_t lastP = 0;
    for (;;) {
        vTaskDelayUntil(&last, pdMS_TO_TICKS(200));
        uint32_t now = millis();
        PerimSnapCtx px = {};
        perimWithMap(perimSnapPeek, &px);  // no 12 KB copy, just the contact + counts
        const perim::ContactEst& c = px.c;
        Snapshot sn = {};
        uint32_t calMs = perim::PerimLink::kWarmMs + perim::PerimLink::kCalMs;
        sn.calibPct = now < calMs + 3000 ? (int)(now * 100 / (calMs + 3000)) : 100;
        sn.state = px.freshLinks==0 ? Presence::NoSignal : sn.calibPct < 100 ? Presence::Calibrating : c.active ? Presence::Moving : Presence::Empty;
        sn.motionLevel = (int)(c.strength * 50 > 255 ? 255 : c.strength * 50);
        sn.contact = c.active;
        sn.contactAgeMs = c.active ? now - c.sinceMs : 0;
        sn.strength = c.strength;
        sn.trend = c.trend;
        sn.contactLink = -1;
        sn.zone = -1;
        sn.bpm = 0;
        sn.mode = S.mode;
        sn.channel = radioChannel();
        sn.softAp = s_softAp;
        sn.helperSeen = px.nodes > 1;
        sn.csiSeen = radioCsiSeen();
        sn.csiDropped = radioCsiDropped();
        sn.uptimeS = now / 1000;
        portENTER_CRITICAL(&s_snapMux);
        s_snap = sn;
        portEXIT_CRITICAL(&s_snapMux);
        s_motionHist[s_motionHead] = (uint8_t)(sn.motionLevel > 255 ? 255 : sn.motionLevel);
        s_motionHead = (s_motionHead + 1) % (int)sizeof(s_motionHist);
        if (s_motionN < (int)sizeof(s_motionHist)) s_motionN++;
        if (S.csvMode && now - lastP >= 1000) {
            lastP = now;
            Serial.printf("P,%u,%d,%.0f,%.0f,%d,%.2f,%d,%d,%d\n", (unsigned)now, c.active, c.x, c.y, c.trend, c.strength,
                          c.nLinks, px.nodes, px.links);
        }
    }
}

void engineBegin() {
    settingsLoad(S);
#if defined(CSI_CYD_NODE) || defined(CSI_NODE_ONLY)
    S.mode = MODE_PERIMETER;
#endif
#ifdef CSI_ROLE_CYD
    runtime::configure(S.mode==MODE_PERIMETER,true);
#else
    runtime::configure(S.mode==MODE_PERIMETER,false);
#endif
    perimLoadUi();
    Serial.printf("# S3NS3M31 startup mode=%s\n", modeName(S.mode));
    s_bootMode = S.mode;
    if (S.mode == MODE_PERIMETER) {
        S.channel = CFG_PERIM_CHANNEL;
        s_zoneMux = static_cast<SemaphoreHandle_t>(runtime::createMutex(runtime::Mutex::Zones));
        if (!LittleFS.begin(true)) Serial.println("[cyd] LittleFS mount failed");
        zonesLoad();
        radioUp();  // dashboard soft-AP on the perimeter channel
        fieldInstall();  // field-test hooks on top of the map runtime (perim_base never includes field_base)
        perimBegin();
        if(!perimActive())return;
        Serial.printf("[cyd] PERIMETER base id %04X group %08X ch %u\n", perimSelfId(), (unsigned)perimGroupId(),
                      (unsigned)CFG_PERIM_CHANNEL);
        runtime::startTask(runtime::Task::Snapshot,perimSnapTask);
        return;
    }
    s_links = runtime::makeArray<LinkTracker>(runtime::Memory::ClassicLinks,kNumLinks);
    if(!s_links){Serial.println("# resource fault: sensing buffers unavailable");return;}
    s_zoneMux = static_cast<SemaphoreHandle_t>(runtime::createMutex(runtime::Mutex::Zones));
    if (!LittleFS.begin(true)) Serial.println("[cyd] LittleFS mount failed");
    radioUp();
    // A lone, unconfigured control center can use ambient AP frames without a helper.
    // Keep SETUP > SCAN available so the operator can choose a different authorized AP.
    if (S.mode == MODE_ROUTER && !s_joined && !s_haveAp) {
        ApSeen aps[16];
        int n = radioBeaconScan(aps, 16);
        Serial.printf("# solo WiFi survey: %d APs; sensing needs received CSI frames\n", n);
        for (int i=0; i<n; i++) Serial.printf("# AP ch=%u rssi=%d %s\n", aps[i].channel, aps[i].rssi, aps[i].ssid);
        if (n > 0) {
            memcpy(S.apBssid, aps[0].bssid, 6);
            S.channel = aps[0].channel;
            setVol(s_apMac, aps[0].bssid);
            s_haveAp = true;
            radioSetChannel(S.channel);
            Serial.printf("# solo: using strongest AP on channel %u; SETUP > SCAN to change\n", S.channel);
        }
    }
    s_q = static_cast<QueueHandle_t>(runtime::createQueue(runtime::Queue::ClassicCsi,sizeof(RawCsi)));
    if(!s_q){Serial.println("# resource fault: CSI queue unavailable");return;}
    radioCsiStart(s_q, linkFilter);
    radioPromiscuous(true);
    if (!radioEspNowStart(onEspNow)) Serial.println("[cyd] ESP-NOW init failed");
    s_pe.begin(millis(), (uint32_t)S.baselineSec * 1000);
    runtime::startTask(runtime::Task::Pipeline,pipelineTask);
    runtime::startTask(runtime::Task::Config,cfgTask);
    runtime::startTask(runtime::Task::Hunt,huntTask);
    zonesLoad();
}

void settingsApplyLive() {
    // remember the helper we found so the next boot filters it from the first packet
    if (s_haveHelper) for (int i = 0; i < 6; i++) S.helperMac[i] = s_helperMac[i];
    settingsSave(S);
}

void settingsApplyRestart() {
    uint8_t bootMode = s_bootMode;
    if (S.mode == MODE_PERIMETER) S.channel = CFG_PERIM_CHANNEL;
    else if (bootMode == MODE_PERIMETER && S.channel == CFG_PERIM_CHANNEL)
        S.channel = S.mode == MODE_STANDALONE ? CFG_STANDALONE_CHANNEL : CFG_WIFI_CHANNEL;
    S.cfgId++;
    if (s_haveHelper) for (int i = 0; i < 6; i++) S.helperMac[i] = s_helperMac[i];
    settingsSave(S);
    // let the helper hear the new settings a few times before we reboot
    CydCfg c = {};
    c.magic = kMagic;
    c.type = MSG_CYD_CFG;
    c.ver = kProtoVer;
    c.mode = S.mode;
    c.channel = S.channel;
    memcpy(c.apBssid, S.apBssid, 6);
    c.pingHz = S.pingHz;
    c.cfgId = S.cfgId;
    for (int i = 0; i < 20; i++) { radioEspNowBroadcast(&c, sizeof(c)); delay(50); }
    ESP.restart();
}

void engineRebaseline() {
    if (S.mode == MODE_PERIMETER) perimRebaseline();
    else s_rebaseline = true;
}

bool engineHasIp(char* out, int n) {
    if (s_joined) { snprintf(out, n, "%s", WiFi.localIP().toString().c_str()); return true; }
    if (s_softAp) { snprintf(out, n, "%s", WiFi.softAPIP().toString().c_str()); return true; }
    return false;
}

int engineScanAps(ApSeen* out, int max) { return radioBeaconScan(out, max); }

// field-test serial commands (same actions as the FIELD tab and /api/*); true when handled
static bool fieldSerial(const char* line) {
    using namespace csi::field;
    unsigned a, b, id;
    float f1, f2;
    int i1, pin;
    char kind[12], low[8];
    if (!strcmp(line, "displaytest")) {fieldDisplayTest(false);return true;}
    if (!strcmp(line, "alerttest")) {fieldDisplayTest(true);return true;}
    if (!strcmp(line, "arm")) fieldArm(ARM_ARMED);
    else if (!strcmp(line, "disarm")) fieldArm(ARM_DISARMED);
    else if (!strcmp(line, "quiet")) fieldArm(ARM_QUIET);
    else if (!strcmp(line, "walk on") || !strcmp(line, "walk")) fieldWalk(true);
    else if (!strcmp(line, "walk off")) fieldWalk(false);
    else if (!strcmp(line, "testmode on")) fieldTest(true);
    else if (!strcmp(line, "testmode off")) fieldTest(false);
    else if (!strcmp(line, "invert on")) fieldInvert(true);
    else if (!strcmp(line, "invert off")) fieldInvert(false);
    else if (!strcmp(line, "learn stop")) perimLearnCancel();
    else if (sscanf(line, "learn %d", &i1) == 1 && i1 >= 5 && i1 <= 300) perimLearn((uint32_t)i1 * 1000u);
    else if (!strcmp(line, "learn")) perimLearn(30000);
    else if (!strcmp(line, "tunes reset")) perimClearTunes();
    else if (sscanf(line, "tune %x %x %f %f %d", &a, &b, &f1, &f2, &i1) == 5) perimSetTune((uint16_t)a, (uint16_t)b, f1, f2, i1);
    else if (sscanf(line, "outnode %x %d %11s %7s", &id, &pin, kind, low) >= 2) {
        if (pin < 0) kind[0] = 0;
        OutKind k = pin < 0 ? OUT_OFF : outKindFromName(kind);
        perim::nodeSendOut((uint16_t)id, pin, k, !strcmp(low, "low"), defaultMask(k));
    } else if (sscanf(line, "out %d %11s %7s", &pin, kind, low) >= 1) {
        OutKind k = pin < 0 ? OUT_OFF : outKindFromName(kind);
        const char* why = outPinProblem(pin, true);
        if (why) Serial.printf("# out: GPIO %d rejected (%s)\n", pin, why);
        else fieldQueueOut(pin, k, !strcmp(low, "low"), defaultMask(k));
    } else if (!strncmp(line, "chirp", 5)) {
        const char* k = line[5] == ' ' ? line + 6 : "test";
        AlertKind ak = alertFromName(k);
        if (ak != AK_NONE) fieldChirp(ak);
    } else if (!strcmp(line, "events clear")) fieldClearLog();
    else if (!strcmp(line, "events")) {
        static Event* ev = nullptr;
        if (!ev) ev = runtime::makeArray<Event>(runtime::Memory::SerialEvents,kLogMax);
        if(!ev){Serial.println("# event scratch unavailable");return true;}
        int n = fieldEvents(ev, kLogMax);
        char row[160];
        csvHeader(row, sizeof(row));
        Serial.print(row);
        for (int i = n - 1; i >= 0; i--) { csvRow(row, sizeof(row), ev[i], fieldTz()); Serial.print(row); }
    } else if (!strcmp(line, "wiz start")) fieldWizStart();
    else if (!strcmp(line, "wiz next")) fieldWizNext();
    else if (!strcmp(line, "wiz back")) fieldWizBack();
    else if (!strcmp(line, "wiz skip")) fieldWizSkip();
    else if (!strcmp(line, "wiz stop")) fieldWizStop();
    else if (sscanf(line, "wiz cal %f", &f1) == 1) { if (!fieldWizCal(f1)) Serial.println("# wiz cal: needs the AT B step and 0.1..200 m"); }
    else if (sscanf(line, "time %u %d", &a, &i1) == 2) fieldSyncTime(a, i1);
    else return false;
    (void)f2;
    return true;
}

static bool serialDiagnostics(const char* line) {
    if(!strcmp(line,"resources")){runtime::report();return true;}
    if(!strcmp(line,"diagnostics")) {
        Snapshot snapshot; engineSnapshot(snapshot);
        FieldView view; fieldView(view);
        auto heap8=runtime::usableHeap();
        Serial.printf("# diagnostics state=%s mode=%s channel=%u master=%u node=%u heap=%u maxBlock=%u usable8=%u largest8=%u CSI=%u dropped=%u setupDone=%u displayTest=%u style=%s\n",presenceName(snapshot.state),modeName(S.mode),snapshot.channel,perimIsMaster(),perimNodeNum(),(unsigned)ESP.getFreeHeap(),(unsigned)ESP.getMaxAllocHeap(),(unsigned)heap8.freeBytes,(unsigned)heap8.largestBlock,(unsigned)snapshot.csiSeen,(unsigned)snapshot.csiDropped,credentials().setupDone,view.displayTest,perimTheme()==THEME_COLOR?"color":"1-bit");
        return true;
    }
    return false;
}

static bool serialSettings(const char* line) {
    int v;
    if (sscanf(line, "csv %d", &v) == 1 && v >= 0 && v <= 2) { S.csvMode = v; settingsSave(S); }
    else if (!strncmp(line, "label ", 6)) { strncpy(s_label, line + 6, sizeof(s_label) - 1); s_label[sizeof(s_label) - 1] = 0; }
    else if (!strcmp(line, "label")) s_label[0] = 0;
    else if (!strcmp(line, "rebaseline")) engineRebaseline();
    else if (sscanf(line, "mode %d", &v) == 1 && v >= 0 && v < MODE_COUNT) { S.mode = v; S.channel = v == MODE_STANDALONE ? CFG_STANDALONE_CHANNEL : v == MODE_PERIMETER ? CFG_PERIM_CHANNEL : S.channel; settingsApplyRestart(); }
    else if (sscanf(line, "chan %d", &v) == 1 && v >= 1 && v <= 13) { S.channel = v; settingsApplyRestart(); }
    else if (!strcmp(line, "factory")) { settingsDefaults(S); settingsSave(S); zonesClear(); ESP.restart(); }
    else return false;
    return true;
}

static bool serialLayout(const char* line) {
    int v;
    if (!strncmp(line, "shape ", 6)) {
        perim::LayoutShape sh = perim::shapeFromName(line + 6);
        perimSetShape(sh, perimCircleN());
        Serial.printf("# shape %s\n", perim::shapeName(sh));
    } else if (sscanf(line, "circlen %d", &v) == 1 && v >= 3 && v <= 23) {
        perimSetShape(perimShape(), v);
    } else if (!strcmp(line, "auto") || !strcmp(line, "ring")) {
        if (perimActive()) perimAutoLayout();
    } else if (!strcmp(line, "units m")) { perimSetUnits(perim::UNIT_M); perim::nodeSetUnits(perim::UNIT_M); }
    else if (!strcmp(line, "units ft")) { perimSetUnits(perim::UNIT_FT); perim::nodeSetUnits(perim::UNIT_FT); }
    else if (!strncmp(line, "view ", 5)) {
        const char* vname = line + 5;
        if (!strcmp(vname, "links")) perimSetView(perim::VIEW_LINKS);
        else if (!strcmp(vname, "grid")) perimSetView(perim::VIEW_GRID);
        else perimSetView(perim::VIEW_BOTH);
    } else if (!strcmp(line, "grid square")) {
        perimSetGrid(perim::GRID_SQUARE, 0, 0, 0);
    } else if (!strcmp(line, "grid pie")) {
        perimSetGrid(perim::GRID_PIE, 0, 0, 0);
    } else return false;
    return true;
}

static bool serialPlacement(const char* line) {
    unsigned id, sl, x, y;
    char mac[24];
    if (sscanf(line, "slot %x %u", &id, &sl) == 2) perimAssignSlot((uint16_t)id, (int)sl);
    else if (sscanf(line, "unslot %x", &id) == 1) perimAssignSlot((uint16_t)id, -1);
    else if (sscanf(line, "slotmac %23s %u", mac, &sl) == 2) {
        uint8_t m[6];
        if (parseMac(mac, m)) perimAssignSlot(perim::nodeIdFromMac(m), (int)sl);
    } else if (sscanf(line, "place %x %u %u", &id, &x, &y) == 3) perimPlace((uint16_t)id, (int)x, (int)y);
    else return false;
    return true;
}

static bool serialDisplay(const char* line) {
    unsigned id;
    int v;
    if (!strcmp(line, "theme color")) perimSetTheme(THEME_COLOR);
    else if (!strcmp(line, "theme retro")) perimSetTheme(THEME_RETRO);
    else if (!strcmp(line, "display all on")) perimSetDisplays(0, true);
    else if (!strcmp(line, "display all off")) perimSetDisplays(0, false);
    else if (sscanf(line, "display %x %d", &id, &v) == 2) perimSetDisplays((uint16_t)id, v != 0);
    else return false;
    return true;
}

static bool serialRanging(const char* line) {
    unsigned id, idb;
    float deg, d, rssi;
    if (sscanf(line, "bearing %f", &deg) == 1) perimSetBearing(deg);
    else if (sscanf(line, "orient %f", &deg) == 1) perim::nodeSetOrient(deg);
    else if (sscanf(line, "cal %f %f", &d, &rssi) == 2) perimCalibrate(d, rssi);
    else if (sscanf(line, "tape %x %x %f", &id, &idb, &d) == 3) perimSetTape((uint16_t)id, (uint16_t)idb, d);
    else if (sscanf(line, "untape %x %x", &id, &idb) == 2) perimClearTape((uint16_t)id, (uint16_t)idb);
    else return false;
    return true;
}

static bool serialGrid(const char* line) {
    int n;
    if (sscanf(line, "gridn %d", &n) == 1 && n >= 1) perimSetGrid(perim::GRID_SQUARE, (uint8_t)n, 0, 0);
    else if (sscanf(line, "wedges %d", &n) == 1 && n >= 1) perimSetGrid(perim::GRID_PIE, 0, (uint8_t)n, 0);
    else if (sscanf(line, "rings %d", &n) == 1 && n >= 1) perimSetGrid(perimGridKind() == perim::GRID_PIE ? perim::GRID_PIE : perim::GRID_PIE, 0, 0, (uint8_t)n);
    else return false;
    return true;
}

// Serial commands for offline work; handlers return false only for an unmatched command.
void engineSerialCommand(const char* line) {
    if (serialDiagnostics(line) || serialSettings(line) || serialLayout(line) ||
        serialPlacement(line) || serialDisplay(line) || serialRanging(line) ||
        serialGrid(line) || fieldSerial(line)) return;
    Serial.println("# commands: csv 0|1|2 | label <name> | label | rebaseline | mode 0|1|2|3 | chan <1-13> | "
                            "shape auto|line|triangle|square|pentagon|hexagon|heptagon|octagon|circle | circlen N | "
                            "slot <idhex> N | unslot <idhex> | slotmac aa:bb:cc:dd:ee:ff N | auto | "
                            "units m|ft | bearing <deg> | orient <deg> | cal <m> <rssi> | tape <a> <b> <m> | "
                            "grid square|pie | gridn N | wedges N | rings N | view links|grid|both | "
                            "theme color|retro | display all on|off | display <idhex> 0|1 | factory | "
                            "arm | disarm | quiet | walk on|off | testmode on|off | invert on|off | learn <s> | learn stop | "
                            "tune <a> <b> <sens> <thr> <clearms> | tunes reset | out <pin|-1> <buzzer|piezo|relay> [low] | "
                            "outnode <idhex> <pin|-1> <kind> [low] | chirp <kind> | events | events clear | "
                            "wiz start|next|back|skip|stop | wiz cal <m> | time <epoch> <tzmin>");
}

}  // namespace app
