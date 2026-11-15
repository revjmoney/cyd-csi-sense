#!/usr/bin/env python3
# CYD-CSI-SENSE by JMSCNC, Copyright (C) 2026 Rev. J. Money / JMSCNC (jmscnc.com).
# SPDX-License-Identifier: GPL-3.0-or-later; keep this attribution (GPLv3 section 7(b), see NOTICE.md).
"""Serves web/index.html with DEMO (made-up) /api data so the dashboard can be previewed or
screenshotted without a CYD. Usage: python tools/demo_server.py [port] [--contact] [--perim] [--field]
--field adds DEMO answers for the field-test API (arm, health, tuning, wizard, events, replay)."""
import http.server
import json
import math
import os
import sys
import time

ROOT = os.path.join(os.path.dirname(__file__), "..", "web")


def demo_perim():
    """--perim: the SIMULATED ring from tools/out/sim_perim.log at t=78 s (run test/host/build/sim_perimeter)."""
    log = os.path.join(os.path.dirname(__file__), "out", "sim_perim.log")
    if "--perim" not in sys.argv or not os.path.exists(log):
        return {"on": False}
    tm = lambda x, y: (int((x + 20) * 25), int((20 - y) * 25))  # noqa: E731
    nodes, links, trail, c, base = [], [], [], None, 0
    for line in open(log):
        p = line.strip().split(",")
        if p[0] == "N" and p[5] == "0":
            x, y = tm(float(p[2]), float(p[3]))
            if p[4] == "1":
                base = int(p[1])
            nodes.append({"id": int(p[1]), "x": x, "y": y, "v": 0 if p[4] == "1" else 3900, "h": 1, "age": 0})
        elif p[0] == "L" and float(p[1]) == 78.0:
            links.append([int(p[2]), int(p[3]), float(p[4])])
        elif p[0] == "T" and 66 < float(p[1]) <= 78 and p[5] == "1":
            trail.append(list(tm(float(p[6]), float(p[7]))))
            c = {"on": True, "x": trail[-1][0], "y": trail[-1][1], "t": int(p[8]), "s": float(p[9])}
    return {"on": True, "base": base, "nodes": nodes, "links": links, "c": c or {"on": False}, "trail": trail}


def demo_field(path):
    """DEMO (made-up) field-test answers; every number is invented for the preview."""
    if path.startswith("/api/field"):
        return {"mode": "ARMED", "manual": "ARMED", "override": 1, "schedMatch": -1, "schedOn": 1, "walk": 0, "test": 0,
                "invert": 0, "learning": 0, "learnLeft": 0, "learned": 9, "alarm": 0, "alarmAge": 0, "lostN": 1,
                "last": {"kind": "INTRUDER", "a": 0x3C22, "b": 0xE412, "na": 2, "nb": 5, "s": 2.4, "age": 37},
                "time": {"valid": 1, "epoch": 1794710530, "tz": -300, "src": "browser", "local": "2026-11-14 21:42:10"},
                "events": 31, "out": {"pin": 22, "kind": "buzzer", "low": 0, "mask": 2047, "err": ""},
                "sched": [{"used": 1, "days": 62, "start": 1320, "end": 360, "mode": "ARMED"},
                          {"used": 1, "days": 65, "start": 0, "end": 0, "mode": "QUIET"},
                          {"used": 0, "days": 127, "start": 0, "end": 0, "mode": "ARMED"},
                          {"used": 0, "days": 127, "start": 0, "end": 0, "mode": "ARMED"}],
                "wiz": {"step": "WALK TO B", "i": 1, "n": 6, "a": 0x3C22, "b": 0x77B1, "na": 2, "nb": 3, "peak": 2.71,
                        "tripped": 1, "samples": 0, "rssi": 0, "suggest": 6.4, "tape": 0, "msg": ""},
                "fit": {"valid": 1, "samples": 3, "rssi0": -41.8, "n": 2.6, "rms": 2.1}, "master": 1}
    if path.startswith("/api/health"):
        rows = [(0xA1F0, 1, 1, None, None, 0, 8049, "master", -1, "off"), (0x3C22, 2, 0, 4.02, -58, 0.4, 8041, "ok", 22, "buzzer"),
                (0x77B1, 3, 0, 3.71, -63, 0.8, 8035, "ok", -1, "off"), (0x0D9E, 4, 0, None, -71, 4.1, 3760, "stale", 25, "relay"),
                (0xE412, 5, 0, 3.88, -60, 0.2, 8030, "ok", -1, "off"), (0x5B07, 6, 0, 3.42, -74, 41.0, 2832, "LOST", -1, "off")]
        return {"lostAfter": 12, "nodes": [{"id": r[0], "num": r[1], "self": r[2], "v": r[3], "rssi": r[4], "age": r[5], "up": r[6],
                                            "st": r[7], "hops": 1, "nbr": 3, "outPin": r[8], "outKind": r[9]} for r in rows]}
    if path.startswith("/api/tune"):
        ids = {1: 0xA1F0, 2: 0x3C22, 3: 0x77B1, 4: 0x0D9E, 5: 0xE412, 6: 0x5B07}
        L = [(1, 2, .4, 1, 1.3, 1500), (2, 3, .9, 1, 1.0, 1500), (3, 4, .5, 1.5, 1.6, 1500), (4, 5, .3, 1, 1.2, 1500),
             (5, 6, .2, 1, 1.0, 0), (2, 5, 1.6, 1, 1.4, 1500)]
        return {"learning": 0, "learnLeft": 0, "links": [{"a": ids[a], "b": ids[b], "na": a, "nb": b, "raw": r, "eff": r * s / t,
                                                          "sens": s, "thr": t, "clear": c, "trip": int(r * s / t > 1), "rssi": -60}
                                                         for a, b, r, s, t, c in L]}
    if path.startswith("/api/events"):
        ev = [("2026-11-14 21:41:33", "TRIP", 2, 5, 2.4, "ARMED"), ("2026-11-14 21:41:20", "NODE_LOST", 6, 0, 0, "ARMED"),
              ("2026-11-14 21:40:02", "ARMED", 0, 0, 0, "ARMED"), ("2026-11-14 21:37:44", "WALK", 3, 4, 1.62, "DISARMED"),
              ("2026-11-14 21:37:31", "WALK", 2, 3, 2.71, "DISARMED"), ("2026-11-14 21:35:10", "LEARN", 0, 0, 0, "DISARMED"),
              ("2026-11-14 21:33:58", "CAL", 2, 3, 0, "DISARMED"), ("+412.0s up", "NODE_BACK", 4, 0, 0, "DISARMED")]
        return {"events": [{"t": t, "wall": 1, "up": 0, "type": ty, "mode": m, "a": a, "b": b, "na": a, "nb": b, "s": st}
                           for t, ty, a, b, st, m in ev]}
    if path.startswith("/api/replay"):
        nodes = [[i + 1, int(500 + 420 * math.cos(i * math.pi / 3)), int(500 + 420 * math.sin(i * math.pi / 3)), i + 1] for i in range(6)]
        cells = [[a, b] for b in range(6) for a in range(6)]
        frames = []
        for f in range(24):
            px, py = 150 + f * 30, 300 + f * 18
            v = []
            for a, b in cells:
                cx, cy = 80 + (a + .5) * 140, 80 + (b + .5) * 140
                v.append(int(max(0, 255 - math.hypot(cx - px, cy - py) * 1.3)) if f >= 6 else 0)
            frames.append({"dt": (f - 8) * 500, "a": 5 if f >= 8 else 0, "b": 2 if f >= 8 else 0, "v": v})
        return {"n": 24, "t": "2026-11-14 21:41:33", "a": 2, "b": 5, "evUp": 0, "grid": "square", "gdiv": 6, "wedges": 8, "rings": 2,
                "gbox": [80, 80, 920, 920, 500, 500], "cells": cells, "nodes": nodes,
                "links": [[i + 1, (i + 1) % 6 + 1] for i in range(6)] + [[1, 4], [2, 5], [3, 6]], "frames": frames}
    return None


