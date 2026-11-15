// SPDX-License-Identifier: GPL-3.0-or-later
// CYD-CSI-SENSE by JMSCNC, Copyright (C) 2026 Rev. J. Money / JMSCNC (jmscnc.com).
// Licensed GPL-3.0-or-later; keep this attribution (GPLv3 section 7(b), see NOTICE.md).
#include "out_gpio.h"

#include <Arduino.h>
#include <Preferences.h>

namespace csi {
namespace field {

static constexpr int kLedcCh = 5;  // LovyanGFX backlight PWM stays on its own channel
static portMUX_TYPE s_mux = portMUX_INITIALIZER_UNLOCKED;
static OutCfg s_cfg;
static ChirpPlayer s_play;
static volatile bool s_pending = false;
static volatile uint8_t s_pendKind = 0;
static bool s_cyd = false;
static bool s_started = false;
static const char* s_err = nullptr;
static int s_attached = -1;  // pin currently driven

static void release(int pin) {
    if (pin < 0) return;
    ledcDetachPin(pin);
    pinMode(pin, INPUT);
}

static void applyPin(const OutCfg& c) {
    if (s_attached >= 0 && s_attached != c.pin) release(s_attached);
    s_attached = -1;
    if (c.pin < 0 || c.kind == OUT_OFF) return;
    if (c.kind == OUT_PIEZO) {
        ledcSetup(kLedcCh, 2700, 8);
        ledcAttachPin(c.pin, kLedcCh);
        ledcWriteTone(kLedcCh, 0);
    } else {
        pinMode(c.pin, OUTPUT);
        digitalWrite(c.pin, c.activeLow ? HIGH : LOW);  // idle = inactive
    }
    s_attached = c.pin;
}

static void outTask(void*) {
    uint16_t lastHz = 0;
    bool lastLv = false;
    for (;;) {
        vTaskDelay(pdMS_TO_TICKS(5));
        uint32_t now = millis();
        OutCfg c;
        portENTER_CRITICAL(&s_mux);
        c = s_cfg;
        bool pend = s_pending;
        uint8_t pk = s_pendKind;
        s_pending = false;
        portEXIT_CRITICAL(&s_mux);
        if (pend) s_play.start((AlertKind)pk, now, c.kind);
        if (s_attached < 0) continue;
        if (c.kind == OUT_PIEZO) {
            uint16_t hz = s_play.toneHz(now);
            if (hz != lastHz) { ledcWriteTone(kLedcCh, hz); lastHz = hz; }
        } else {
            bool lv = s_play.level(now);
            if (lv != lastLv) {
                digitalWrite(s_attached, (lv ^ c.activeLow) ? HIGH : LOW);
                lastLv = lv;
            }
        }
    }
}

static void load() {
    Preferences pr;
    if (!pr.begin("fieldout", true)) return;
    s_cfg.pin = (int8_t)pr.getChar("pin", -1);
    s_cfg.kind = (OutKind)pr.getUChar("kind", OUT_OFF);
    if (s_cfg.kind >= OUT_KIND_COUNT) s_cfg.kind = OUT_OFF;
    s_cfg.activeLow = pr.getUChar("low", 0) != 0;
    s_cfg.mask = pr.getUShort("mask", defaultMask(s_cfg.kind));
    pr.end();
    if (outPinProblem(s_cfg.pin, s_cyd)) { s_cfg.pin = -1; s_cfg.kind = OUT_OFF; }
}

static void save() {
    Preferences pr;
    pr.begin("fieldout", false);
    pr.putChar("pin", s_cfg.pin);
    pr.putUChar("kind", (uint8_t)s_cfg.kind);
    pr.putUChar("low", s_cfg.activeLow ? 1 : 0);
    pr.putUShort("mask", s_cfg.mask);
    pr.end();
}

void outBegin(bool isCyd) {
    if (s_started) return;
    s_cyd = isCyd;
    load();
    applyPin(s_cfg);
    xTaskCreatePinnedToCore(outTask, "fout", 2048, nullptr, 3, nullptr, 1);
    s_started = true;
}

bool outSetConfig(const OutCfg& c0) {
    OutCfg c = c0;
    if (c.kind == OUT_OFF) c.pin = -1;
    if (c.pin < 0) c.kind = OUT_OFF;
    s_err = outPinProblem(c.pin, s_cyd);
    if (s_err) return false;
    portENTER_CRITICAL(&s_mux);
    s_cfg = c;
    portEXIT_CRITICAL(&s_mux);
    applyPin(c);
    save();
    return true;
}

OutCfg outConfig() {
    portENTER_CRITICAL(&s_mux);
    OutCfg c = s_cfg;
    portEXIT_CRITICAL(&s_mux);
    return c;
}

void outFire(AlertKind k) {
    if (k == AK_NONE || k >= AK_COUNT) return;
    portENTER_CRITICAL(&s_mux);
    bool ok = s_cfg.kind != OUT_OFF && (s_cfg.mask & (1u << k));
    if (ok) { s_pending = true; s_pendKind = (uint8_t)k; }
    portEXIT_CRITICAL(&s_mux);
}

bool outBusy() { return s_play.busy(millis()); }
const char* outLastError() { return s_err ? s_err : ""; }

}  // namespace field
}  // namespace csi
