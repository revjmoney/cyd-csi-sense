// SPDX-License-Identifier: GPL-3.0-or-later
// CYD-CSI-SENSE by JMSCNC, Copyright (C) 2026 Rev. J. Money / JMSCNC (jmscnc.com).
// Licensed GPL-3.0-or-later; keep this attribution (GPLv3 section 7(b), see NOTICE.md).
//
// Helper firmware for a plain ESP32 dev board (on a breakout / terminal board).
//   * transmits ESP-NOW broadcasts at a fixed rate  -> helper->CYD link (measured by the CYD)
//   * ROUTER / HOTSPOT: joins the AP and pings the gateway ~50..100x/s so the AP keeps
//     sending reply frames (router->helper and router->CYD links), and stops a phone
//     hotspot from dozing into power save
//   * STANDALONE: runs its own soft-AP on a fixed channel, no outside WiFi needed; the
//     CYD answers with ESP-NOW so CYD->helper is measured too
//   * captures CSI itself and ships compact 10 Hz features (26 numbers) to the CYD inside
//     every ESP-NOW packet
//   * PERIMETER (mode 3, or always in the "node" build): becomes a perimeter node: auto-joins
//     other units on CFG_PERIM_CHANNEL, scores every neighbour link and relays summaries
//     toward the CYD base (see src/common/perimeter.h)
// The ping session and ESP-NOW setup are adapted from Espressif esp-csi (Apache-2.0),
// see src/common/csi_radio.cpp and NOTICE.md.
#include <Arduino.h>
#include <math.h>
#include <Preferences.h>
#include <WiFi.h>
#include <esp_wifi.h>

#include "app_config.h"
#include "csi_dsp.h"
#include "csi_radio.h"
#include "field.h"
#include "out_gpio.h"
#include "perim_node.h"
#include "proto.h"
#include "sensing.h"
#include "settings.h"

using namespace csi;

static constexpr int kLedPin = 2;
static Settings S;
static QueueHandle_t s_q;
static volatile uint8_t s_srcMac[6];      // AP BSSID (router/hotspot) or CYD MAC (standalone)
static volatile bool s_haveSrc = false;
static LinkFrontEnd s_fe;
static portMUX_TYPE s_binMux = portMUX_INITIALIZER_UNLOCKED;
static Bin s_bin;
static uint16_t s_binSeq = 0;
static float s_rate = 0;
static uint8_t s_flags = 0;
static bool s_joined = false;
static bool s_csv = false;
static volatile uint32_t s_cfgRx = 0;
static volatile bool s_restart = false;

#ifdef CSI_NODE_ONLY
static constexpr bool kNodeBuild = true;
#else
static constexpr bool kNodeBuild = false;
#endif
static bool s_perim = false;

static int linkFilter(const uint8_t* mac) {
    if (!s_haveSrc) return -1;
    for (int i = 0; i < 6; i++) if (mac[i] != s_srcMac[i]) return -1;
    return LINK_ROUTER_HELPER;  // "AP>HLP", or "CYD>HLP" in standalone
}

static void setSource(const uint8_t* mac) {
    for (int i = 0; i < 6; i++) s_srcMac[i] = mac[i];
    s_haveSrc = !macIsZero(mac);
}

// CYD -> helper settings / CSI packets (WiFi task: keep short)
static void onEspNow(const uint8_t* mac, const uint8_t* data, int len) {
    if (len != (int)sizeof(CydCfg)) return;
    CydCfg c;
    memcpy(&c, data, sizeof(c));
    if (c.magic != kMagic || c.type != MSG_CYD_CFG || c.ver != kProtoVer) return;
    if (kNodeBuild) return;  // a dedicated perimeter node never leaves PERIMETER
    s_cfgRx++;
    if (memcmp(S.cydMac, mac, 6) != 0) {
        memcpy(S.cydMac, mac, 6);
        if (S.mode == MODE_STANDALONE) setSource(mac);
    }
    if (c.cfgId == S.cfgId) return;
    bool modeChange = c.mode != S.mode && c.mode < MODE_COUNT;
    bool chanChange = c.channel != S.channel && c.channel >= 1 && c.channel <= 13 && !s_joined;
    S.cfgId = c.cfgId;
    if (c.mode < MODE_COUNT) S.mode = c.mode;
    if (c.channel >= 1 && c.channel <= 13 && !s_joined) S.channel = c.channel;
    if (!s_joined && !macIsZero(c.apBssid) && S.mode != MODE_STANDALONE) {
        memcpy(S.apBssid, c.apBssid, 6);
        setSource(c.apBssid);
    }
    if (c.pingHz >= 10 && c.pingHz <= 100) S.pingHz = c.pingHz;
    s_restart = modeChange || chanChange;  // saved + applied from loop()
}

