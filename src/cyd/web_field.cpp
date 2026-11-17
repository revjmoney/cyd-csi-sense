// SPDX-License-Identifier: GPL-3.0-or-later
// CYD-CSI-SENSE by JMSCNC, Copyright (C) 2026 Rev. J. Money / JMSCNC (jmscnc.com).
// Licensed GPL-3.0-or-later; keep this attribution (GPLv3 section 7(b), see NOTICE.md).
//
// Field-test HTTP API. Everything is plain GET (read) / POST with query args, same style
// as web.cpp. Distances are always reported as estimates with an uncertainty ("est. ±").
#include "runtime.h"
#include "web_field.h"

#include <Arduino.h>
#include <WebServer.h>
#include <math.h>

#include "field_base.h"
#include "json_esc.h"
#include "out_gpio.h"
#include "perim_base.h"
#include "perim_geom.h"
#include "perim_node.h"
#include "perimeter.h"

using namespace csi;
using namespace csi::field;

namespace web {

static WebServer* S = nullptr;

static void ok() { S->send(200, "application/json", "{\"ok\":true}"); }
static void bad(const char* why) {
    char b[96];
    snprintf(b, sizeof(b), "{\"ok\":false,\"err\":\"%s\"}", why);
    S->send(400, "application/json", b);
}
static int argI(const char* k, int d) { return S->hasArg(k) ? S->arg(k).toInt() : d; }
static float argF(const char* k, float d) { return S->hasArg(k) ? S->arg(k).toFloat() : d; }
static bool argB(const char* k, bool d) { return S->hasArg(k) ? S->arg(k) != "0" && S->arg(k) != "false" : d; }

static void jf(String& o, const char* fmt, ...) {
    char b[256];
    va_list ap;
    va_start(ap, fmt);
    vsnprintf(b, sizeof(b), fmt, ap);
    va_end(ap);
    o += b;
}

// ---------------- /api/field ----------------
static void sendField() {
    app::FieldView v;
    app::fieldView(v);
    SchedWindow w[kMaxWindows];
    app::fieldSched(w);
    OutCfg oc = outConfig();
    String o;
    o.reserve(1400);
    jf(o, "{\"mode\":\"%s\",\"manual\":\"%s\",\"override\":%d,\"schedMatch\":%d,\"schedOn\":%d,"
          "\"walk\":%d,\"test\":%d,\"invert\":%d,\"learning\":%d,\"learnLeft\":%u,\"learned\":%d,"
          "\"alarm\":%d,\"alarmAge\":%u,\"lostN\":%d,",
       armName(v.eff), armName(v.manual), v.overrideOn, v.schedMatch, v.schedOn, v.walk, v.test, v.invert,
       v.learning, (unsigned)(v.learnLeftMs / 1000), v.learnedLinks, v.alarm, (unsigned)(v.alarmAgeMs / 1000), v.lostN);
    jf(o, "\"last\":{\"kind\":\"%s\",\"a\":%u,\"b\":%u,\"na\":%u,\"nb\":%u,\"s\":%.2f,\"age\":%d},",
       alertName(v.lastKind), v.lastA, v.lastB, v.lastNumA, v.lastNumB, v.lastStrength,
       v.lastTripAgeMs == 0xffffffffu ? -1 : (int)(v.lastTripAgeMs / 1000));
    char tbuf[32];
    fmtTime(tbuf, sizeof(tbuf), v.timeValid ? v.epoch : 0, v.tzMin, millis());
    jf(o, "\"time\":{\"valid\":%d,\"epoch\":%u,\"tz\":%d,\"src\":\"%s\",\"local\":\"%s\"},\"events\":%u,",
       v.timeValid, (unsigned)v.epoch, v.tzMin, v.timeSrc, tbuf, (unsigned)v.evTotal);
    jf(o, "\"out\":{\"pin\":%d,\"kind\":\"%s\",\"low\":%d,\"mask\":%u,\"err\":\"%s\"},\"sched\":[",
       oc.pin, outKindName(oc.kind), oc.activeLow, oc.mask, outLastError() ? outLastError() : "");
    for (int i = 0; i < kMaxWindows; i++)
        jf(o, "%s{\"used\":%d,\"days\":%u,\"start\":%u,\"end\":%u,\"mode\":\"%s\"}", i ? "," : "", w[i].used, w[i].days,
           w[i].startMin, w[i].endMin, armName(w[i].mode));
    char wizMsg[jsonEscCap(sizeof(v.wizMsg))];
    jsonEscape(wizMsg, sizeof(wizMsg), v.wizMsg);
    jf(o, "],\"wiz\":{\"step\":\"%s\",\"i\":%d,\"n\":%d,\"a\":%u,\"b\":%u,\"na\":%u,\"nb\":%u,\"peak\":%.2f,"
          "\"tripped\":%d,\"samples\":%d,\"rssi\":%.1f,\"suggest\":%.2f,\"tape\":%d,\"msg\":\"%s\",\"dropped\":%d},",
       app::wizStepName(v.wiz), v.wizIdx, v.wizN, v.wizA, v.wizB, v.wizNumA, v.wizNumB, v.wizPeak, v.wizTripped,
       v.wizSamples, v.wizRssi, v.wizSuggestM, v.wizSuggestTape, wizMsg, v.wizDropped);
    jf(o, "\"fit\":{\"valid\":%d,\"samples\":%d,\"rssi0\":%.1f,\"n\":%.2f,\"rms\":%.1f},\"master\":%d}", v.fitValid,
       v.calSamples, v.fitRssi0, v.fitN, v.fitRms, app::perimIsMaster());
    S->send(200, "application/json", o);
}

// ---------------- tuning + health: built under the map mutex (no 12 KB copy) ----------------
struct Ctx { String* o; uint32_t now; };
static void tuneJson(perim::PerimMap& m, void* p) {
    Ctx& c = *(Ctx*)p;
    String& o = *c.o;
    auto num = [&](uint16_t id) { int i = m.findNode(id); return i < 0 ? 0 : m.nodes[i].nodeNum; };
    jf(o, "{\"learning\":%d,\"learnLeft\":%u,\"tunes\":%d,\"tunesMax\":%d,\"tunesDropped\":%u,\"links\":[",
       m.learning(c.now), (unsigned)(m.learning(c.now) ? (m.learnUntilMs - c.now) / 1000 : 0), m.nTunes, perim::kMaxTunes,
       (unsigned)m.tunesDropped);
    bool first = true;
    for (auto& l : m.links) {
        if (!l.used) continue;
        jf(o, "%s{\"a\":%u,\"b\":%u,\"na\":%u,\"nb\":%u,\"raw\":%.2f,\"eff\":%.2f,\"sens\":%.2f,\"thr\":%.2f,"
              "\"clear\":%u,\"trip\":%d,\"rssi\":%d}",
           first ? "" : ",", l.a, l.b, num(l.a), num(l.b), l.score(c.now), l.eff, l.sens, l.thr, l.clearMs, l.trip, l.rssi);
        first = false;
    }
    o += "]}";
}
static void healthJson(perim::PerimMap& m, void* p) {
    Ctx& c = *(Ctx*)p;
    String& o = *c.o;
    jf(o, "{\"lostAfter\":%u,\"nodes\":[", (unsigned)(perim::kLostMs / 1000));
    bool first = true;
    for (auto& n : m.nodes) {
        if (!n.used) continue;
        bool self = n.id == m.baseId;
        int r = self ? 0 : m.bestRssiOf(n.id);
        if (!r && n.rssiBest) r = n.rssiBest;
        uint32_t up = self ? c.now / 1000 : n.hasHealth ? n.upS + (c.now - n.upAtMs) / 1000 : 0;
        const char* st = self ? "master" : n.lost ? "LOST" : !n.heard ? "waiting" : (c.now - n.lastMs > 3000) ? "stale" : "ok";
        char vb[12], rs[8], ag[12], ups[12];
        if (n.vbat) snprintf(vb, sizeof(vb), "%.2f", n.vbat / 1000.f); else snprintf(vb, sizeof(vb), "null");
        if (r) snprintf(rs, sizeof(rs), "%d", r); else snprintf(rs, sizeof(rs), "null");
        if (self) snprintf(ag, sizeof(ag), "0");
        else if (n.heard && n.lastMs) snprintf(ag, sizeof(ag), "%.1f", (c.now - n.lastMs) / 1000.f);
        else snprintf(ag, sizeof(ag), "null");
        if (self || n.hasHealth) snprintf(ups, sizeof(ups), "%u", (unsigned)up); else snprintf(ups, sizeof(ups), "null");
        jf(o, "%s{\"id\":%u,\"num\":%u,\"self\":%d,\"v\":%s,\"rssi\":%s,\"age\":%s,\"up\":%s,\"st\":\"%s\",\"hops\":%u,"
              "\"nbr\":%u,\"outPin\":%d,\"outKind\":\"%s\"}",
           first ? "" : ",", n.id, n.nodeNum, self, vb, rs, ag, ups, st, n.hops == 0xff ? 0 : n.hops, n.nNbr,
           n.outPin == 0xff ? -1 : n.outPin, outKindName((OutKind)n.outKind));
        first = false;
    }
    o += "]}";
}
static void sendTune() {
    if (!app::perimActive()) { S->send(200, "application/json", "{\"links\":[]}"); return; }
    String o;
    o.reserve(2048);
    Ctx c{&o, millis()};
    app::perimWithMap(tuneJson, &c);
    S->send(200, "application/json", o);
}
static void sendHealth() {
    if (!app::perimActive()) { S->send(200, "application/json", "{\"nodes\":[]}"); return; }
    String o;
    o.reserve(2048);
    Ctx c{&o, millis()};
    app::perimWithMap(healthJson, &c);
    S->send(200, "application/json", o);
}

// ---------------- events ----------------
static Event* evBuf() {
    static Event* e = nullptr;  // heap: 96 x 20 B
    if (!e) e = runtime::makeArray<Event>(runtime::Memory::WebEvents,kLogMax);
    return e;
}
static void sendEvents() {
    Event* ev = evBuf();
    if(!ev){S->send(503,"application/json","{\"err\":\"Event buffer unavailable\"}");return;}
    int n = app::fieldEvents(ev, kLogMax);
    int tz = app::fieldTz();
    String o;
    o.reserve(160 + n * 120);
    o += "{\"events\":[";
    for (int i = 0; i < n; i++) {
        char t[32];
        fmtTime(t, sizeof(t), ev[i].epoch, tz, ev[i].upMs);
        jf(o, "%s{\"t\":\"%s\",\"wall\":%d,\"up\":%.1f,\"type\":\"%s\",\"mode\":\"%s\",\"a\":%u,\"b\":%u,\"na\":%u,\"nb\":%u,\"s\":%.2f}",
           i ? "," : "", t, ev[i].epoch != 0, ev[i].upMs / 1000.f, evName(ev[i].type), armName((ArmMode)ev[i].mode),
           ev[i].a, ev[i].b, ev[i].numA, ev[i].numB, ev[i].x100 / 100.f);
    }
    o += "]}";
    S->send(200, "application/json", o);
}
static void sendEventsCsv() {
    Event* ev = evBuf();
    if(!ev){S->send(503,"application/json","{\"err\":\"Event buffer unavailable\"}");return;}
    int n = app::fieldEvents(ev, kLogMax);
    int tz = app::fieldTz();
    String o;
    o.reserve(80 + n * 90);
    char row[160];
    csvHeader(row, sizeof(row));
    o += row;
    for (int i = n - 1; i >= 0; i--) {  // oldest first in the file
        csvRow(row, sizeof(row), ev[i], tz);
        o += row;
    }
    S->sendHeader("Content-Disposition", "attachment; filename=\"cyd-csi-events.csv\"");
    S->send(200, "text/csv", o);
}

// ---------------- replay ----------------
static void sendReplay() {
    static HeatFrame* fr = nullptr;
    static app::ReplayGeom* g = nullptr;
    static perim::GridCell* cells = nullptr;
    if (!fr) fr = runtime::makeArray<HeatFrame>(runtime::Memory::WebReplay,kReplayFrames);
    if (!g) g = runtime::make<app::ReplayGeom>(runtime::Memory::WebReplayGeom);
    if (!cells) cells = runtime::makeArray<perim::GridCell>(runtime::Memory::WebCells,perim::kMaxGridCells);
    if(!fr || !g || !cells){S->send(503,"application/json","{\"err\":\"Replay buffers unavailable\"}");return;}
    int nCells = 0;
    int n = app::fieldReplay(fr, kReplayFrames, *g, &nCells);
    if (n <= 0) { S->send(200, "application/json", "{\"n\":0}"); return; }
    perim::gridInitCells(g->grid, cells, perim::kMaxGridCells);
    int nc = perim::gridCellCount(g->grid);
    if (nc > nCells) nc = nCells;
    if (nc > kReplayCells) nc = kReplayCells;
    String o;
    o.reserve(600 + n * (nc * 4 + 40));
    char t[32];
    fmtTime(t, sizeof(t), g->eventEpoch, app::fieldTz(), g->eventUpMs);
    jf(o, "{\"n\":%d,\"t\":\"%s\",\"a\":%u,\"b\":%u,\"evUp\":%u,\"grid\":\"%s\",\"gdiv\":%u,\"wedges\":%u,\"rings\":%u,"
          "\"gbox\":[%.1f,%.1f,%.1f,%.1f,%.1f,%.1f],\"cells\":[",
       n, t, g->a, g->b, (unsigned)g->eventUpMs, g->grid.kind == perim::GRID_PIE ? "pie" : "square", g->grid.nDiv,
       g->grid.nWedge, g->grid.nRing, g->grid.minX, g->grid.minY, g->grid.maxX, g->grid.maxY, g->grid.cx, g->grid.cy);
    for (int i = 0; i < nc; i++) jf(o, "%s[%u,%u]", i ? "," : "", cells[i].a, cells[i].b);
    o += "],\"nodes\":[";
    for (int i = 0; i < g->nNodes; i++)
        jf(o, "%s[%u,%d,%d,%u]", i ? "," : "", g->nodes[i].id, g->nodes[i].x, g->nodes[i].y, g->nodes[i].num);
    o += "],\"links\":[";
    for (int i = 0; i < g->nLinks; i++) jf(o, "%s[%u,%u]", i ? "," : "", g->links[i].a, g->links[i].b);
    o += "],\"frames\":[";
    for (int f = 0; f < n; f++) {
        jf(o, "%s{\"dt\":%d,\"a\":%u,\"b\":%u,\"v\":[", f ? "," : "", (int)(fr[f].upMs - g->eventUpMs), fr[f].a, fr[f].b);
        for (int i = 0; i < nc; i++) jf(o, "%s%u", i ? "," : "", fr[f].v[i]);
        o += "]}";
    }
    o += "]}";
    S->send(200, "application/json", o);
}

void fieldRoutes(WebServer& srv) {
    S = &srv;
    srv.on("/api/field", HTTP_GET, sendField);
    srv.on("/api/arm", HTTP_POST, [] {
        const String m = S->hasArg("m") ? S->arg("m") : "";
        ArmMode a = armFromName(m.c_str());
        if (m != "armed" && m != "ARMED" && m != "disarmed" && m != "DISARMED" && m != "quiet" && m != "QUIET")
            return bad("m=armed|disarmed|quiet");
        app::fieldArm(a);
        ok();
    });
    srv.on("/api/walk", HTTP_POST, [] { app::fieldWalk(argB("on", true)); ok(); });
    srv.on("/api/test", HTTP_POST, [] { app::fieldTest(argB("on", true)); ok(); });
    srv.on("/api/invert", HTTP_POST, [] { app::fieldInvert(argB("on", true)); ok(); });
    srv.on("/api/sched", HTTP_POST, [] {
        int i = argI("i", -1);
        if (i < 0 || i >= kMaxWindows) return bad("i=0..3");
        SchedWindow w;
        w.used = argB("used", true);
        w.days = (uint8_t)(argI("days", 0x7f) & 0x7f);
        w.startMin = (uint16_t)constrain(argI("start", 0), 0, 1439);
        w.endMin = (uint16_t)constrain(argI("end", 0), 0, 1439);
        w.mode = armFromName(S->hasArg("mode") ? S->arg("mode").c_str() : "ARMED");
        app::fieldSetSched(i, w);
        ok();
    });
    // browser time: the CYD has no internet in perimeter mode (soft-AP only), so the
    // dashboard sends its clock. tz = minutes EAST of UTC (JS: -getTimezoneOffset()).
    srv.on("/api/time", HTTP_POST, [] {
        uint32_t e = (uint32_t)strtoul(S->hasArg("epoch") ? S->arg("epoch").c_str() : "0", nullptr, 10);
        int tz = argI("tz", 0);
        if (e < 1700000000u || tz < -840 || tz > 840) return bad("epoch/tz");
        app::fieldSyncTime(e, tz);
        ok();
    });
    srv.on("/api/out", HTTP_POST, [] {
        int id = argI("id", 0);
        int pin = argI("pin", -1);
        OutKind k = pin < 0 ? OUT_OFF : outKindFromName(S->hasArg("kind") ? S->arg("kind").c_str() : "buzzer");
        bool low = argB("low", false);
        uint16_t mask = (uint16_t)argI("mask", defaultMask(k));
        if (id == 0 || (uint16_t)id == app::perimSelfId()) {
            const char* why = outPinProblem(pin, perim::nodeStats().hasDisplay);
            if (why) return bad(why);
            app::fieldQueueOut(pin, k, low, mask);
        } else {
            const char* why = outPinProblem(pin, false);
            if (why) return bad(why);
            perim::nodeSendOut((uint16_t)id, pin, k, low, mask);
        }
        ok();
    });
    srv.on("/api/chirp", HTTP_POST, [] {
        const String k = S->hasArg("k") ? S->arg("k") : "test";
        AlertKind a = alertFromName(k.c_str());
        if (a == AK_NONE) return bad("unknown kind");
        app::fieldChirp(a);
        ok();
    });
    srv.on("/api/learn", HTTP_POST, [] {
        if (argB("cancel", false)) { app::perimLearnCancel(); return ok(); }
        int s = constrain(argI("s", 30), 5, 300);
        app::perimLearn((uint32_t)s * 1000u);
        ok();
    });
    srv.on("/api/tune", HTTP_GET, sendTune);
    srv.on("/api/tune", HTTP_POST, [] {
        if (argB("reset", false)) { app::perimClearTunes(); return ok(); }
        int a = argI("a", 0), b = argI("b", 0);
        if (a <= 0 || b <= 0 || a == b) return bad("a,b node ids");
        float sens = constrain(argF("sens", 1.f), 0.25f, 4.f);
        float thr = constrain(argF("thr", 1.f), 1.f, 12.f);
        int clr = constrain(argI("clear", 0), 0, 30000);
        app::perimSetTune((uint16_t)a, (uint16_t)b, sens, thr, clr);
        ok();
    });
    srv.on("/api/health", HTTP_GET, sendHealth);
    srv.on("/api/events", HTTP_GET, sendEvents);
    srv.on("/api/events.csv", HTTP_GET, sendEventsCsv);
    srv.on("/api/events/clear", HTTP_POST, [] { app::fieldClearLog(); ok(); });
    srv.on("/api/replay", HTTP_GET, sendReplay);
    srv.on("/api/wiz", HTTP_POST, [] {
        const String a = S->hasArg("a") ? S->arg("a") : "";
        if (a == "start") app::fieldWizStart();
        else if (a == "stop") app::fieldWizStop();
        else if (a == "next") app::fieldWizNext();
        else if (a == "back") app::fieldWizBack();
        else if (a == "skip") app::fieldWizSkip();
        else if (a == "cal") { if (!app::fieldWizCal(argF("m", 0))) return bad("CAL needs the AT B step and 0.1..200 m"); }
        else if (a == "clear") app::fieldCalClear();
        else return bad("a=start|stop|next|back|skip|cal|clear");
        ok();
    });
}

}  // namespace web
