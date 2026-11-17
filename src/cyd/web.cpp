// SPDX-License-Identifier: GPL-3.0-or-later
// CYD-CSI-SENSE by JMSCNC, Copyright (C) 2026 Rev. J. Money / JMSCNC (jmscnc.com).
// Licensed GPL-3.0-or-later; keep this attribution (GPLv3 section 7(b), see NOTICE.md).
#include "web.h"

#include <Arduino.h>
#include <WebServer.h>

#include "engine.h"
#include "json_esc.h"
#include "perim_base.h"
#include "web_field.h"
#include "field_base.h"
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
    auto* zoneModel=app::zones();
    if(zoneModel){
    ZoneModel& m = *zoneModel;
    for (int z = 0; z < m.count; z++) {
        char zn[jsonEscCap(kZoneNameLen)];
        jsonEscape(zn, sizeof(zn), m.zones[z].name);
        snprintf(b, sizeof(b), "%s{\"n\":\"%s\",\"x\":%u,\"y\":%u,\"s\":%u}", z ? "," : "", zn, m.zones[z].x,
                 m.zones[z].y, m.zones[z].n);
        o += b;
    }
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
    perim::PerimMap& m=app::perimViewMap();
    perim::MapMorph* dp=&app::perimViewMorph();
    String o;
    char b[512];
    if (!app::perimActive()) { s_srv.send(200, "application/json", "{\"on\":false}"); return; }
    app::perimCopy(m, dp);
    uint32_t now = millis();
    snprintf(b, sizeof(b),
             "{\"on\":true,\"base\":%u,\"shape\":\"%s\",\"resolved\":\"%s\",\"circleN\":%u,"
             "\"need\":%d,\"ready\":%d,\"live\":%d,"
             "\"waiting\":%s,\"theme\":\"%s\",\"screens\":%s,\"master\":%s,\"node\":%u,"
             "\"units\":\"%s\",\"cal\":%s,\"area\":%.2f,\"peri\":%.2f,\"metric\":%s,"
             "\"view\":\"%s\",\"grid\":\"%s\",\"gdiv\":%u,\"wedges\":%u,\"rings\":%u,"
             "\"bearing\":%.1f,\"nodes\":[",
             m.baseId, perim::shapeName(m.shape), perim::shapeName(m.resolved()), m.circleN,
             m.needCount(), m.readyCount(), m.liveCount(),
             m.waiting() ? "true" : "false", app::perimTheme() == app::THEME_RETRO ? "retro" : "color",
             app::perimDisplaysOn() ? "true" : "false", app::perimIsMaster() ? "true" : "false", app::perimNodeNum(),
             perim::unitLenSuffix(m.units), m.metricCalibrated ? "true" : "false",
             perim::toDispArea(m.areaM2, m.units), perim::toDispLen(m.perimM, m.units),
             m.metricReady ? "true" : "false",
             m.view == perim::VIEW_LINKS ? "links" : m.view == perim::VIEW_GRID ? "grid" : "both",
             m.grid.kind == perim::GRID_PIE ? "pie" : "square",
             m.grid.nDiv, m.grid.nWedge, m.grid.nRing, m.layoutBearingDeg);
    o += b;
    bool first = true;
    for (int i = 0; i < perim::kMaxNodes; i++) {
        const perim::MapNode& n = m.nodes[i];
        if (!n.used) continue;
        snprintf(b, sizeof(b),
                 "%s{\"id\":%u,\"x\":%d,\"y\":%d,\"v\":%u,\"h\":%u,\"age\":%u,\"num\":%u,\"slot\":%d,"
                 "\"locked\":%s,\"placed\":%s,\"scr\":%s}",
                 first ? "" : ",", n.id, dp->x(m, i), dp->y(m, i), n.vbat, n.hops,
                 (unsigned)(n.lastMs ? (now - n.lastMs) / 1000 : 9999), n.nodeNum, (int)n.slot,
                 n.slotLocked ? "true" : "false", n.placed ? "true" : "false",
                 app::perimNodeDisplayOn(n.id) ? "true" : "false");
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
    o += "],\"cells\":[";
    for (int i = 0; i < m.nCells; i++) {
        const char* stt = m.cells[i].state == perim::CELL_MOVE ? "move" :
                          m.cells[i].state == perim::CELL_OCCUPIED ? "occ" : "idle";
        snprintf(b, sizeof(b), "%s{\"a\":%u,\"b\":%u,\"s\":\"%s\",\"m\":%.2f,\"o\":%.2f}",
                 i ? "," : "", m.cells[i].a, m.cells[i].b, stt, m.cells[i].scoreMove, m.cells[i].scoreOcc);
        o += b;
    }
    o += "],\"gbox\":[";
    snprintf(b, sizeof(b), "%.1f,%.1f,%.1f,%.1f,%.1f,%.1f", m.grid.minX, m.grid.minY, m.grid.maxX, m.grid.maxY,
             m.grid.cx, m.grid.cy);
    o += b;
    o += "],\"sides\":[";
    for (int i = 0; i < m.nSides; i++) {
        snprintf(b, sizeof(b), "%s{\"a\":%u,\"b\":%u,\"d\":%.2f,\"u\":%.2f,\"tape\":%s}",
                 i ? "," : "", m.sideA[i], m.sideB[i], perim::toDispLen(m.sideM[i], m.units),
                 perim::toDispLen(m.sideUnc[i], m.units), m.sideTape[i] ? "true" : "false");
        o += b;
    }
    o += "]}";
    s_srv.send(200, "application/json", o);
}

static volatile bool s_applyPending = false;

static void setupStatus() {
    const Credentials& c=credentials();
    char wifi[jsonEscCap(33)], hot[jsonEscCap(33)], b[640];
    jsonEscape(wifi,sizeof(wifi),c.wifiSsid);jsonEscape(hot,sizeof(hot),c.hotspotSsid);
    snprintf(b,sizeof(b),"{\"setupDone\":%s,\"wifiSsid\":\"%s\",\"hotspotSsid\":\"%s\",\"mode\":%u,\"retro\":%s,\"master\":%s}",c.setupDone?"true":"false",wifi,hot,app::settings().mode,app::perimTheme()==app::THEME_RETRO?"true":"false",app::perimIsMaster()?"true":"false");
    s_srv.send(200,"application/json",b);
}
static void saveSetup() {
    Credentials c=credentials();
    if(s_srv.arg("defaults")=="1") credentialsDefaults(c);
    struct Input {const char* key;char* dst;size_t cap;bool secret;};
    Input inputs[]={{"wifiSsid",c.wifiSsid,sizeof(c.wifiSsid),false},{"wifiPass",c.wifiPass,sizeof(c.wifiPass),true},{"hotspotSsid",c.hotspotSsid,sizeof(c.hotspotSsid),false},{"hotspotPass",c.hotspotPass,sizeof(c.hotspotPass),true},{"apPass",c.apPass,sizeof(c.apPass),true},{"group",c.group,sizeof(c.group),true}};
    for(auto& f:inputs) {
        if(!s_srv.hasArg(f.key))continue;
        String value=s_srv.arg(f.key);
        if(f.secret&&value.isEmpty())continue; // blank password preserves existing value
        if(value.length()>=f.cap){s_srv.send(400,"application/json","{\"ok\":false,\"err\":\"Field too long\"}");return;}
        memcpy(f.dst,value.c_str(),value.length()+1);
    }
    if(s_srv.arg("clearWifi")=="1")c.wifiPass[0]=0;
    if(s_srv.arg("clearHotspot")=="1")c.hotspotPass[0]=0;
    const char* why=credentialsProblem(c);
    if(why){s_srv.send(400,"application/json",String("{\"ok\":false,\"err\":\"")+why+"\"}");return;}
    int mode=s_srv.hasArg("mode")?s_srv.arg("mode").toInt():app::settings().mode;
    if(mode<0||mode>=MODE_COUNT){s_srv.send(400,"application/json","{\"ok\":false,\"err\":\"Invalid mode\"}");return;}
    bool sourceChanged=strcmp(c.wifiSsid,credentials().wifiSsid) || strcmp(c.hotspotSsid,credentials().hotspotSsid) || mode!=app::settings().mode;
    c.setupDone=true;
    if(!credentialsSave(c)){s_srv.send(500,"application/json","{\"ok\":false,\"err\":\"Save failed\"}");return;}
    if(sourceChanged) memset(app::settings().apBssid,0,6);
    app::settings().mode=(uint8_t)mode;
    app::perimSetTheme(s_srv.arg("retro")=="1"?app::THEME_RETRO:app::THEME_COLOR);
    s_srv.send(200,"application/json","{\"ok\":true,\"rebooting\":true}");
    s_applyPending=true;
}

void begin() {
    s_srv.on("/api/setup",HTTP_GET,setupStatus);
    s_srv.on("/api/setup",HTTP_POST,saveSetup);
    s_srv.on("/api/display-test",HTTP_POST,[]{
        if(app::perimActive() && !app::perimIsMaster()){s_srv.send(409,"application/json","{\"ok\":false}");return;}
        app::fieldDisplayTest(s_srv.arg("outputs")=="1");
        s_srv.send(200,"application/json","{\"ok\":true,\"test\":true,\"duration\":25}");
    });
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
    s_srv.on("/api/perim/shape", HTTP_POST, [] {
        const String s = s_srv.hasArg("s") ? s_srv.arg("s") : "";
        int n = s_srv.hasArg("n") ? s_srv.arg("n").toInt() : 0;
        app::perimSetShape(perim::shapeFromName(s.c_str()), n);
        s_srv.send(200, "application/json", "{\"ok\":true}");
    });
    s_srv.on("/api/perim/slot", HTTP_POST, [] {
        if (!app::perimActive()) { s_srv.send(409, "application/json", "{\"ok\":false}"); return; }
        int id = s_srv.hasArg("id") ? s_srv.arg("id").toInt() : -1;
        int sl = s_srv.hasArg("slot") ? s_srv.arg("slot").toInt() : -1;
        if (id < 0) { s_srv.send(400, "application/json", "{\"ok\":false}"); return; }
        app::perimAssignSlot((uint16_t)id, sl);
        s_srv.send(200, "application/json", "{\"ok\":true}");
    });
    s_srv.on("/api/perim/auto", HTTP_POST, [] {
        if (!app::perimActive()) { s_srv.send(409, "application/json", "{\"ok\":false}"); return; }
        app::perimAutoLayout();
        s_srv.send(200, "application/json", "{\"ok\":true}");
    });
    s_srv.on("/api/perim/theme", HTTP_POST, [] {
        const String s = s_srv.hasArg("t") ? s_srv.arg("t") : "";
        app::perimSetTheme(s == "retro" ? app::THEME_RETRO : app::THEME_COLOR);
        s_srv.send(200, "application/json", "{\"ok\":true}");
    });
    s_srv.on("/api/perim/display", HTTP_POST, [] {
        int id = s_srv.hasArg("id") ? s_srv.arg("id").toInt() : 0;
        bool on = !s_srv.hasArg("on") || s_srv.arg("on") != "0";
        app::perimSetDisplays((uint16_t)id, on);
        s_srv.send(200, "application/json", "{\"ok\":true}");
    });
    s_srv.on("/api/perim/units", HTTP_POST, [] {
        const String u = s_srv.hasArg("u") ? s_srv.arg("u") : "m";
        app::perimSetUnits(u == "ft" ? perim::UNIT_FT : perim::UNIT_M);
        s_srv.send(200, "application/json", "{\"ok\":true}");
    });
    s_srv.on("/api/perim/view", HTTP_POST, [] {
        const String v = s_srv.hasArg("v") ? s_srv.arg("v") : "both";
        app::perimSetView(v == "links" ? perim::VIEW_LINKS : v == "grid" ? perim::VIEW_GRID : perim::VIEW_BOTH);
        s_srv.send(200, "application/json", "{\"ok\":true}");
    });
    s_srv.on("/api/perim/grid", HTTP_POST, [] {
        const String k = s_srv.hasArg("k") ? s_srv.arg("k") : "square";
        int n = s_srv.hasArg("n") ? s_srv.arg("n").toInt() : 0;
        int w = s_srv.hasArg("wedges") ? s_srv.arg("wedges").toInt() : 0;
        int r = s_srv.hasArg("rings") ? s_srv.arg("rings").toInt() : 0;
        app::perimSetGrid(k == "pie" ? perim::GRID_PIE : perim::GRID_SQUARE, (uint8_t)n, (uint8_t)w, (uint8_t)r);
        s_srv.send(200, "application/json", "{\"ok\":true}");
    });
    s_srv.on("/api/perim/cal", HTTP_POST, [] {
        float d = s_srv.hasArg("d") ? s_srv.arg("d").toFloat() : 0;
        float rssi = s_srv.hasArg("rssi") ? s_srv.arg("rssi").toFloat() : -45;
        if (d <= 0) { s_srv.send(400, "application/json", "{\"ok\":false}"); return; }
        app::perimCalibrate(d, rssi);
        s_srv.send(200, "application/json", "{\"ok\":true}");
    });
    s_srv.on("/api/perim/tape", HTTP_POST, [] {
        int a = s_srv.hasArg("a") ? s_srv.arg("a").toInt() : -1;
        int b = s_srv.hasArg("b") ? s_srv.arg("b").toInt() : -1;
        float d = s_srv.hasArg("m") ? s_srv.arg("m").toFloat() : 0;
        if (a < 0 || b < 0) { s_srv.send(400, "application/json", "{\"ok\":false}"); return; }
        if (d <= 0) app::perimClearTape((uint16_t)a, (uint16_t)b);
        else app::perimSetTape((uint16_t)a, (uint16_t)b, d);
        s_srv.send(200, "application/json", "{\"ok\":true}");
    });
    s_srv.on("/api/perim/bearing", HTTP_POST, [] {
        float deg = s_srv.hasArg("deg") ? s_srv.arg("deg").toFloat() : 0;
        app::perimSetBearing(deg);
        s_srv.send(200, "application/json", "{\"ok\":true}");
    });
    fieldRoutes(s_srv);
    s_srv.onNotFound([] { s_srv.send(404, "text/plain", "not found"); });
    s_srv.begin();
}

void loop() {
    s_srv.handleClient();
    if (s_applyPending) { delay(200); app::settingsApplyRestart(); }
}

}  // namespace web