static bool joinAp(const char* ssid, const char* pass) {
    if (!ssid || !*ssid) return false;
    Serial.printf("[helper] joining AP (%s mode)...\n", modeName(S.mode));
    WiFi.begin(ssid, pass);
    uint32_t t0 = millis();
    while (WiFi.status() != WL_CONNECTED && millis() - t0 < 15000) delay(100);
    if (WiFi.status() != WL_CONNECTED) {
        Serial.println("[helper] join failed, continuing without it");
        WiFi.disconnect(true, false);
        return false;
    }
    S.channel = WiFi.channel();
    memcpy(S.apBssid, WiFi.BSSID(), 6);
    return true;
}

static void radioUp() {
    WiFi.persistent(false);
    WiFi.setAutoReconnect(true);
    if (S.mode == MODE_STANDALONE) {
        WiFi.mode(WIFI_AP_STA);
        char ssid[20];
        uint8_t m[6];
        esp_read_mac(m, ESP_MAC_WIFI_STA);
        snprintf(ssid, sizeof(ssid), "CSI-HLP-%02X%02X", m[4], m[5]);
        WiFi.softAP(ssid, CFG_STANDALONE_AP_PASS, S.channel, 0, 1);
        s_flags |= HF_SOFTAP;
        if (!macIsZero(S.cydMac)) setSource(S.cydMac);
    } else {
        WiFi.mode(WIFI_STA);
        const char* ssid = S.mode == MODE_HOTSPOT ? CFG_HOTSPOT_SSID : CFG_WIFI_SSID;
        const char* pass = S.mode == MODE_HOTSPOT ? CFG_HOTSPOT_PASS : CFG_WIFI_PASS;
        s_joined = joinAp(ssid, pass);
        if (s_joined) {
            s_flags |= HF_JOINED;
            uint16_t hz = S.mode == MODE_HOTSPOT ? (S.pingHz < 50 ? 50 : S.pingHz) : S.pingHz;
            if (radioPingStart((uint32_t)WiFi.gatewayIP(), hz)) s_flags |= HF_PINGING;
        } else {
            radioSetChannel(S.channel);
        }
        setSource(S.apBssid);
    }
    esp_wifi_set_ps(WIFI_PS_NONE);  // power save off: steady packet timing
    if (!s_joined && S.mode != MODE_STANDALONE) radioSetChannel(S.channel);
}

static void processTask(void*) {
    RawCsi r;
    uint32_t lastRateMs = millis(), pk0 = 0;
    for (;;) {
        if (xQueueReceive(s_q, &r, pdMS_TO_TICKS(20)) == pdTRUE) {
            s_fe.push(r.buf, r.len, r.fwi, r.rssi, r.ms);
            if (s_csv) {  // esp-csi style CSI_DATA line (see NOTICE.md)
                Serial.printf("CSI_DATA,%u,%02x:%02x:%02x:%02x:%02x:%02x,%d,%u,%u,%u,%u,%u,%d,%u,%u,%u,%u,%u,128,%u,\"[",
                              (unsigned)s_fe.packets(), r.mac[0], r.mac[1], r.mac[2], r.mac[3], r.mac[4], r.mac[5], r.rssi,
                              r.rate, r.sigMode, r.mcs, r.cwb, 0, r.noise, r.channel, r.secondary, (unsigned)r.localTs, 0,
                              (unsigned)r.ms, r.fwi);
                for (int i = 0; i < 128; i++) Serial.printf(i ? ",%d" : "%d", r.buf[i]);
                Serial.print("]\"\n");
            }
        }
        uint32_t now = millis();
        Bin b;
        if (s_fe.poll(now, b)) {
            portENTER_CRITICAL(&s_binMux);
            s_bin = b;
            s_binSeq++;
            portEXIT_CRITICAL(&s_binMux);
        }
        if (now - lastRateMs >= 1000) {
            s_rate = (s_fe.packets() - pk0) * 1000.0f / (now - lastRateMs);
            pk0 = s_fe.packets();
            lastRateMs = now;
        }
    }
}

