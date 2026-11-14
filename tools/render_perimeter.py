#!/usr/bin/env python3
# CYD-CSI-SENSE by JMSCNC, Copyright (C) 2026 Rev. J. Money / JMSCNC (jmscnc.com).
# SPDX-License-Identifier: GPL-3.0-or-later; keep this attribution (GPLv3 section 7(b), see NOTICE.md).
"""PERIMETER MODE visuals from the SIMULATED ring (test/host/sim_perimeter.cpp):
  docs/media/sim-perimeter-map.png         map + timeline (matplotlib)
  docs/media/cyd-hud-perimeter-render.png  CYD HUD tab mock-up at the same moment (PIL)
  docs/media/cyd-hud-classic-render.png    CYD HUD tab in ROUTER mode, DEMO values (PIL)
Usage: test/host/build/sim_perimeter > tools/out/sim_perim.log && python tools/render_perimeter.py"""
import math
import os
import sys

import matplotlib
matplotlib.use("Agg")
import matplotlib.pyplot as plt  # noqa: E402
from PIL import Image, ImageDraw  # noqa: E402

sys.path.insert(0, os.path.dirname(__file__))
from csi_tool import brand, style  # noqa: E402
import render_cyd_mock as M  # noqa: E402

HERE = os.path.dirname(__file__)
OUT = os.path.join(HERE, "..", "docs", "media")
LOG = os.path.join(HERE, "out", "sim_perim.log")
AMBER, GREY, RED = "#FFB800", "#8c8c8c", "#ff281e"
style(plt)


def link_col(s):
    return "#464646" if s < .9 else "#a06e00" if s < 1 else "#ff8200" if s < 2 else "#ff5014" if s < 4 else "#ff281e"


def load():
    nodes, T, L, S = [], [], {}, {}
    for line in open(LOG):
        p = line.strip().split(",")
        if p[0] == "N":
            nodes.append(dict(id=int(p[1]), x=float(p[2]), y=float(p[3]), base=p[4] == "1", foreign=p[5] == "1"))
        elif p[0] == "T":
            T.append(dict(t=float(p[1]), wx=float(p[2]), wy=float(p[3]), walking=p[4] == "1", on=p[5] == "1",
                          ex=float(p[6]), ey=float(p[7]), trend=int(p[8]), s=float(p[9]), n=int(p[10])))
        elif p[0] == "L":
            L.setdefault(float(p[1]), []).append((int(p[2]), int(p[3]), float(p[4])))
        elif p[0] == "S":
            S[p[1]] = p[2]
    return nodes, T, L, S


def pick_moment(T, L):
    best = None
    for r in T:
        if r["walking"] and r["on"] and r["t"] in L and (best is None or r["n"] > best["n"]):
            best = r
    return best


def trail_until(T, t):
    pts, start = [], None
    for r in T:
        if r["t"] > t:
            break
        if r["on"]:
            if start is None:
                start = r["t"]
                pts = []
            pts.append((r["ex"], r["ey"]))
        else:
            start = None
    return pts[-24:]


