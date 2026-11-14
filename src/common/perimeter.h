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
//     (weighted crossing points / midpoints). That is link geometry, not range or bearing.
// Group key: messages carry a 32-bit group id and a 64-bit SipHash-2-4 tag keyed from the
// group passphrase, so other people's units (or a different group) are ignored. It is
// authentication against casual joining, not encryption, and it does not stop replays.
#pragma once
#include <stddef.h>
#include <stdint.h>

#include "csi_dsp.h"

namespace csi {
namespace perim {

constexpr int kMaxNbr = 12;      // neighbours tracked per unit (CSI links)
constexpr int kMaxNodes = 24;    // nodes on the base map
constexpr int kMaxLinks = 64;    // undirected links on the base map
constexpr int kMaxEntries = 12;  // links per summary (= kMaxNbr)
constexpr uint8_t kTtl = 8;      // max hops a summary travels
constexpr uint16_t kMagicP = 0x4D50;  // "PM"
constexpr uint8_t kPVer = 1;
constexpr int kMapSize = 1000;   // map units, square
constexpr int kTrailMax = 24;

enum PType : uint8_t { PT_BEACON = 1, PT_SUMMARY = 2 };
enum PFlags : uint8_t { PF_BASE = 1, PF_LOWPOWER = 2, PF_NODE_BUILD = 4 };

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
    uint8_t flags, hops;  // hops to the base (0 = base, 0xff = unknown)
    uint16_t vbatMv;      // 0 = not measured
    uint8_t nNbr, hz;
    uint64_t tag;
};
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

// ---- base-station map ----
struct MapNode {
    bool used = false;
    uint16_t id = 0;
    uint32_t lastMs = 0;
    uint16_t vbat = 0;
    uint8_t hops = 0xff, flags = 0;
    int16_t x = 0, y = 0;  // map units 0..kMapSize
    bool placed = false;   // manual placement (else ring layout)
};
struct MapLink {
    bool used = false;
    uint16_t a = 0, b = 0;      // a < b
    float sAB = 0, sBA = 0;     // score measured at b (from a's beacons) / at a
    uint32_t tAB = 0, tBA = 0;
    int8_t rssi = -100;
    float score(uint32_t nowMs) const;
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

class PerimMap {
public:
    void reset(uint16_t baseId);
    void ingest(const PSummaryHead& h, const PEntry* e, uint32_t nowMs);
    void touchNode(uint16_t id, uint16_t vbat, uint8_t hops, uint8_t flags, uint32_t nowMs);
    void place(uint16_t id, int x, int y);
    void unplaceAll();
    void layout();                 // ring layout for nodes without a manual position
    void update(uint32_t nowMs);   // contact estimate + trail, call at ~2 Hz
    int findNode(uint16_t id) const;
    int nodeCount() const;
    int linkCount() const;

    uint16_t baseId = 0;
    MapNode nodes[kMaxNodes];
    MapLink links[kMaxLinks];
    ContactEst contact;
    float trailX[kTrailMax] = {}, trailY[kTrailMax] = {};
    int trailN = 0;       // oldest first
    bool layoutDirty = true;

private:
    int ensureNode(uint16_t id, uint32_t nowMs);
    int ensureLink(uint16_t a, uint16_t b);
    uint32_t lastActiveMs_ = 0;
};

}  // namespace perim
}  // namespace csi