static void txTask(void*) {
    HelperFeat p = {};
    p.magic = kMagic;
    p.type = MSG_HELPER_FEAT;
    p.ver = kProtoVer;
    uint16_t lastBin = 0xffff;
    uint32_t lastFresh = 0;
    TickType_t last = xTaskGetTickCount();
    for (;;) {
        uint16_t hz = S.txHz < 10 ? 10 : S.txHz > 200 ? 200 : S.txHz;
        TickType_t period = pdMS_TO_TICKS(1000 / hz);
        vTaskDelayUntil(&last, period ? period : 1);
        Bin b;
        uint16_t seq;
        portENTER_CRITICAL(&s_binMux);
        b = s_bin;
        seq = s_binSeq;
        portEXIT_CRITICAL(&s_binMux);
        if (seq != lastBin) { lastBin = seq; lastFresh = millis(); }
        p.mode = S.mode;
        p.flags = s_flags | ((millis() - lastFresh < 500 && seq) ? HF_HAVE_BIN : 0);
        p.seq++;
        p.binSeq = seq;
        p.count = b.count > 255 ? 255 : b.count;
        p.rssi = (int8_t)b.rssi;
        p.channel = radioChannel();
        memcpy(p.apBssid, S.apBssid, 6);
        p.pktRate = (uint16_t)s_rate;
        for (int i = 0; i < kBands; i++) p.band[i] = q16(b.band[i]);
        for (int i = 0; i < kPdBands; i++) p.pd[i] = q16(b.pd[i]);
        radioEspNowBroadcast(&p, sizeof(p));
        if ((p.seq & 0x3f) == 0) digitalWrite(kLedPin, !digitalRead(kLedPin));
    }
}