def sim_map(nodes, T, L, S, m):
    fig = plt.figure(figsize=(12.5, 6.2))
    ax = fig.add_axes([0.04, 0.1, 0.46, 0.8])
    ax.set_aspect("equal")
    ax.set_xlim(-26, 26)
    ax.set_ylim(-20, 20)
    by = {n["id"]: n for n in nodes}
    for a, b, s in sorted(L[m["t"]], key=lambda x: x[2]):
        A, B = by[a], by[b]
        ax.plot([A["x"], B["x"]], [A["y"], B["y"]], color=link_col(s), lw=3.2 if s >= 1 else 1.0, zorder=2)
    wx = [r["wx"] for r in T if r["walking"]]
    wy = [r["wy"] for r in T if r["walking"]]
    ax.plot(wx, wy, "--", color="#bebebe", lw=1, zorder=3, label="true walker path")
    est = [(r["ex"], r["ey"]) for r in T if r["on"] and r["walking"]]
    ax.scatter([e[0] for e in est], [e[1] for e in est], s=10, color="#aa140f", zorder=4, label="contact estimate (every 0.5 s)")
    tr = trail_until(T, m["t"])
    if tr:
        ax.plot([p[0] for p in tr], [p[1] for p in tr], color=RED, lw=2, zorder=5)
        ax.add_patch(plt.Rectangle((tr[-1][0] - 1.5, tr[-1][1] - 1.5), 3, 3, fill=False, ec=RED, lw=2, zorder=6))
    ax.plot([m["wx"]], [m["wy"]], "o", color="white", ms=6, zorder=6, label=f"walker at t={m['t']:.0f} s")
    for n in nodes:
        if n["foreign"]:
            ax.plot(n["x"], n["y"], "x", color="#666", ms=9, mew=2, zorder=7)
            ax.text(n["x"], n["y"] - 2.2, "other group\n(ignored)", color="#777", ha="center", va="top", fontsize=8)
        elif n["base"]:
            ax.plot(n["x"], n["y"], "s", color=AMBER, ms=10, zorder=7)
            ax.text(n["x"], n["y"] - 1.6, "CYD base", color=AMBER, ha="center", va="top", fontsize=9)
        else:
            ax.plot(n["x"], n["y"], "o", color="#bebebe", ms=8, zorder=7)
            hops = S.get(f"node_{n['id']}_hops", "?")
            ax.text(n["x"], n["y"] + 1.3, f"{n['id'] & 255:02X}  {hops} hop", color=GREY, ha="center", fontsize=8)
    ax.set_xlabel("metres (SIMULATED geometry)")
    ax.legend(loc="upper left", fontsize=8, facecolor="#111", edgecolor="#333")
    ax.set_title("8-node ring, r = 15 m; links coloured by motion score", color=AMBER, fontsize=11)

    ax2 = fig.add_axes([0.57, 0.52, 0.4, 0.36])
    t = [r["t"] for r in T]
    ax2.plot(t, [r["s"] for r in T], color="#ff8200", lw=1.2, label="max link score")
    ax2.axhline(1, color=GREY, lw=0.8, ls=":")
    on = [r["t"] for r in T if r["on"]]
    for x in on:
        ax2.axvspan(x - .25, x + .25, color=RED, alpha=.18, lw=0)
    ins = [r["t"] for r in T if r["walking"] and math.hypot(r["wx"], r["wy"]) < 15]
    if ins:
        ax2.axvspan(min(ins), max(ins), color="#555", alpha=.25, lw=0, label="walker inside the ring")
    ax2.set_yscale("log")
    ax2.set_ylim(.3, 15)
    ax2.set_xlim(30, 110)
    ax2.set_xlabel("seconds (0-24 s warm-up + calibration not shown)")
    ax2.set_ylabel("score (1 = threshold)")
    ax2.legend(loc="upper right", fontsize=8, facecolor="#111", edgecolor="#333")
    ax2.set_title("red = CONTACT on the base", color=AMBER, fontsize=10)

    hops = " / ".join(f"{v}" for k, v in S.items() if k.startswith("hops_"))
    txt = (f"summaries at base: {S['summaries_at_base']} (1/2/3 hops: {hops})\n"
           f"relayed: {S['relayed_frames']}  foreign rejected: {S['rejected_foreign']}\n"
           f"walker inside ring: CONTACT {S['detected_inside_pct']}% of the time\n"
           f"mean estimate error: {S['mean_error_m']} m\n"
           "gaps = no link line crosses that spot;\n"
           "detection is along links (~1-2 m either side).\n"
           "Synthetic radio + CSI model, not measured.")
    fig.text(0.57, 0.06, txt, color="#cfcfcf", fontsize=9, family="monospace", va="bottom")
    brand(fig, "CYD-CSI-SENSE · PERIMETER · SIMULATED ring + walker (synthetic CSI)")
    fig.savefig(os.path.join(OUT, "sim-perimeter-map.png"), dpi=110)
    plt.close(fig)


# ---------- CYD HUD mock (same layout as ui.cpp drawHud) ----------
HP = [(8, 8, 8), (34, 34, 34), (70, 70, 70), (120, 120, 120), (190, 190, 190), (240, 240, 230), (110, 60, 0), (255, 184, 0),
      (255, 130, 0), (255, 80, 20), (255, 40, 30), (110, 10, 8), (170, 20, 15), (160, 110, 0), (60, 30, 0), (50, 6, 4)]


def lcol(s):
    return HP[2] if s < .9 else HP[13] if s < 1 else HP[8] if s < 2 else HP[9] if s < 4 else HP[10]


