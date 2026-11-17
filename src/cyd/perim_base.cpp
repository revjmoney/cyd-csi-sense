// SPDX-License-Identifier: GPL-3.0-or-later
// CYD-CSI-SENSE by JMSCNC, Copyright (C) 2026 Rev. J. Money / JMSCNC (jmscnc.com).
// Licensed GPL-3.0-or-later; keep this attribution (GPLv3 section 7(b), see NOTICE.md).
#include "runtime.h"
#include "perim_base.h"

#include <Arduino.h>
#include <ESPmDNS.h>
#include <Preferences.h>
#include <esp_wifi.h>

#include "app_config.h"
#include "settings.h"
#include "perim_node.h"
#include "out_gpio.h"

using namespace csi;
using namespace csi::perim;

namespace app {
static PerimMap s_viewMap;
static MapMorph s_viewMorph;
PerimMap& perimViewMap(){return s_viewMap;}
MapMorph& perimViewMorph(){return s_viewMorph;}


static PerimMap* s_map;  // heap (~12 KB)
static MapMorph* s_disp;  // heap: on-screen node glide (display state, kept beside the map)
static SemaphoreHandle_t s_mux;
static bool s_active = false;
static bool s_master = false;
static bool s_hasDisplay = false;
static uint16_t s_self;
static uint32_t s_group;
static LayoutShape s_shape = SHAPE_AUTO;
static uint8_t s_circleN = 6;
static UiTheme s_theme = THEME_COLOR;
static bool s_dispAll = true;
struct DispOverride { uint16_t id; uint8_t on; };
static DispOverride s_dispOv[kMaxNodes];
static int s_dispOvN = 0;

struct SavedPos {  // layout v2
    uint16_t id;
    int16_t x, y;
    int8_t slot;
    uint8_t flags;  // bit0 placed, bit1 slotLocked
};

static void saveLayout() {
    Preferences pr;
    pr.begin("perimpos", false);
    pr.putUChar("ver", 3);
    pr.putUChar("shape", (uint8_t)s_shape);
    pr.putUChar("circN", s_circleN);
    if (s_map) {
        pr.putUChar("units", (uint8_t)s_map->units);
        pr.putFloat("bearing", s_map->layoutBearingDeg);
        pr.putFloat("rssi0", s_map->range.rssi0);
        pr.putFloat("pathN", s_map->range.pathN);
        pr.putFloat("d0", s_map->range.d0M);
        pr.putUChar("cal", s_map->range.calibrated ? 1 : 0);
        pr.putUChar("view", (uint8_t)s_map->view);
        pr.putUChar("gkind", (uint8_t)s_map->grid.kind);
        pr.putUChar("gdiv", s_map->grid.nDiv);
        pr.putUChar("gwedge", s_map->grid.nWedge);
        pr.putUChar("gring", s_map->grid.nRing);
        pr.putBytes("tapes", s_map->tapes, s_map->nTapes * sizeof(TapeOv));
    }
    SavedPos p[kMaxNodes];
    int n = 0;
    if (s_map) {
        for (auto& m : s_map->nodes)
            if (m.used && (m.placed || m.slotLocked))
                p[n++] = {m.id, m.x, m.y, m.slot, (uint8_t)((m.placed ? 1 : 0) | (m.slotLocked ? 2 : 0))};
    }
    pr.putBytes("pos", p, n * sizeof(SavedPos));
    pr.end();
}

static void saveTunes() {
    Preferences pr;
    pr.begin("perimtune", false);
    pr.putUChar("ver", 1);
    if (s_map) pr.putBytes("t", s_map->tunes, s_map->nTunes * sizeof(TuneRec));
    pr.end();
}

static void loadTunes() {
    Preferences pr;
    if (!pr.begin("perimtune", true)) return;
    // heap scratch: kMaxTunes x 8 B = 1 KB is too much for the callers' stacks. Older blobs
    // (48 records) are smaller than the buffer and load unchanged.
    TuneRec* t = runtime::makeArray<TuneRec>(runtime::Memory::Tunes,kMaxTunes);
    if (!t) { pr.end(); Serial.println("[cyd] tunes: no RAM to load"); return; }
    size_t len = pr.getBytes("t", t, sizeof(TuneRec) * kMaxTunes);
    pr.end();
    if (s_map) {
        int n = (int)(len / sizeof(TuneRec));
        for (int i = 0; i < n; i++) s_map->setTune(t[i].a, t[i].b, t[i].sens20 / 20.f, t[i].thr20 / 20.f, t[i].clearMs);
    }
    runtime::release(runtime::Memory::Tunes,t);
}

static void saveUi() {
    Preferences pr;
    pr.begin("cydui", false);
    pr.putUChar("theme", (uint8_t)s_theme);
    pr.putUChar("dispAll", s_dispAll ? 1 : 0);
    pr.putBytes("dispOv", s_dispOv, s_dispOvN * sizeof(DispOverride));
    pr.end();
}

void perimLoadUi() {
    Preferences pr;
    if (!pr.begin("cydui", true)) return;
    s_theme = pr.getUChar("theme", 0) ? THEME_RETRO : THEME_COLOR;
    s_dispAll = pr.getUChar("dispAll", 1) != 0;
    s_dispOvN = (int)(pr.getBytes("dispOv", s_dispOv, sizeof(s_dispOv)) / sizeof(DispOverride));
    pr.end();
}

static void loadIdentity(uint8_t& num, uint32_t& js) {
    Preferences pr;
    num = 0;
    js = 0;
    if (!pr.begin("perimnode", true)) return;
    num = pr.getUChar("num", 0);
    js = pr.getUInt("join", 0);
    pr.end();
}

static void saveIdentity(uint8_t num, uint32_t js) {
    Preferences pr;
    pr.begin("perimnode", false);
    pr.putUChar("num", num);
    pr.putUInt("join", js);
    pr.end();
}

static void loadLayout() {
    Preferences pr;
    if (!pr.begin("perimpos", true)) return;
    uint8_t ver = pr.getUChar("ver", 1);
    s_shape = (LayoutShape)pr.getUChar("shape", SHAPE_AUTO);
    if (s_shape >= SHAPE_COUNT) s_shape = SHAPE_CIRCLE;
    s_circleN = pr.getUChar("circN", 6);
    if (s_circleN < 3) s_circleN = 3;
    SavedPos p[kMaxNodes];
    size_t len = pr.getBytes("pos", p, sizeof(p));
    Units units = UNIT_M;
    float bearing = 0;
    RangeModel rm;
    MapView view = VIEW_BOTH;
    GridKind gk = GRID_SQUARE;
    uint8_t gdiv = 6, gwedge = 8, gring = 2;
    TapeOv tp[kMaxTapes];
    int nt = 0;
    bool haveV3 = ver >= 3;
    if (haveV3) {
        units = pr.getUChar("units", 0) ? UNIT_FT : UNIT_M;
        bearing = pr.getFloat("bearing", 0);
        rm.rssi0 = pr.getFloat("rssi0", rm.rssi0);
        rm.pathN = pr.getFloat("pathN", rm.pathN);
        rm.d0M = pr.getFloat("d0", rm.d0M);
        rm.calibrated = pr.getUChar("cal", 0) != 0;
        view = (MapView)pr.getUChar("view", VIEW_BOTH);
        gk = (GridKind)pr.getUChar("gkind", GRID_SQUARE);
        gdiv = pr.getUChar("gdiv", 6);
        gwedge = pr.getUChar("gwedge", 8);
        gring = pr.getUChar("gring", 2);
        size_t tl = pr.getBytes("tapes", tp, sizeof(tp));
        nt = (int)(tl / sizeof(TapeOv));
    }
    pr.end();
    if (!s_map) return;
    s_map->setShape(s_shape, s_circleN);
    if (haveV3) {
        s_map->setUnits(units);
        s_map->setBearing(bearing);
        s_map->setRangeModel(rm);
        s_map->setView(view);
        s_map->setGrid(gk, gdiv, gwedge, gring);
        for (int i = 0; i < nt; i++)
            if (tp[i].used) s_map->setTapeLink(tp[i].a, tp[i].b, tp[i].meters);
    }
    if (ver >= 2) {
        int n = (int)(len / sizeof(SavedPos));
        for (int i = 0; i < n; i++) {
            s_map->touchNode(p[i].id, 0, 0xff, 0, 0);
            if (p[i].flags & 1) s_map->place(p[i].id, p[i].x, p[i].y);
            if (p[i].flags & 2) s_map->assignSlot(p[i].id, p[i].slot);
        }
    } else {
        // v1: {uint16 id, int16 x, y}
        struct V1 { uint16_t id; int16_t x, y; };
        const V1* v = (const V1*)p;
        int n = (int)(len / sizeof(V1));
        for (int i = 0; i < n; i++) {
            s_map->touchNode(v[i].id, 0, 0xff, 0, 0);
            s_map->place(v[i].id, v[i].x, v[i].y);
        }
    }
}

static void onSummary(const PSummaryHead& h, const PEntry* e, uint32_t now) {
    if (!s_master) return;
    xSemaphoreTake(s_mux, portMAX_DELAY);
    s_map->ingest(h, e, now);
    xSemaphoreGive(s_mux);
}

static void onBeacon(const PBeacon& b, uint32_t now) {
    if (xSemaphoreTake(s_mux, 0) != pdTRUE) return;
    s_map->touchNode(b.h.src, b.vbatMv, b.hops, b.flags, now, b.nodeNum, b.joinSeq);
    xSemaphoreGive(s_mux);
}

static void onRole(bool master, uint8_t nodeNum, uint32_t joinSeq) {
    s_master = master;
    if (s_mux && s_map) {
        xSemaphoreTake(s_mux, portMAX_DELAY);
        if (master) { s_map->reset(s_self); s_disp->clear(); }  // we are the map sink now
        // re-apply saved layout on the fresh map
        xSemaphoreGive(s_mux);
        if (master) {
            xSemaphoreTake(s_mux, portMAX_DELAY);
            loadLayout();  // uses s_map
            loadTunes();
            xSemaphoreGive(s_mux);
        }
    }
    Serial.printf("[cyd] perimeter %s  node %u  joinSeq %u\n", master ? "MASTER" : "follower", nodeNum,
                  (unsigned)joinSeq);
    if (master) {
        MDNS.end();
        if (MDNS.begin("cyd-csi")) MDNS.addService("http", "tcp", 80);
    } else {
        MDNS.end();
    }
}

static void onIdent(uint8_t nodeNum, uint32_t joinSeq) { saveIdentity(nodeNum, joinSeq); }

static void onHealth(const PHealth& h, uint32_t now) {
    if (!s_master || !s_mux) return;
    xSemaphoreTake(s_mux, portMAX_DELAY);
    s_map->health(h, now);
    xSemaphoreGive(s_mux);
}

// Any CYD (master or follower): a new alert in the master's PT_STATE -> local buzzer/relay.
static void onAlert(uint8_t kind, const PState& st) {
    (void)st;
    csi::field::outFire((csi::field::AlertKind)kind);
}

static PerimFieldHooks s_fieldHooks = {};

void perimSetFieldHooks(const PerimFieldHooks& h) { s_fieldHooks = h; }

static void onOut(int pin, uint8_t kind, bool low, uint16_t mask) {
    if (s_fieldHooks.queueOut) s_fieldHooks.queueOut(pin, kind, low, mask);
}

static void onDisp(bool on) {
    // only used if this CYD is a follower node; the UI reads nodeDisplayOn()
    (void)on;
}

static void mapTask(void*) {
    TickType_t last = xTaskGetTickCount();
    for (;;) {
        vTaskDelayUntil(&last, pdMS_TO_TICKS(500));
        if (!s_master) continue;
        uint32_t now = millis();
        xSemaphoreTake(s_mux, portMAX_DELAY);
        s_map->touchNode(s_self, 0, 0, PF_BASE | (s_hasDisplay ? PF_HAS_DISPLAY : 0) | (s_dispAll ? PF_DISP_ON : 0), now,
                         nodeNumber(), nodeJoinSeq());
        s_map->update(now);
        s_disp->tick(*s_map, now);  // same clock and place as the old in-map tickMorph
        if (s_map->learnDone) {
            int n = s_map->learnedLinks;
            s_map->learnDone = false;
            saveTunes();
            if (s_fieldHooks.onLearnDone) s_fieldHooks.onLearnDone(n);
        }
        PState fst = {};
        bool fsend = s_fieldHooks.onMap ? s_fieldHooks.onMap(*s_map, *s_disp, now, fst) : false;
        // Flood a compact layout so followers can show estimated distance / bearing.
        static uint16_t s_laySeq = 0;
        static uint32_t s_lastLay = 0;
        bool send = (now - s_lastLay > 2000) || s_map->layoutDirty;
        PLayoutHead lh = {};
        PLayoutNode rows[kMaxNodes];
        int nr = 0;
        if (send) {
            s_lastLay = now;
            lh.seq = ++s_laySeq;
            lh.ttl = kTtl;
            lh.rssi0x10 = (int16_t)(s_map->range.rssi0 * 10.f);
            lh.pathNx10 = (int16_t)(s_map->range.pathN * 10.f);
            lh.d0cm = (int16_t)(s_map->range.d0M * 100.f);
            lh.bearingx10 = (int16_t)(s_map->layoutBearingDeg * 10.f);
            lh.cal = s_map->range.calibrated ? 1 : 0;
            lh.units = (uint8_t)s_map->units;
            lh.originId = s_map->baseId;
            for (auto& n : s_map->nodes) {
                if (!n.used || !n.hasMetric) continue;
                if (n.nodeNum == 1) lh.originId = n.id;
                float cmx = n.xm * 100.f, cmy = n.ym * 100.f;
                if (cmx > 32767) cmx = 32767;
                if (cmx < -32768) cmx = -32768;
                if (cmy > 32767) cmy = 32767;
                if (cmy < -32768) cmy = -32768;
                rows[nr++] = {n.id, (int16_t)cmx, (int16_t)cmy, n.nodeNum, 0};
            }
        }
        xSemaphoreGive(s_mux);
        if (send && nr >= 1) nodeSendLayout(lh, rows, nr);
        if (fsend) nodeSendState(fst);
    }
}

void perimBegin() {
    s_map = runtime::make<PerimMap>(runtime::Memory::MeshMap);
    s_disp = runtime::make<MapMorph>(runtime::Memory::MeshMorph);
    if(!s_map || !s_disp){Serial.println("# resource fault: map unavailable");return;}
    s_disp->attach(*s_map);  // the map reports logical moves; s_disp owns the on-screen glide
    s_mux = static_cast<SemaphoreHandle_t>(runtime::createMutex(runtime::Mutex::Map));
    if(!s_mux){Serial.println("# resource fault: map mutex unavailable");return;}
    uint8_t mac[6];
    esp_read_mac(mac, ESP_MAC_WIFI_STA);
    s_self = nodeIdFromMac(mac);
    s_map->reset(s_self);
    s_disp->clear();
    perimLoadUi();
    loadLayout();
    loadTunes();
    uint8_t num = 0;
    uint32_t js = 0;
    loadIdentity(num, js);
    NodeConfig nc;
    nc.isBase = false;
    nc.channel = CFG_PERIM_CHANNEL;
    nc.beaconHz = CFG_PERIM_BEACON_HZ;
    nc.lowPower = false;
    nc.kSigma = CFG_PERIM_K;
    nc.group = credentials().group;
    nc.nodeNum = num;
    nc.joinSeq = js;
#ifdef CSI_ROLE_CYD
    nc.hasDisplay = true;
#else
    nc.hasDisplay = false;
    nc.lowPower = CFG_PERIM_LOW_POWER;
    nc.vbatPin = CFG_NODE_VBAT_PIN;
    nc.vbatDivider = CFG_NODE_VBAT_DIVIDER;
#endif
    s_hasDisplay=nc.hasDisplay;
    nc.displayOn = s_dispAll;
    nodeSetFieldHooks(onHealth, onAlert, onOut);
    csi::field::outBegin(nc.hasDisplay);
    {
        csi::field::OutCfg oc = csi::field::outConfig();
        nodeSetOutInfo(oc.pin, (uint8_t)oc.kind, oc.activeLow);
    }
    if (s_fieldHooks.begin) s_fieldHooks.begin();
    nodeBegin(nc, onSummary, onBeacon, nullptr, onRole, onDisp, onIdent);
    if(!runtime::taskRunning(runtime::Task::MeshCsi) || !runtime::taskRunning(runtime::Task::Beacon) ||
       !runtime::taskRunning(runtime::Task::Relay) || !runtime::taskRunning(runtime::Task::Sink) ||
       !runtime::taskRunning(runtime::Task::Election))return;
    s_group = nodeStats().group;
    runtime::startTask(runtime::Task::Map,mapTask);
    s_active = true;
}

bool perimActive() { return s_active; }
bool perimIsMaster() { return s_master; }

void perimCopy(PerimMap& out, MapMorph* disp) {
    if (!s_active) return;
    xSemaphoreTake(s_mux, portMAX_DELAY);
    out = *s_map;
    out.moveFn = nullptr;  // the copy must not drive s_disp from another task
    out.moveCtx = nullptr;
    if (disp) *disp = *s_disp;
    xSemaphoreGive(s_mux);
}

void perimPlace(uint16_t id, int x, int y) {
    if (!s_active || !s_mux) return;
    xSemaphoreTake(s_mux, portMAX_DELAY);
    s_map->place(id, x, y);
    saveLayout();
    xSemaphoreGive(s_mux);
}

void perimAssignSlot(uint16_t id, int slot) {
    if (!s_active || !s_mux) return;
    xSemaphoreTake(s_mux, portMAX_DELAY);
    s_map->assignSlot(id, slot);
    s_map->layout();
    saveLayout();
    xSemaphoreGive(s_mux);
}

void perimSetShape(LayoutShape s, int circleN) {
    s_shape = s;
    if (circleN > 0) s_circleN = (uint8_t)(circleN < 3 ? 3 : circleN > 23 ? 23 : circleN);
    if (s_active && s_mux) {
        xSemaphoreTake(s_mux, portMAX_DELAY);
        s_map->setShape(s, s_circleN);
        s_map->layout();
        saveLayout();
        xSemaphoreGive(s_mux);
    } else {
        Preferences pr;
        pr.begin("perimpos", false);
        pr.putUChar("ver", 2);
        pr.putUChar("shape", (uint8_t)s_shape);
        pr.putUChar("circN", s_circleN);
        pr.end();
    }
}

LayoutShape perimShape() { return s_shape; }
int perimCircleN() { return s_circleN; }

void perimAutoLayout() {
    if (!s_active || !s_mux) return;
    xSemaphoreTake(s_mux, portMAX_DELAY);
    s_map->clearSlots();
    s_map->layout();
    saveLayout();
    xSemaphoreGive(s_mux);
}
void perimRingLayout() { perimAutoLayout(); }

void perimRebaseline() { nodeRebaseline(); }
uint16_t perimSelfId() { return s_self; }
uint32_t perimGroupId() { return s_group; }
uint8_t perimNodeNum() { return nodeNumber(); }
uint32_t perimJoinSeq() { return nodeJoinSeq(); }
uint16_t perimMasterId() { return nodeMasterId(); }

void perimSetTheme(UiTheme t) {
    s_theme = t;
    saveUi();
}
UiTheme perimTheme() { return s_theme; }

void perimSetDisplays(uint16_t target, bool on) {
    if (target == 0) {
        s_dispAll = on;
        s_dispOvN = 0;  // a global command clears overrides
    } else {
        int i = 0;
        for (; i < s_dispOvN; i++)
            if (s_dispOv[i].id == target) break;
        if (i == s_dispOvN && s_dispOvN < kMaxNodes) s_dispOvN++;
        if (i < s_dispOvN) s_dispOv[i] = {target, (uint8_t)(on ? 1 : 0)};
    }
    saveUi();
    if (s_active) nodeSendDisplay(target, on);
}

bool perimDisplaysOn() { return s_dispAll; }

bool perimNodeDisplayOn(uint16_t id) {
    for (int i = 0; i < s_dispOvN; i++)
        if (s_dispOv[i].id == id) return s_dispOv[i].on != 0;
    return s_dispAll;
}

void perimSetUnits(Units u) {
    if (s_active && s_mux) {
        xSemaphoreTake(s_mux, portMAX_DELAY);
        s_map->setUnits(u);
        saveLayout();
        xSemaphoreGive(s_mux);
    }
}
Units perimUnits() { return s_map ? s_map->units : UNIT_M; }

void perimSetBearing(float deg) {
    if (s_active && s_mux) {
        xSemaphoreTake(s_mux, portMAX_DELAY);
        s_map->setBearing(deg);
        s_map->layout();
        saveLayout();
        xSemaphoreGive(s_mux);
    }
}
float perimBearing() { return s_map ? s_map->layoutBearingDeg : 0; }

void perimCalibrate(float dMeters, float rssiAtD) {
    if (s_active && s_mux) {
        xSemaphoreTake(s_mux, portMAX_DELAY);
        s_map->calibrate(dMeters, rssiAtD);
        s_map->layout();
        saveLayout();
        xSemaphoreGive(s_mux);
    }
}
void perimSetTape(uint16_t a, uint16_t b, float meters) {
    if (s_active && s_mux) {
        xSemaphoreTake(s_mux, portMAX_DELAY);
        s_map->setTapeLink(a, b, meters);
        s_map->layout();
        saveLayout();
        xSemaphoreGive(s_mux);
    }
}
void perimClearTape(uint16_t a, uint16_t b) {
    if (s_active && s_mux) {
        xSemaphoreTake(s_mux, portMAX_DELAY);
        s_map->clearTapeLink(a, b);
        s_map->layout();
        saveLayout();
        xSemaphoreGive(s_mux);
    }
}
void perimSetGrid(GridKind k, uint8_t nDiv, uint8_t nWedge, uint8_t nRing) {
    if (s_active && s_mux) {
        xSemaphoreTake(s_mux, portMAX_DELAY);
        s_map->setGrid(k, nDiv, nWedge, nRing);
        saveLayout();
        xSemaphoreGive(s_mux);
    }
}
void perimSetView(MapView v) {
    if (s_active && s_mux) {
        xSemaphoreTake(s_mux, portMAX_DELAY);
        s_map->setView(v);
        saveLayout();
        xSemaphoreGive(s_mux);
    }
}
MapView perimView() { return s_map ? s_map->view : VIEW_BOTH; }
GridKind perimGridKind() { return s_map ? s_map->grid.kind : GRID_SQUARE; }

void perimSetTune(uint16_t a, uint16_t b, float sens, float thr, int clearMs) {
    if (!s_active || !s_mux) return;
    xSemaphoreTake(s_mux, portMAX_DELAY);
    if (!s_map->setTune(a, b, sens, thr, clearMs) && a != b)
        Serial.printf("[cyd] tune %04X-%04X dropped: table full (%d), %u refused\n", a, b, kMaxTunes,
                      (unsigned)s_map->tunesDropped);
    saveTunes();
    xSemaphoreGive(s_mux);
}
void perimClearTunes() {
    if (!s_active || !s_mux) return;
    xSemaphoreTake(s_mux, portMAX_DELAY);
    s_map->clearTunes();
    saveTunes();
    xSemaphoreGive(s_mux);
}
void perimLearn(uint32_t durMs) {
    if (!s_active || !s_mux) return;
    xSemaphoreTake(s_mux, portMAX_DELAY);
    s_map->learnBegin(millis(), durMs);
    xSemaphoreGive(s_mux);
}
void perimLearnCancel() {
    if (!s_active || !s_mux) return;
    xSemaphoreTake(s_mux, portMAX_DELAY);
    s_map->learnCancel();
    xSemaphoreGive(s_mux);
}
void perimSetRange(float rssi0At1m, float pathN, bool calibrated) {
    if (!s_active || !s_mux) return;
    xSemaphoreTake(s_mux, portMAX_DELAY);
    RangeModel rm = s_map->range;
    rm.d0M = 1.0f;
    rm.rssi0 = rssi0At1m;
    rm.pathN = pathN;
    rm.calibrated = calibrated;
    s_map->setRangeModel(rm);
    s_map->layout();
    saveLayout();
    xSemaphoreGive(s_mux);
}
void perimWithMap(void (*fn)(PerimMap& m, void* ctx), void* ctx) {
    if (!s_active || !s_mux) return;
    xSemaphoreTake(s_mux, portMAX_DELAY);
    fn(*s_map, ctx);
    xSemaphoreGive(s_mux);
}

}  // namespace app