class H(http.server.BaseHTTPRequestHandler):
    def log_message(self, *a):
        pass

    def send(self, body, ctype="application/json"):
        b = body.encode() if isinstance(body, str) else body
        self.send_response(200)
        self.send_header("Content-Type", ctype)
        self.send_header("Content-Length", str(len(b)))
        self.end_headers()
        self.wfile.write(b)

    def do_GET(self):
        t = time.time()
        if self.path == "/":
            return self.send(open(os.path.join(ROOT, "index.html"), "rb").read(), "text/html")
        if self.path == "/field-preview":  # only the field-test cards (for the README screenshot)
            h = open(os.path.join(ROOT, "index.html"), "rb").read()
            return self.send(h.replace(b"</style>", b"main>section:not(.fx){display:none!important}</style>"), "text/html")
        if self.path.startswith("/api/state"):
            hist = [int(20 + 10 * math.sin(i / 6) + (45 if 60 < i < 85 else 0)) for i in range(120)]
            return self.send(json.dumps({
                "state": "STILL", "level": 22, "calib": 100, "bpm": 15.8, "zone": 0, "zconf": 0.86,
                "drift": False, "moved": False, "contact": "--contact" in sys.argv, "trend": 1, "strength": 2.4, "clink": 2, "mode": "ROUTER", "channel": 6, "helper": True,
                "links": [{"name": "AP>CYD", "fresh": True, "rate": 96, "rssi": -48, "ratio": 0.42, "dev": 1.6},
                          {"name": "AP>HLP", "fresh": True, "rate": 98, "rssi": -55, "ratio": 0.35, "dev": 1.2},
                          {"name": "HLP>CYD", "fresh": True, "rate": 100, "rssi": -41, "ratio": 0.51, "dev": 2.1}],
                "zones": [{"n": "COUCH", "x": 220, "y": 640, "s": 20}, {"n": "DESK", "x": 780, "y": 260, "s": 20},
                          {"n": "DOOR", "x": 900, "y": 880, "s": 20}],
                "hist": hist}))
        if self.path.startswith("/api/wave"):
            burst = 0.35 if (t % 8) < 3 else 0.0  # a 3 s "someone moves" burst every 8 s
            a = [1 + 0.25 * math.sin(i * 0.3) + 0.01 * math.sin(t * 9 + i) + burst * math.exp(-((i - 30) / 8) ** 2) * math.sin(t * 7 + i)
                 for i in range(52)]
            return self.send(json.dumps({"a": a}))
        if self.path.startswith("/api/perim"):
            return self.send(json.dumps(demo_perim()))
        if "--field" in sys.argv:
            if self.path.startswith("/api/events.csv"):
                return self.send("epoch,local_time,uptime_s,type,mode,link,node_a,node_b,strength\n", "text/csv")
            r = demo_field(self.path)
            if r is not None:
                return self.send(json.dumps(r))
        self.send_response(404)
        self.end_headers()

    def do_POST(self):
        self.send('{"ok":true}')


if __name__ == "__main__":
    nums = [a for a in sys.argv[1:] if a.isdigit()]
    port = int(nums[0]) if nums else 8099
    print("demo dashboard on http://127.0.0.1:%d (DEMO data)" % port)
    http.server.ThreadingHTTPServer(("127.0.0.1", port), H).serve_forever()
