// SPDX-License-Identifier: GPL-3.0-or-later
// CYD-CSI-SENSE by JMSCNC, Copyright (C) 2026 Rev. J. Money / JMSCNC (jmscnc.com).
// Licensed GPL-3.0-or-later; keep this attribution (GPLv3 section 7(b), see NOTICE.md).
//
// PERIMETER MODE core (portable, host-tested). Any number of ESP32 nodes plus the CYD base:
//   * every unit broadcasts a small authenticated ESP-NOW beacon a few times a second on a
//     fixed channel; whoever hears it adds the sender to its neighbour table (auto-join)
//   * every unit measures CSI on each neighbour's beacons and keeps a per-link motion score
//     against its own adaptive baseline (score 1.0 = threshold)
//   * every unit sends a compact summary (peer id, score, rssi per link) that is flooded
//     hop-by-hop with a TTL and (origin, seq) de-duplication, so nodes beyond the base's
//     range still reach it
//   * the base keeps a link map and estimates a contact from the disturbed link lines
//     (weighted crossing points / midpoints). Contact is still link geometry.
//   * RSSI log-distance estimates (CAL / tape overrides) feed MDS positions, area and
//     perimeter. Figures are estimates ("est. ±"); layout bearing is relative to
//     node 1, not a sensing direction. Grid cells are approximate.
// Group key: messages carry a 32-bit group id and a 64-bit SipHash-2-4 tag keyed from the
// group passphrase, so other people's units (or a different group) are ignored. It is
// authentication against casual joining, not encryption, and it does not stop replays.
#pragma once
#include <stddef.h>
#include <stdint.h>

#include "csi_dsp.h"
#include "perim_geom.h"

