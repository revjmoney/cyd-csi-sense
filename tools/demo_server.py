#!/usr/bin/env python3
# CYD-CSI-SENSE by JMSCNC, Copyright (C) 2026 Rev. J. Money / JMSCNC (jmscnc.com).
# SPDX-License-Identifier: GPL-3.0-or-later; keep this attribution (GPLv3 section 7(b), see NOTICE.md).
"""Serves web/index.html with DEMO (made-up) /api data so the dashboard can be previewed or
screenshotted without a CYD. Usage: python tools/demo_server.py [port] [--contact] [--perim]"""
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
        self.send_response(404)
        self.end_headers()

    def do_POST(self):
        self.send('{"ok":true}')


if __name__ == "__main__":
    nums = [a for a in sys.argv[1:] if a.isdigit()]
    port = int(nums[0]) if nums else 8099
    print("demo dashboard on http://127.0.0.1:%d (DEMO data)" % port)
    http.server.ThreadingHTTPServer(("127.0.0.1", port), H).serve_forever()