def hud(nodes, links, contact, trail, title, mode_line, info, name, label, perimeter=True):
    S = M.S
    im, d = M.canvas()
    tabs = ["HUD", "WAVE", "MOTION", "ZONES", "SETUP"]
    for i, t in enumerate(tabs):
        on = i == 0
        d.rectangle([i * 64 * S, 0, (i * 64 + 63) * S - 1, 24 * S - 1], fill=M.AMBER if on else (28, 28, 28))
        M.text(d, (i * 64 + 32, 12), t, (8, 8, 8) if on else M.AMBER, M.font(M.SANS, 8.5), "mm")
    if contact:
        d.rectangle([0, 24 * S, 320 * S - 1, 40 * S - 1], fill=(255, 50, 40))
        M.text(d, (4, 28), mode_line[0], M.WHITE, M.font(M.MONO, 6.5))
        M.text(d, (316, 28), mode_line[1], M.WHITE, M.font(M.MONO, 6.5), "ra")
    else:
        M.text(d, (4, 28), mode_line[0], (110, 110, 110), M.font(M.MONO, 6.5))
    ox, oy = 0, 40

    def hx(x):
        return ox + 10 + x * 180 / 1000

    def hy(y):
        return oy + 10 + y * 180 / 1000

    def P(x, y):
        return (hx(x) * S, hy(y) * S)
    c = (100, 100)
    for r in (45, 90):
        d.ellipse([(ox + c[0] - r) * S, (oy + c[1] - r) * S, (ox + c[0] + r) * S, (oy + c[1] + r) * S], outline=HP[1], width=1)
    for a, b, s in sorted(links, key=lambda x: x[2]):
        A, B = nodes[a], nodes[b]
        d.line([P(A["mx"], A["my"]), P(B["mx"], B["my"])], fill=lcol(s), width=(3 if s >= 1 else 1) * S // (1 if s >= 1 else 3) or 1)
        if s >= 1:
            n = 8
            for k in range(n):
                u = (k + .35) / n
                x = A["mx"] + u * (B["mx"] - A["mx"])
                y = A["my"] + u * (B["my"] - A["my"])
                px, py = P(x, y)
                d.rectangle([px, py, px + 2 * S - 1, py + 2 * S - 1], fill=HP[5])
    for i in range(1, len(trail)):
        col = HP[11] if i < len(trail) / 3 else HP[12] if i < 2 * len(trail) / 3 else HP[10]
        d.line([P(*trail[i - 1]), P(*trail[i])], fill=col, width=S)
    if contact and len(trail) >= 4:
        (x0, y0), (x1, y1) = trail[-4], trail[-1]
        vx, vy = x1 - x0, y1 - y0
        ln = math.hypot(vx, vy)
        if ln > 1:
            vx, vy = vx / ln, vy / ln
            ax_, ay_ = hx(x1) + vx * 16, hy(y1) + vy * 16
            d.polygon([(ax_ * S, ay_ * S), ((ax_ - vx * 7 + vy * 4) * S, (ay_ - vy * 7 - vx * 4) * S),
                       ((ax_ - vx * 7 - vy * 4) * S, (ay_ - vy * 7 + vx * 4) * S)], fill=HP[10])
    for n in nodes:
        x, y = hx(n["mx"]), hy(n["my"])
        if n["kind"] == 1:
            d.ellipse([(x - 8) * S, (y - 8) * S, (x + 8) * S, (y + 8) * S], outline=HP[6], width=S)
            d.rectangle([(x - 4) * S, (y - 4) * S, (x + 4) * S, (y + 4) * S], fill=HP[7])
        elif n["kind"] == 2:
            d.polygon([(x * S, (y - 5) * S), ((x - 5) * S, (y + 4) * S), ((x + 5) * S, (y + 4) * S)], fill=HP[4])
        else:
            d.ellipse([(x - 6) * S, (y - 6) * S, (x + 6) * S, (y + 6) * S], outline=HP[2], width=S)
            d.ellipse([(x - 3) * S, (y - 3) * S, (x + 3) * S, (y + 3) * S], fill=HP[4])
        M.text(d, (x, y + 7), n["label"], HP[3], M.font(M.MONO, 5.5), "ma")
        if n.get("v"):
            M.text(d, (x, y + 14), f"{n['v'] / 1000:.1f}V", HP[2], M.font(M.MONO, 5), "ma")
    if contact:
        x, y = hx(contact[0]), hy(contact[1])
        d.ellipse([(x - 16) * S, (y - 16) * S, (x + 16) * S, (y + 16) * S], outline=HP[12], width=S)
        b, cc = 11, 5
        for sx in (-1, 1):
            for sy in (-1, 1):
                d.line([((x + sx * b) * S, (y + sy * b) * S), ((x + sx * (b - cc)) * S, (y + sy * b) * S)], fill=HP[10], width=S)
                d.line([((x + sx * b) * S, (y + sy * b) * S), ((x + sx * b) * S, (y + sy * (b - cc)) * S)], fill=HP[10], width=S)
        d.ellipse([(x - 2) * S, (y - 2) * S, (x + 2) * S, (y + 2) * S], fill=HP[10])
        M.text(d, (x, y - b - 3), "CONTACT est.", HP[10], M.font(M.MONO, 5.5), "mb")
    # side panel
    px = 204
    M.text(d, (px, 42), title, M.AMBER, M.font(M.SANS, 9))
    M.text(d, (px, 60), info[0], (140, 140, 140), M.font(M.MONO, 5.6))
    M.text(d, (px, 71), info[1], (255, 130, 0), M.font(M.MONO, 5.6))
    y = 98
    if contact:
        d.rectangle([px * S, y * S, (px + 114) * S, (y + 44) * S], fill=(255, 50, 40))
        M.text(d, (px + 57, y + 3), "CONTACT", M.WHITE, M.font(M.SANS, 9), "ma")
        M.text(d, (px + 57, y + 21), info[2], M.WHITE, M.font(M.MONO, 5.6), "ma")
        M.text(d, (px + 57, y + 32), info[3], M.WHITE, M.font(M.MONO, 5.6), "ma")
    M.text(d, (px, y + 50), "link lines only:", (140, 140, 140), M.font(M.MONO, 5.6))
    M.text(d, (px, y + 60), "no range/bearing", (140, 140, 140), M.font(M.MONO, 5.6))
    if perimeter:
        M.text(d, (px, y + 72), info[4], (140, 140, 140), M.font(M.MONO, 5.6))
        for (bx, bw, lb, col) in ((px, 56, "PLACE", M.AMBER), (px + 60, 54, "RING", (140, 140, 140))):
            d.rounded_rectangle([bx * S, 184 * S, (bx + bw) * S, 208 * S], radius=4 * S, fill=(28, 28, 28), outline=col, width=S)
            M.text(d, (bx + bw / 2, 196), lb, col, M.font(M.SANS, 7.5), "mm")
    d.rounded_rectangle([px * S, 212 * S, (px + 114) * S, 236 * S], radius=4 * S, fill=(28, 28, 28), outline=M.AMBER, width=S)
    M.text(d, (px + 57, 224), "REBASELINE", M.AMBER, M.font(M.SANS, 7.5), "mm")
    M.frame(im, label, name)


def perimeter_hud(nodes, T, L, m):
    tomap = lambda x, y: ((x + 20) * 25, (20 - y) * 25)  # noqa: E731  (same as the simulator's hand placement)
    ns, idx = [], {}
    for n in nodes:
        if n["foreign"]:
            continue
        mx, my = tomap(n["x"], n["y"])
        idx[n["id"]] = len(ns)
        ns.append(dict(mx=mx, my=my, kind=1 if n["base"] else 0, label=f"{n['id'] & 255:02X}",
                       v=0 if n["base"] else 3950 - 20 * len(ns)))
    links = [(idx[a], idx[b], s) for a, b, s in L[m["t"]] if a in idx and b in idx]
    tr = [tomap(x, y) for x, y in trail_until(T, m["t"])]
    hot = sum(1 for _, _, s in links if s > 1)
    trend = {1: "est. -> BASE", -1: "est. AWAY", 0: "est. on links"}[m["trend"]]
    hud(ns, links, tomap(m["ex"], m["ey"]), tr, "PERIMETER", ("CONTACT  est. on link map", f"{hot} links  x{m['s']:.1f}"),
        [f"units {len(ns)}/{len(ns)} links {len(links)}", f"hot links {hot}", trend, f"x{m['s']:.1f} thr", "id 4011 (sim ids)"],
        "cyd-hud-perimeter-render.png",
        f"CYD-CSI-SENSE · HUD tab, PERIMETER · RENDER of the SIMULATED ring at t={m['t']:.0f} s, not a photo")


def classic_hud():
    ns = [dict(mx=500, my=130, kind=2, label="AP"), dict(mx=170, my=820, kind=1, label="CYD"), dict(mx=830, my=820, kind=0, label="HLP")]
    links = [(0, 1, 0.6), (0, 2, 1.6), (2, 1, 2.6)]
    tr = [(640, 640), (650, 660), (660, 690), (665, 720), (660, 745), (650, 760)]
    hud(ns, links, tr[-1], tr, "ROUTER", ("CONTACT  sig CLOSING ^", "HLP>CYD x2.6"),
        ["units 3/3 links 3", "hot links 2", "sig CLOSING", "x2.6 thr", ""], "cyd-hud-classic-render.png",
        "CYD-CSI-SENSE · HUD tab, ROUTER mode · layout RENDER with DEMO values, not a photo", perimeter=False)


if __name__ == "__main__":
    os.makedirs(OUT, exist_ok=True)
    nodes, T, L, S = load()
    m = pick_moment(T, L)
    sim_map(nodes, T, L, S, m)
    perimeter_hud(nodes, T, L, m)
    classic_hud()
    print(f"moment t={m['t']} s; wrote sim-perimeter-map.png, cyd-hud-perimeter-render.png, cyd-hud-classic-render.png")