namespace csi {
namespace perim {

constexpr int kMaxNbr = 12;      // neighbours tracked per unit (CSI links)
constexpr int kMaxNodes = 24;    // nodes on the base map
constexpr int kMaxLinks = 128;   // undirected links on the base map (all hearing pairs)
constexpr int kMaxEntries = 12;  // links per summary (= kMaxNbr)
constexpr uint8_t kTtl = 8;      // max hops a summary travels
constexpr uint16_t kMagicP = 0x4D50;  // "PM"
constexpr uint8_t kPVer = 3;
constexpr int kMapSize = 1000;   // map units, square
constexpr int kTrailMax = 24;

enum PType : uint8_t { PT_BEACON = 1, PT_SUMMARY = 2, PT_CTRL = 3, PT_LAYOUT = 4, PT_STATE = 5, PT_HEALTH = 6, PT_ANNOUNCE = 7 };
enum PFlags : uint8_t {
    PF_BASE = 1, PF_LOWPOWER = 2, PF_NODE_BUILD = 4,
    PF_HAS_DISPLAY = 8, PF_DISP_ON = 16
};

// ---- keys / ids ----
uint64_t siphash24(const uint8_t key[16], const uint8_t* m, size_t n);
struct GroupKey {
    uint8_t k[16];
    uint32_t id;
};
GroupKey groupKeyFrom(const char* passphrase);
uint16_t nodeIdFromMac(const uint8_t* mac);  // low two MAC bytes, 0 and 0xffff avoided

// ---- wire format (little-endian, packed; tag = SipHash over everything before it) ----
struct __attribute__((packed)) PHeader {
    uint16_t magic;
    uint8_t ver, type;
    uint32_t group;
    uint16_t src;  // unit that transmitted this frame (relays put their own id here)
};
struct __attribute__((packed)) PBeacon {
    PHeader h;
    uint16_t seq;
    uint8_t flags, hops;  // hops to the base (0 = master/base, 0xff = unknown)
    uint16_t vbatMv;      // 0 = not measured
    uint8_t nNbr, hz;
    uint8_t nodeNum;      // 1..N, 0 = not yet assigned
    uint8_t pad;
    uint32_t joinSeq;     // 1 = first to join, 0 = unassigned; lower wins master election
    uint64_t tag;
};
// Election advertisements preserve the origin across relays; MAC breaks join-order ties.
struct __attribute__((packed)) PAnnounce {
    PHeader h;
    uint16_t seq;
    uint8_t ttl, mac[6], nodeNum;
    uint32_t joinSeq;
    uint8_t flags;
    uint64_t tag;
};
// PC_OUT: master -> one node: nodeNum = GPIO (0xff none), disp = OutKind | activeLow << 4,
// joinSeq = alert mask. TTL-limited flood, best effort; the node reports its pin in PT_HEALTH.
enum PCtrlCmd : uint8_t { PC_JOIN = 1, PC_ASSIGN = 2, PC_DISP = 3, PC_OUT = 4 };
struct __attribute__((packed)) PCtrl {
    PHeader h;
    uint16_t seq;
    uint8_t ttl;
    uint8_t cmd, nodeNum;
    uint16_t target;      // wire id; 0 = all (PC_DISP)
    uint32_t joinSeq;
    uint8_t disp, pad;    // 0 off, 1 on, 0xff n/a
    uint64_t tag;
};
// Master layout flood: packed centimetres, cal and bearing (layout only, rel. node 1).
struct __attribute__((packed)) PLayoutHead {
    PHeader h;
    uint16_t seq;
    uint8_t ttl, n;       // n node records
    int16_t rssi0x10;     // range.rssi0 * 10
    int16_t pathNx10;     // range.pathN * 10
    int16_t d0cm;         // range.d0M * 100
    int16_t bearingx10;   // layoutBearingDeg * 10
    uint8_t cal, units;   // calibrated flag, Units
    uint16_t originId;    // node 1 / layout origin
};
struct __attribute__((packed)) PLayoutNode {
    uint16_t id;
    int16_t xcm, ycm;     // metres * 100, origin at node 1, y down
    uint8_t nodeNum;
    uint8_t pad;
};
// Master field state flood (arm mode, walk test, alarm, chirp trigger, calibration wizard step).
enum SFlags : uint8_t {
    SF_WALK = 1, SF_ALARM = 2, SF_INVERT = 4, SF_TEST = 8, SF_LEARN = 16, SF_SCHED = 32, SF_COLOR = 64, SF_DISPLAY_TEST = 128
};
struct __attribute__((packed)) PState {
    PHeader h;
    uint16_t seq;
    uint8_t ttl;
    uint8_t mode;         // field::ArmMode (effective)
    uint8_t flags;        // SFlags
    uint8_t alertKind;    // field::AlertKind of the newest alert
    uint16_t alertSeq;    // bumps once per alert; nodes chirp when it changes
    uint16_t linkA, linkB;  // newest tripped link (0 = none)
    uint8_t strengthx10;
    uint8_t lostN;        // nodes currently NODE LOST
    uint8_t wizStep;      // calibration wizard step (0 = off)
    uint8_t pad;
    uint16_t wizA, wizB;
    uint64_t tag;
};
// Node health, flooded toward the master every few seconds (gradient relay like summaries).
struct __attribute__((packed)) PHealth {
    PHeader h;
    uint16_t orig, seq;
    uint8_t ttl, txHops;
    uint32_t upS;
    uint16_t vbatMv;      // 0 = not readable
    int8_t rssiBest;      // strongest neighbour RSSI heard (dBm), 0 = none
    uint8_t outPin;       // 0xff = none
    uint8_t outKind;      // field::OutKind | activeLow << 4
    uint8_t nNbr;
    uint8_t flags;        // PF_* of the origin
    uint8_t pad;
    uint64_t tag;
};
static_assert(sizeof(PState) <= 250 && sizeof(PHealth) <= 250, "ESP-NOW payload limit");

constexpr size_t layoutSize(int n) {
    return sizeof(PLayoutHead) + (size_t)n * sizeof(PLayoutNode) + 8;
}
static_assert(layoutSize(kMaxNodes) <= 250, "ESP-NOW payload limit");
struct __attribute__((packed)) PEntry {
    uint16_t peer;   // the neighbour whose beacons we measured (link peer -> origin)
    uint8_t score;   // x20, 255 = 12.75+
    int8_t rssi;
};
struct __attribute__((packed)) PSummaryHead {
    PHeader h;
    uint16_t orig, seq;
    uint8_t ttl, hops;    // hops: the origin's hops to the base (for the map)
    uint8_t txHops;       // hops of whoever transmitted this copy (relays overwrite it)
    uint16_t vbatMv;
    uint8_t flags, n;
};
// Gradient flooding: a unit only re-broadcasts a summary it hasn't seen when it is closer to
// the base than the copy's transmitter (or either hop count is unknown). The base never relays.
inline bool shouldRelay(bool isBase, uint8_t myHops, uint8_t txHops, uint8_t ttl) {
    if (isBase || ttl <= 1) return false;
    return myHops == 0xff || txHops == 0xff || myHops < txHops;
}
constexpr size_t summarySize(int n) { return sizeof(PSummaryHead) + n * sizeof(PEntry) + 8; }
static_assert(summarySize(kMaxEntries) <= 250, "ESP-NOW payload limit");

void sealFrame(uint8_t* buf, size_t lenWithTag, const GroupKey& g);   // writes the last 8 bytes
// checks size, magic, version, group and tag; returns the type or 0
uint8_t openFrame(const uint8_t* buf, size_t len, const GroupKey& g);

inline uint8_t qScore(float s) { float v = s * 20.0f + 0.5f; return (uint8_t)(v < 0 ? 0 : v > 255 ? 255 : v); }
inline float dqScore(uint8_t q) { return q / 20.0f; }

// ---- per-link motion score against an adaptive baseline ----
class PerimLink {
public:
    void reset();
    void push(const PacketFeatures& f, float rssi, uint32_t nowMs);   // one CSI packet
    void pushFeat(const float* feat26, float rssi, uint32_t nowMs);  // already-filtered features
    void tick(uint32_t nowMs);  // call at the summary rate (1-2 Hz)
    float score() const { return score_; }
    bool calibrated() const { return calibrated_; }
    bool fresh(uint32_t nowMs) const { return packets_ && nowMs - lastMs_ < 3000; }
    float rssi() const { return rssi_; }
    float rate() const { return rate_; }
    uint32_t packets() const { return packets_; }
    float energy() const { return energy_; }