static void printPerimStatus() {
    perim::NodeStats st = perim::nodeStats();
    Serial.printf("[node] %s %s n%u joinSeq=%u id=%04X group=%08X ch=%u hops=%s nbrs=%d vbat=%umV beacons=%u sum=%u "
                  "relayed=%u rejected=%u csi=%u drop=%u%s\n",
                  CSI_SENSE_VERSION, st.isMaster ? "MASTER" : "follower", st.nodeNum, (unsigned)st.joinSeq, st.id,
                  (unsigned)st.group, radioChannel(), st.hops == 0xff ? "?" : String(st.hops).c_str(),
                  st.neighbors, st.vbatMv, (unsigned)st.beaconsTx, (unsigned)st.summariesTx, (unsigned)st.relayed,
                  (unsigned)st.rejected, (unsigned)st.csi, (unsigned)st.dropped, CFG_PERIM_LOW_POWER ? " LOWPOWER" : "");
    perim::LinkView lv[perim::kMaxNbr];
    int n = perim::nodeLinks(lv, perim::kMaxNbr);
    perim::LayoutCache lc;
    bool haveLay = perim::nodeCopyLayout(lc);
    perim::Units u = perim::nodeUnits();
    const char* us = perim::unitLenSuffix(u);
    auto findRow = [&](uint16_t id, float& x, float& y) -> bool {
        if (!haveLay) return false;
        for (int k = 0; k < lc.n; k++)
            if (lc.nodes[k].id == id) { x = lc.nodes[k].xcm / 100.f; y = lc.nodes[k].ycm / 100.f; return true; }
        return false;
    };
    float mx = 0, my = 0;
    bool haveMe = findRow(st.id, mx, my);
    for (int i = 0; i < n; i++) {
        Serial.printf("[node]   link %04X->me score %.2f%s rssi %.0f %.1f/s hops %u vbat %u", lv[i].id, lv[i].score,
                      lv[i].calibrated ? "" : " (calibrating)", lv[i].rssi, lv[i].rate, lv[i].hops, lv[i].vbat);
        perim::RangeModel rm = haveLay ? lc.range : perim::RangeModel();
        perim::LinkRange lr = perim::linkRange(st.id, lv[i].id, lv[i].rssi, rm, nullptr, 0);
        float px, py;
        bool haveP = findRow(lv[i].id, px, py);
        if (haveMe && haveP) {
            float dx = px - mx, dy = py - my;
            float d = sqrtf(dx * dx + dy * dy);
            float ang = atan2f(dy, dx) * 180.f / 3.14159265f - perim::nodeOrient();
            while (ang < 0) ang += 360;
            while (ang >= 360) ang -= 360;
            Serial.printf("  dist %.1f %s %sest.  bearing %.0f deg (layout, not sensing)",
                          perim::toDispLen(d, u), us, rm.calibrated ? "" : "uncal. ", ang);
        } else if (lr.valid) {
            Serial.printf("  dist %.1f %s %sest. ± %.1f %s",
                          perim::toDispLen(lr.meters, u), us, lr.calibrated ? "" : "uncal. ",
                          perim::toDispLen(lr.uncert, u), us);
        }
        Serial.printf("\n");
    }
}

static void printStatus() {
    if (s_perim) { printPerimStatus(); return; }
    char ap[18], cyd[18];
    macToStr(S.apBssid, ap);
    macToStr(S.cydMac, cyd);
    Serial.printf("[helper] %s  mode=%s ch=%u joined=%d ping=%d softap=%d tx=%uHz  rx-link %.1f pkt/s  "
                  "seen=%u dropped=%u outliers=%u cfg-rx=%u  ap=%s cyd=%s\n",
                  CSI_SENSE_VERSION, modeName(S.mode), radioChannel(), s_joined, radioPinging(), !!(s_flags & HF_SOFTAP),
                  S.txHz, s_rate, (unsigned)radioCsiSeen(), (unsigned)radioCsiDropped(), (unsigned)s_fe.outliers(),
                  (unsigned)s_cfgRx, ap, cyd);
}

// ---- field outputs on bare nodes (buzzer / piezo / relay on one GPIO) ----
// PC_OUT arrives on the WiFi task: queue it, apply it from loop() (NVS writes off the WiFi task).
static volatile bool s_outPending = false;
static csi::field::OutCfg s_outNew;
static volatile uint32_t s_ledFlashUntil = 0;
static void onOutCmd(int pin, uint8_t kind, bool low, uint16_t mask) {
    s_outNew.pin = (int8_t)pin;
    s_outNew.kind = (csi::field::OutKind)kind;
    s_outNew.activeLow = low;
    s_outNew.mask = mask;
    s_outPending = true;
}
static void onAlertCmd(uint8_t k, const perim::PState&) {
    csi::field::outFire((csi::field::AlertKind)k);
    if (k == csi::field::AK_WALK || k == csi::field::AK_TEST) s_ledFlashUntil = millis() + 400;  // walk-test flash
}
static void applyOut(const csi::field::OutCfg& c) {
    if (!csi::field::outSetConfig(c)) Serial.printf("[out] rejected: %s\n", csi::field::outLastError());
    csi::field::OutCfg a = csi::field::outConfig();
    perim::nodeSetOutInfo(a.pin, a.kind, a.activeLow);
    Serial.printf("[out] GPIO %d %s%s mask=%04x\n", a.pin, csi::field::outKindName(a.kind), a.activeLow ? " (active low)" : "", a.mask);
}

