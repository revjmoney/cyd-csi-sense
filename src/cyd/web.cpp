// SPDX-License-Identifier: GPL-3.0-or-later
// CYD-CSI-SENSE by JMSCNC, Copyright (C) 2026 Rev. J. Money / JMSCNC (jmscnc.com).
// Licensed GPL-3.0-or-later; keep this attribution (GPLv3 section 7(b), see NOTICE.md).
#include "web.h"

#include <Arduino.h>
#include <WebServer.h>

#include "engine.h"
#include "perim_base.h"
#include "web_index_gz.h"

using namespace csi;

namespace web {

static WebServer s_srv(80);

static void sendIndex() {
    s_srv.sendHeader("Content-Encoding", "gzip");
    s_srv.sendHeader("Cache-Control", "max-age=300");
    s_srv.send_P(200, "text/html", (const char*)kIndexGz, kIndexGzLen);
}

static void sendState() {
    app::Snapshot s;
    app::engineSnapshot(s);
    String o;
    o.reserve(1600);
    char b[256];
    snprintf(b, sizeof(b), "{\"state\":\"%s\",\"level\":%d,\"calib\":%d,\"bpm\":%.1f,\"zone\":%d,\"zconf\":%.2f,"
             "\"drift\":%s,\"moved\":%s,\"mode\":\"%s\",\"channel\":%u,\"helper\":%s,",
             presenceName(s.state), s.motionLevel, s.calibPct, s.bpm, s.zone, s.zoneConf, s.driftWarn ? "true" : "false",
             s.apMovedSinceLast ? "true" : "false", modeName(s.mode), s.channel, s.helperSeen ? "true" : "false");
    o += b;
    snprintf(b, sizeof(b), "\"contact\":%s,\"trend\":%d,\"strength\":%.2f,\"clink\":%d,\"links\":[",
             s.contact ? "true" : "false", s.trend, s.strength, s.contactLink);
    o += b;
    for (int l = 0; l < kNumLinks; l++) {
        snprintf(b, sizeof(b), "%s{\"name\":\"%s\",\"fresh\":%s,\"rate\":%.0f,\"rssi\":%.0f,\"ratio\":%.2f,\"dev\":%.2f}",
                 l ? "," : "", linkLabel(l, s.mode), s.fresh[l] ? "true" : "false", s.rate[l], s.rssi[l], s.ratio[l],
                 s.devRatio[l]);
        o += b;
    }
    o += "],\"zones\":[";
    app::zonesLock();
    ZoneModel& m = app::zones();
    for (int z = 0; z < m.count; z++) {
        snprintf(b, sizeof(b), "%s{\"n\":\"%s\",\"x\":%u,\"y\":%u,\"s\":%u}", z ? "," : "", m.zones[z].name, m.zones[z].x,
                 m.zones[z].y, m.zones[z].n);
        o += b;
    }
    app::zonesUnlock();
    o += "],\"hist\":[";
    uint8_t h[120];
    int n = app::engineMotionHistory(h, 120);
    for (int i = 0; i < n; i++) { snprintf(b, sizeof(b), i ? ",%u" : "%u", h[i]); o += b; }
    o += "]}";
    s_srv.send(200, "application/json", o);
}

static void sendWave() {
    int link = s_srv.hasArg("link") ? s_srv.arg("link").toInt() : 0;
    float a[kSubcarriers];
    app::engineWaveRow(link, a);
    String o = "{\"a\":[";
    char b[12];
    for (int i = 0; i < kSubcarriers; i++) { snprintf(b, sizeof(b), i ? ",%.3f" : "%.3f", a[i]); o += b; }
    o += "]}";
    s_srv.send(200, "application/json", o);
}

// PERIMETER map: nodes, links (score), contact estimate and trail, all in map units 0..1000
static void sendPerim() {
    static perim::PerimMap m;
    String o;
    char b[96];
    if (!app::perimActive()) { s_srv.send(200, "application/json", "{\"on\":false}"); return; }
    app::perimCopy(m);
    uint32_t now = millis();
    snprintf(b, sizeof(b), "{\"on\":true,\"base\":%u,\"nodes\":[", m.baseId);
    o += b;
    bool first = true;
    for (auto& n : m.nodes) {
        if (!n.used) continue;
        snprintf(b, sizeof(b), "%s{\"id\":%u,\"x\":%d,\"y\":%d,\"v\":%u,\"h\":%u,\"age\":%u}", first ? "" : ",", n.id, n.x,
                 n.y, n.vbat, n.hops, (unsigned)(n.lastMs ? (now - n.lastMs) / 1000 : 9999));
        o += b;
        first = false;
    }
    o += "],\"links\":[";
    first = true;
    for (auto& l : m.links) {
        if (!l.used) continue;
        snprintf(b, sizeof(b), "%s[%u,%u,%.2f]", first ? "" : ",", l.a, l.b, l.score(now));
        o += b;
        first = false;
    }
    const perim::ContactEst& c = m.contact;
    snprintf(b, sizeof(b), "],\"c\":{\"on\":%s,\"x\":%.0f,\"y\":%.0f,\"t\":%d,\"s\":%.2f},\"trail\":[",
             c.active ? "true" : "false", c.x, c.y, c.trend, c.strength);
    o += b;
    for (int i = 0; i < m.trailN; i++) { snprintf(b, sizeof(b), "%s[%.0f,%.0f]", i ? "," : "", m.trailX[i], m.trailY[i]); o += b; }
    o += "]}";
    s_srv.send(200, "application/json", o);
}

static volatile bool s_applyPending = false;

void begin() {
    s_srv.on("/", HTTP_GET, sendIndex);
    s_srv.on("/api/state", HTTP_GET, sendState);
    s_srv.on("/api/wave", HTTP_GET, sendWave);
    s_srv.on("/api/perim", HTTP_GET, sendPerim);
    s_srv.on("/api/rebaseline", HTTP_POST, [] { app::engineRebaseline(); s_srv.send(200, "application/json", "{\"ok\":true}"); });
    s_srv.on("/api/mode", HTTP_POST, [] {
        int m = s_srv.hasArg("m") ? s_srv.arg("m").toInt() : -1;
        if (m < 0 || m >= MODE_COUNT) { s_srv.send(400, "application/json", "{\"ok\":false}"); return; }
        app::settings().mode = (uint8_t)m;
        s_srv.send(200, "application/json", "{\"ok\":true,\"rebooting\":true}");
        s_applyPending = true;  // reply first, reboot from loop()
    });
    s_srv.onNotFound([] { s_srv.send(404, "text/plain", "not found"); });
    s_srv.begin();
}

void loop() {
    s_srv.handleClient();
    if (s_applyPending) { delay(200); app::settingsApplyRestart(); }
}

}  // namespace web