    static constexpr uint32_t kWarmMs = 4000, kCalMs = 20000;
    float k = 3.0f;  // threshold in log-sd units

private:
    Hampel<kLinkDims, 5> hampel_;
    float mean_[kLinkDims] = {}, var_[kLinkDims] = {};
    bool init_ = false, calibrated_ = false;
    uint32_t firstMs_ = 0, lastMs_ = 0, packets_ = 0, ratePk_ = 0, rateMs_ = 0, hotSinceMs_ = 0;
    float rssi_ = 0, rate_ = 0, energy_ = 0, score_ = 0;
    Welford cal_;
    float mu_ = 0, sd_ = 0;
};

// ---- flooding de-dup ----
class Dedupe {
public:
    bool seen(uint16_t orig, uint16_t seq);  // true if already seen; otherwise remembers it
private:
    uint32_t keys_[64] = {};
    bool used_[64] = {};
    int head_ = 0;
};

// ---- neighbour table (auto-join) ----
struct Neighbor {
    bool used = false;
    uint8_t mac[6] = {};
    uint16_t id = 0;
    uint8_t flags = 0, hops = 0xff;
    uint16_t vbat = 0;
    float rssi = 0;
    uint32_t lastMs = 0;
    uint8_t nodeNum = 0;
    uint32_t joinSeq = 0;
};
class NeighborTable {
public:
    int find(const uint8_t* mac) const;
    // returns the slot, sets *isNew when a slot was (re)assigned; -1 when full
    int upsert(const uint8_t* mac, const PBeacon& b, float rssi, uint32_t nowMs, bool* isNew);
    // frees slots silent for timeoutMs, returns a bitmask of freed slots
    uint32_t expire(uint32_t nowMs, uint32_t timeoutMs = 10000);
    uint8_t hopsToBase(bool isBase) const;  // 0 for the base, min(neighbour)+1, 0xff unknown
    int count() const;
    Neighbor n[kMaxNbr];
};


// ---- layout shapes (slot positions + expected tripwire pairs) ----
enum LayoutShape : uint8_t {
    SHAPE_TRIANGLE = 0, SHAPE_SQUARE = 1, SHAPE_CIRCLE = 2, SHAPE_OCTAGON = 3,
    SHAPE_AUTO = 4, SHAPE_LINE = 5, SHAPE_PENTAGON = 6, SHAPE_HEXAGON = 7, SHAPE_HEPTAGON = 8,
    SHAPE_COUNT = 9
};
const char* shapeName(LayoutShape s);
LayoutShape shapeFromName(const char* s);  // unknown -> SHAPE_CIRCLE
// Auto picks a shape from the perimeter node count (excluding the control center): 2 line, 3 triangle,
// 4 square, 5 pentagon, 6 hexagon, 7 heptagon, 8 octagon, more than 8 a circle.
LayoutShape autoShapeForCount(int nLive);
LayoutShape resolvedShape(LayoutShape s, int nLive);
int shapeSlotCount(LayoutShape s, int circleN);
int shapeNeedCount(LayoutShape s, int circleN);  // nodes needed for a full explicit shape (not counting the base; Auto needs 2)
void shapeSlotXY(LayoutShape s, int circleN, int slot, int16_t* x, int16_t* y);
// Every pair of slots (complete graph): perimeter edges plus interior chords / centre-lines.
// Every such pair is a tripwire once the two nodes hear each other.
int shapeExpectedPairs(LayoutShape s, int circleN, uint8_t* a, uint8_t* b, int max);

// Nearest-neighbour ring order from a pairwise RSSI matrix (higher = closer).
// rssi is n*n, row-major; missing links can be -100. Fallback: sort by id (MAC order).
// Writes n ids into order[] and returns n.
int ringOrderFromRssi(const uint16_t* ids, const int8_t* rssi, int n, uint16_t* order);

// ---- cluster numbering + master election (portable, host-tested) ----
// Lowest joinSeq wins; joinSeq 0 (unassigned) never beats an assigned node; ties broken
// by MAC (lowest). Fail over when the master is silent; a returned earlier node (lower
// joinSeq) reclaims after kElectReclaimMs. First node to boot, if alone after the listen
// window, becomes node 1 / joinSeq 1 / master.
constexpr uint32_t kElectListenMs = 4000;
constexpr uint32_t kElectFailMs = 10000;
constexpr uint32_t kElectReclaimMs = 2000;
struct Announce {
    bool used = false;
    uint16_t id = 0;
    uint8_t mac[6] = {};
    uint8_t nodeNum = 0;
    uint32_t joinSeq = 0;
    uint8_t flags = 0;
    uint32_t lastMs = 0;
};
class ClusterElect {
public:
    void reset();
    void setSelf(uint16_t id, const uint8_t* mac, uint8_t nodeNum, uint32_t joinSeq, uint8_t flags);
    void setListenUntil(uint32_t ms) { listenUntilMs_ = ms; }
    void hear(const Announce& a, uint32_t nowMs);
    void expire(uint32_t nowMs, uint32_t timeoutMs = 10000);
    // bit0 identity changed, bit1 became master, bit2 left master, bit3 want PC_JOIN
    uint8_t tick(uint32_t nowMs);
    bool isMaster() const { return self.flags & PF_BASE; }
    bool listening(uint32_t nowMs) const { return nowMs < listenUntilMs_; }
    uint16_t masterId() const { return masterId_; }
    uint8_t selfNum() const { return self.nodeNum; }
    uint32_t selfJoinSeq() const { return self.joinSeq; }
    uint8_t assignNext(uint16_t id, const uint8_t* mac, uint32_t* joinSeqOut);
    void applyAssign(uint8_t nodeNum, uint32_t joinSeq);
    static bool better(uint32_t jsA, const uint8_t* macA, uint32_t jsB, const uint8_t* macB);