static void handleSerial() {
    static char line[64];
    static int n = 0;
    while (Serial.available()) {
        char c = Serial.read();
        if (c == '\r') continue;
        if (c != '\n') { if (n < 63) line[n++] = c; continue; }
        line[n] = 0;
        n = 0;
        int v;
        if (!strcmp(line, "status")) printStatus();
        else if (sscanf(line, "mode %d", &v) == 1 && v >= 0 && v < MODE_COUNT) { S.mode = v; settingsSave(S); ESP.restart(); }
        else if (sscanf(line, "tx %d", &v) == 1) {
            if (txHzValid(v)) { S.txHz = v; settingsSave(S); }
            else Serial.printf("[helper] tx %d rejected: range %d..%d Hz\n", v, kTxHzMin, kTxHzMax);
        }
        else if (sscanf(line, "ping %d", &v) == 1) {
            if (pingHzValid(v)) { S.pingHz = v; settingsSave(S); ESP.restart(); }
            else Serial.printf("[helper] ping %d rejected: range %d..%d Hz\n", v, kPingHzMin, kPingHzMax);
        }
        else if (sscanf(line, "chan %d", &v) == 1 && v >= 1 && v <= 13) { S.channel = v; settingsSave(S); ESP.restart(); }
        else if (!strcmp(line, "csv on")) s_csv = true;
        else if (!strcmp(line, "csv off")) s_csv = false;
        else if (!strcmp(line, "rebase") && s_perim) perim::nodeRebaseline();
        else if (!strcmp(line, "factory")) { settingsDefaults(S); settingsSave(S); ESP.restart(); }
        else if (!strcmp(line, "units m")) perim::nodeSetUnits(perim::UNIT_M);
        else if (!strcmp(line, "units ft")) perim::nodeSetUnits(perim::UNIT_FT);
        else if (sscanf(line, "orient %d", &v) == 1) perim::nodeSetOrient((float)v);
        else if (!strncmp(line, "out ", 4) && s_perim) {
            int pin = -1;
            char kind[12] = "buzzer", low[8] = "";
            int nf = sscanf(line + 4, "%d %11s %7s", &pin, kind, low);
            if (nf >= 1) {
                csi::field::OutCfg c;
                c.pin = (int8_t)pin;
                c.kind = pin < 0 ? csi::field::OUT_OFF : csi::field::outKindFromName(kind);
                c.activeLow = !strcmp(low, "low");
                c.mask = csi::field::defaultMask(c.kind);
                applyOut(c);
            }
        } else if (!strncmp(line, "chirp", 5) && s_perim) {
            const char* k = line[5] == ' ' ? line + 6 : "test";
            csi::field::AlertKind ak = csi::field::alertFromName(k);
            if (ak != csi::field::AK_NONE) csi::field::outFire(ak);
        } else if (!strncmp(line, "vbat ", 5)) {
            int pin = -1;
            float div = 2.0f;
            if (sscanf(line + 5, "%d %f", &pin, &div) >= 1) {
                Preferences pr;
                pr.begin("perimnode", false);
                pr.putChar("vbp", (int8_t)pin);
                pr.putFloat("vbd", div);
                pr.end();
                Serial.printf("[node] battery ADC GPIO %d divider %.2f saved, restarting\n", pin, div);
                delay(100);
                ESP.restart();
            }
        }
        else Serial.println("commands: status | mode 0|1|2|3 | rebase | tx <hz> | ping <hz> | chan <1-13> | csv on|off | units m|ft | orient <deg> | "
                            "out <pin|-1> <buzzer|piezo|relay> [low] | chirp <intruder|walk|lost|arm|test..> | vbat <pin|-1> <divider> | factory");
    }
}

