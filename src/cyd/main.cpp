// SPDX-License-Identifier: GPL-3.0-or-later
// CYD-CSI-SENSE by JMSCNC, Copyright (C) 2026 Rev. J. Money / JMSCNC (jmscnc.com).
// Licensed GPL-3.0-or-later; keep this attribution (GPLv3 section 7(b), see NOTICE.md).
//
// CYD receiver: WiFi CSI presence / motion / breathing / zone sensing on an
// ESP32-2432S028R, with a helper ESP32 and your router, a phone hotspot, or nothing else.
#include "runtime.h"
#include <Arduino.h>

#include "board.h"
#include "engine.h"
#include "field_base.h"
#include "proto.h"
#include "perim_base.h"
#include "ui.h"
#include "web.h"

void setup() {
    Serial.begin(921600);
    delay(100);
    Serial.printf("\n# %s\n# CYD v%s - Spin the stock. Read the signal.\n", CSI_SENSE_ATTRIB, CSI_SENSE_VERSION);
    Serial.println("# CSV: F,ms,link,rssi,rate,motion,dev,b0..b12,p0..p12,label | S,ms,state,level,bpm,zone,conf,drift,contact,trend,strength,link");
    boardInit(1, 40000000);
    app::perimLoadUi();
    ui::splash();
    uint32_t t0 = millis();
    app::engineBegin();  // may take up to 15 s when joining WiFi
    while (millis() - t0 < 2500) delay(10);
    ui::begin();
    web::begin();
    csi::runtime::addService(csi::runtime::Service::Field,app::fieldLoop);
    csi::runtime::addService(csi::runtime::Service::Web,web::loop);
    csi::runtime::addService(csi::runtime::Service::Display,ui::loop);
    char ip[20];
    if (app::engineHasIp(ip, sizeof(ip))) Serial.printf("# dashboard: http://cyd-csi.local or http://%s\n", ip);
    Serial.printf("# heap free %u B, largest block %u B\n", (unsigned)ESP.getFreeHeap(), (unsigned)ESP.getMaxAllocHeap());
}

void loop() {
    static char line[64];
    static int n = 0;
    int serialBudget=64;
    while (Serial.available() && serialBudget-->0) {
        char c = Serial.read();
        if (c == '\r') continue;
        if (c != '\n') { if (n < 63) line[n++] = c; continue; }
        line[n] = 0;
        n = 0;
        if(!strcmp(line,"uitest"))ui::testSprites();
        else app::engineSerialCommand(line);
    }
    csi::runtime::poll();
    delay(2);
}