    Announce self;
    Announce peers[kMaxNodes];
    uint16_t masterId_ = 0;
    uint32_t nextJoinSeq_ = 1;
    uint8_t nextNum_ = 1;
    uint32_t listenUntilMs_ = 0;
    uint32_t betterSinceMs_ = 0;
    uint16_t betterId_ = 0;

private:
    const Announce* pickBest() const;
    void becomeMaster();
    void leaveMaster();
    void bumpWatermarks();
};

// ---- base-station map ----
struct MapNode {
    bool used = false;
    uint16_t id = 0;
    uint32_t lastMs = 0;
    uint16_t vbat = 0;
    uint8_t hops = 0xff, flags = 0;
    int16_t x = 0, y = 0;    // logical map units 0..kMapSize (the glide on screen is map_morph.h)
    float xm = 0, ym = 0;    // metres, origin at node 1 (layout, not sensing)
    bool hasMetric = false;
    bool placed = false;     // manual freeform x,y (overrides slot)
    int8_t slot = -1;      // shape slot, -1 none yet
    bool slotLocked = false;  // manual slot assignment; overrides auto-arrange
    uint8_t nodeNum = 0;   // stable 1..N cluster number
    uint32_t joinSeq = 0;
    // health (master side)
    bool heard = false;      // heard since boot (a node only loaded from NVS is "waiting")
    bool lost = false;       // was heard, now silent for more than kLostMs: NODE LOST
    uint32_t lostSinceMs = 0;
    bool hasHealth = false;
    uint32_t upS = 0, upAtMs = 0;  // uptime from PT_HEALTH, and when it arrived
    int8_t rssiBest = 0;     // node's strongest neighbour (from PT_HEALTH)
    uint8_t outPin = 0xff, outKind = 0, nNbr = 0;
};
constexpr uint32_t kLostMs = 12000;  // silent this long after being heard = NODE LOST

// Per-link tuning (saved by the app). Effective score = raw * sens / thr; tripped while > 1,
// held for clearMs after it last exceeded 1 (time-to-clear).
// One tune per link the map can hold (kMaxLinks). Pairs outlive recycled links, so the table
// can still fill; setTune then returns false and counts it in PerimMap::tunesDropped.
constexpr int kMaxTunes = kMaxLinks;
struct TuneRec {
    uint16_t a = 0, b = 0;     // a < b
    uint8_t sens20 = 20;       // sensitivity x20 (1.0 = 20), 0.25..4
    uint8_t thr20 = 20;        // threshold x20 (1.0 = 20), 1..12 (learn sets this)
    uint16_t clearMs = 0;      // 0 = clear immediately (old behaviour)
};
struct MapLink {
    bool used = false;
    uint16_t a = 0, b = 0;      // a < b
    float sAB = 0, sBA = 0;     // score measured at b (from a's beacons) / at a
    uint32_t tAB = 0, tBA = 0;
    int8_t rssi = -100;
    float score(uint32_t nowMs) const;
    // tuning (copied from the tune table) + runtime trip state
    float sens = 1.f, thr = 1.f;
    uint16_t clearMs = 0;
    bool trip = false;
    uint32_t overMs = 0, tripSinceMs = 0;
    float eff = 0;           // raw * sens / thr at the last update
    float learnPeak = 0;     // raw peak during a learn window
    bool learnSeen = false;
};
struct ContactEst {
    bool active = false;
    float x = 0, y = 0;     // map units
    float strength = 0;     // max disturbed link score
    int nLinks = 0;         // disturbed links
    int trend = 0;          // +1 toward the base on the map, -1 away, 0 steady/unknown
    uint32_t sinceMs = 0;
    uint16_t linkA = 0, linkB = 0;  // strongest link
};

class PerimMap;
// Optional observer of logical node moves. The on-screen glide (map_morph.h) lives outside
// the map and follows these. snap = manual place() (jump); otherwise a layout move (glide).
// Called just before the node's x/y change, so m.nodes[idx] still holds the old position.
using MoveFn = void (*)(void* ctx, const PerimMap& m, int idx, int16_t x, int16_t y, bool snap);

class PerimMap {
public:
    void reset(uint16_t baseId);
    void ingest(const PSummaryHead& h, const PEntry* e, uint32_t nowMs);
    void place(uint16_t id, int x, int y);
    void unplaceAll();
    void assignSlot(uint16_t id, int slot);  // slot < 0 clears a manual slot
    void clearSlots();                       // drop manual slots + freeform; auto-arrange
    void setShape(LayoutShape s, int circleN = 0);
    void layout();                 // shape slots; Auto follows live count; unlocked nodes auto-arranged (approx.)
    void update(uint32_t nowMs);   // contact, grid, call at ~2 Hz (then tick MapMorph)
    int findNode(uint16_t id) const;
    int nodeCount() const;
    int linkCount() const;
    int slotCount() const;
    int needCount() const;         // nodes needed for a full explicit shape (excl. the base)
    int readyCount() const;        // non-base nodes currently on the map
    int liveCount() const;         // every used node, including the base
    bool waiting() const;
    LayoutShape resolved() const { return resolvedShape_; }
    void setUnits(Units u) { units = u; }
    void setBearing(float deg) { layoutBearingDeg = deg; layoutDirty = true; }
    void setRangeModel(const RangeModel& m) { range = m; layoutDirty = true; }
    void calibrate(float dMeters, float rssiAtD);
    bool setTapeLink(uint16_t a, uint16_t b, float meters);
    void clearTapeLink(uint16_t a, uint16_t b);
    void setGrid(GridKind k, uint8_t nDiv, uint8_t nWedge, uint8_t nRing);
    void setView(MapView v) { view = v; }
    // per-link tuning
    bool setTune(uint16_t a, uint16_t b, float sens, float thr, int clearMs);  // clearMs < 0 = keep
    const TuneRec* findTune(uint16_t a, uint16_t b) const;
    void clearTunes();
    void learnBegin(uint32_t nowMs, uint32_t durMs);
    void learnCancel() { learnUntilMs = 0; learnDone = false; }
    bool learning(uint32_t nowMs) const { return learnUntilMs && (int32_t)(learnUntilMs - nowMs) > 0; }
    // health
    void health(const PHealth& h, uint32_t nowMs);
    int lostCount() const;
    int bestRssiOf(uint16_t id) const;  // strongest map link RSSI involving the node, 0 none
    // expected tripwire pairs as node ids (0 = empty slot, still has coordinates in slotX/Y)
    int expectedPairs(uint16_t* a, uint16_t* b, int max) const;
    uint16_t occupant(int slot) const;  // 0 if empty
    void touchNode(uint16_t id, uint16_t vbat, uint8_t hops, uint8_t flags, uint32_t nowMs,
                   uint8_t nodeNum = 0, uint32_t joinSeq = 0);