void setup() {
    Serial.begin(921600);
    pinMode(kLedPin, OUTPUT);
    delay(200);
    Serial.printf("\n%s\nHELPER v%s  -  Spin the stock. Read the signal.\n", CSI_SENSE_ATTRIB, CSI_SENSE_VERSION);
    settingsLoad(S);
    s_perim = kNodeBuild || S.mode == MODE_PERIMETER;
    if (s_perim) {
        // PERIMETER node: plain STA on the fixed channel, no AP join, no 100 Hz helper stream
        Serial.printf("[node] PERIMETER node%s, channel %d\n", kNodeBuild ? " (node build)" : "", CFG_PERIM_CHANNEL);
        WiFi.persistent(false);
        WiFi.mode(WIFI_STA);
        WiFi.disconnect(false, false);
        perim::NodeConfig nc;
        nc.isBase = false;
        nc.nodeBuild = kNodeBuild;
        nc.channel = CFG_PERIM_CHANNEL;
        nc.beaconHz = CFG_PERIM_BEACON_HZ;
        nc.lowPower = CFG_PERIM_LOW_POWER;
        nc.vbatPin = CFG_NODE_VBAT_PIN;
        nc.vbatDivider = CFG_NODE_VBAT_DIVIDER;
        nc.kSigma = CFG_PERIM_K;
        nc.group = CFG_PERIM_GROUP;
        {
            Preferences pr;
            if (pr.begin("perimnode", true)) {
                nc.nodeNum = pr.getUChar("num", 0);
                nc.joinSeq = pr.getUInt("join", 0);
                nc.displayOn = pr.getUChar("disp", 1) != 0;
                nc.vbatPin = pr.getChar("vbp", (int8_t)nc.vbatPin);  // serial "vbat" override
                nc.vbatDivider = pr.getFloat("vbd", nc.vbatDivider);
                pr.end();
            }
        }
        auto ident = [](uint8_t num, uint32_t js) {
            Preferences pr;
            pr.begin("perimnode", false);
            pr.putUChar("num", num);
            pr.putUInt("join", js);
            pr.end();
        };
        auto disp = [](bool on) {
            Preferences pr;
            pr.begin("perimnode", false);
            pr.putUChar("disp", on ? 1 : 0);
            pr.end();
        };
        perim::nodeBegin(nc, nullptr, nullptr, onEspNow, nullptr, disp, ident);
        csi::field::outBegin(false);
        {
            csi::field::OutCfg a = csi::field::outConfig();
            perim::nodeSetOutInfo(a.pin, a.kind, a.activeLow);
        }
        perim::nodeSetFieldHooks(nullptr, onAlertCmd, onOutCmd);
        printStatus();
        return;
    }
    radioUp();
    s_q = xQueueCreate(32, sizeof(RawCsi));
    radioCsiStart(s_q, linkFilter);
    radioPromiscuous(true);
    if (!radioEspNowStart(onEspNow)) Serial.println("[helper] ESP-NOW init failed");
    xTaskCreatePinnedToCore(processTask, "csi", 6144, nullptr, 5, nullptr, 1);
    xTaskCreatePinnedToCore(txTask, "tx", 4096, nullptr, 6, nullptr, 1);
    printStatus();
}

void loop() {
    handleSerial();
    if (s_perim) {  // LED: short blink every 2 s, fast blink while alone; off in low-power
        if (!CFG_PERIM_LOW_POWER) {
            bool alone = perim::nodeStats().neighbors == 0;
            uint32_t ph = millis() % (alone ? 400 : 2000);
            bool flash = (int32_t)(s_ledFlashUntil - millis()) > 0;
            digitalWrite(kLedPin, flash || ph < (alone ? 200 : 60));
        }
        if (s_outPending) {
            s_outPending = false;
            csi::field::OutCfg c = s_outNew;
            applyOut(c);
        }
    }
    static uint32_t lastStat = 0;
    if (millis() - lastStat > 10000) { lastStat = millis(); printStatus(); }
    if (s_restart) {
        Serial.println("[helper] new mode/channel from the CYD, restarting");
        settingsSave(S);
        delay(100);
        ESP.restart();
    }
    static uint32_t lastSave = 0;  // remember the CYD MAC / settings occasionally
    if (millis() - lastSave > 60000) { lastSave = millis(); settingsSave(S); }
    delay(5);
}