    uint16_t baseId = 0;
    LayoutShape shape = SHAPE_AUTO;
    LayoutShape resolvedShape_ = SHAPE_LINE;
    uint8_t circleN = 6;
    uint8_t nSlots = 0;
    int16_t slotX[kMaxNodes] = {}, slotY[kMaxNodes] = {};
    MapNode nodes[kMaxNodes];
    MapLink links[kMaxLinks];
    ContactEst contact;
    float trailX[kTrailMax] = {}, trailY[kTrailMax] = {};
    int trailN = 0;       // oldest first
    bool layoutDirty = true;

    // Ranging / dimensions (metres internally). RSSI figures are estimates.
    RangeModel range;
    TapeOv tapes[kMaxTapes];
    int nTapes = 0;
    Units units = UNIT_M;
    float layoutBearingDeg = 0;  // layout only, relative to node 1; not a sensing direction
    bool metricReady = false;
    bool metricCalibrated = false;
    float areaM2 = 0, perimM = 0;
    int nSides = 0;
    float sideM[kMaxNodes] = {}, sideUnc[kMaxNodes] = {};
    bool sideTape[kMaxNodes] = {};
    uint16_t sideA[kMaxNodes] = {}, sideB[kMaxNodes] = {};

    TuneRec tunes[kMaxTunes];
    int nTunes = 0;
    uint16_t tunesDropped = 0;  // setTune calls refused because the table was full (shown + logged)
    uint32_t learnUntilMs = 0, learnStartMs = 0;
    bool learnDone = false;   // set by update() when a window ends; the app clears it after saving
    int learnedLinks = 0;

    MapView view = VIEW_BOTH;
    GridCfg grid;
    GridCell cells[kMaxGridCells];
    int nCells = 0;

    // move observer (kept across reset(); a copy for the UI / web should clear it)
    MoveFn moveFn = nullptr;
    void* moveCtx = nullptr;

private:
    struct ContactScratch { float ax, ay, bx, by, w; uint16_t a, b; };
    ContactScratch contactScratch_[kMaxLinks];
    int ensureNode(uint16_t id, uint32_t nowMs);
    int ensureLink(uint16_t a, uint16_t b);
    void applyMetricLayout();
    void updateLostNodes(uint32_t nowMs);
    void updateLinkScores(uint32_t nowMs, bool learn);
    void finishLearning(bool learn);
    int collectContactLinks();
    void estimateContactPosition(int nd, float& x, float& y) const;
    void updateContact(uint32_t nowMs, int nd);
    void updateContactTrend();
    void tickGrid(uint32_t nowMs);
    uint32_t lastActiveMs_ = 0;
    uint32_t lastGridMs_ = 0;
};

}  // namespace perim
}  // namespace csi
