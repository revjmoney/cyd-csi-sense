#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-3.0-or-later
# CYD-CSI-SENSE by JMSCNC, Copyright (C) 2026 Rev. J. Money / JMSCNC (jmscnc.com).
# 1-bit node/retro frames follow LFD3K-SM + Axis Micro BBS CRT look (same author).
"""Layout RENDERS (not photos) of the perimeter shape maps, the 1-bit node screens,
the node-display switch, and the master's color vs retro themes."""
import math
import os
import sys

from PIL import Image, ImageDraw, ImageFont

sys.path.insert(0, os.path.dirname(__file__))
import render_cyd_mock as M
import render_perimeter as P

OUT = os.path.join(os.path.dirname(__file__), "..", "docs", "media")
C, R = 500.0, 400.0
PI = math.pi
AMBER, DIM, BLK, RED = (255, 140, 0), (110, 70, 0), (0, 0, 0), (255, 32, 32)


def slot_xy(shape, n, slot):
    if shape == "square":
        ang = -0.75 * PI + 0.5 * PI * slot
    elif shape == "octagon":
        ang = -0.5 * PI + 0.125 * PI + (2 * PI * slot / 8.0)
    else:
        ang = -0.5 * PI + 2 * PI * slot / float(n)
    return C + R * math.cos(ang), C + R * math.sin(ang)


def expected(shape, n):
    pairs = [(i, (i + 1) % n) for i in range(n)]
    if shape == "square":
        pairs += [(0, 2), (1, 3)]
    elif shape == "octagon":
        pairs += [(i, i + 4) for i in range(4)]
        pairs += [(i, (i + 2) % 8) for i in range(8)]
    elif shape == "circle" and n % 2 == 0:
        pairs += [(i, i + n // 2) for i in range(n // 2)]
        if n >= 5:
            pairs += [(i, (i + 2) % n) for i in range(n)]
    # unique
    u = []
    for a, b in pairs:
        if a > b:
            a, b = b, a
        if (a, b) not in u:
            u.append((a, b))
    return u


def shape_hud(shape, n, hot, name, wait=None):
    xy = [slot_xy(shape, n, i) for i in range(n)]
    nodes = [dict(mx=500, my=500, kind=1, label="CYD", v=0)]
    for i, (x, y) in enumerate(xy):
        nodes.append(dict(mx=x, my=y, kind=0, label=f"{i + 1}", v=3900 - 20 * i))
    links = []
    for a, b in expected(shape, n):
        s = 2.4 if (a, b) in hot or (b, a) in hot else 0.4
        links.append((a + 1, b + 1, s))  # +1 because index 0 is the base
    trail = [(520, 480), (540, 500), (560, 530), (570, 560)] if hot else []
    contact = (570, 560) if hot else None
    info = [
        f"units {n}/{n} links {len(links)}" if not wait else f"waiting {wait}",
        f"hot links {sum(1 for *_, s in links if s > 1)}",
        "est. on links" if hot else "CLEAR",
        f"{shape}",
        "auto pos. approx.",
    ]
    title = "PERIMETER"
    banner = ("CONTACT  est. on link map", f"{len(hot)} links  x2.4") if hot else None
    # reuse hud(); it expects mode_line as contact tuple or we pass None via contact flags
    # P.hud(nodes, links, contact, trail, title, mode_line, info, name, label, perimeter=True)
    mode_line = banner if banner else (f"PERIMETER ch1  {shape}",)
    P.hud(nodes, links, contact, trail, title, mode_line, info, name,
          f"CYD-CSI-SENSE · HUD tab, PERIMETER {shape} · layout RENDER, not a photo"
          + (" · waiting for nodes" if wait else "")
          + ". Auto-arrange positions are approximate.",
          perimeter=True)


def setup_perim():
    im, d = M.canvas()
    M.tabs(d, 4)
    M.status(d, "PERIMETER ch1 MASTER n1", "EMPTY", M.DIM)
    y = 46
    for k, (lab, val) in enumerate([("MODE", "PERIMETER"), ("CHANNEL", "1"),
                                    ("SHAPE", "SQUARE"), ("THEME", "COLOR")]):
        yy = y + 28 * k
        M.text(d, (6, yy + 12), lab, M.DIM, M.font(M.SANS, 8), "lm")
        M.button(d, 84, yy, 30, 24, "<")
        M.text(d, (170, yy + 12), val, M.TEXT, M.font(M.SANS, 8.5), "mm")
        M.button(d, 226, yy, 30, 24, ">")
    M.button(d, 4, y + 112, 100, 24, "SCREENS ON", M.ORANGE, True)
    M.button(d, 110, y + 112, 64, 24, "SLOTS")
    M.button(d, 262, y, 54, 52, "APPLY")
    M.button(d, 262, y + 56, 54, 52, "ABOUT")
    M.button(d, 4, y + 144, 100, 26, "REBASELINE")
    M.button(d, 110, y + 144, 94, 26, "CSV feat")
    M.text(d, (212, y + 150), "web: cyd-csi.local", M.DIM, M.font(M.MONO, 6))
    M.text(d, (212, y + 162), "theme + node screens", M.DIM, M.font(M.MONO, 6))
    M.frame(im, "CYD-CSI-SENSE · SETUP, PERIMETER · layout RENDER with DEMO values, not a photo. "
            "Shape, colour/retro theme and node-screen switch.",
            "cyd-setup-perim-render.png")


def _font(sz):
    try:
        return ImageFont.truetype(M.MONO, sz)
    except OSError:
        return ImageFont.load_default()


def node_frame(trip=False, t=0, num=3, nbrs=4, phase=0):
    """160x120 1-bit look, scaled 2x with scanlines, amber phosphor."""
    im = Image.new("RGB", (160, 120), BLK)
    d = ImageDraw.Draw(im)
    f, f2 = _font(10), _font(16)
    d.text((2, 2), "JMSCNC", fill=AMBER, font=f)
    d.line([(0, 11), (159, 11)], fill=AMBER)
    d.text((2, 14), f"NODE {num}", fill=AMBER, font=f2)
    d.text((2, 32), "FOLLOWER", fill=AMBER, font=f)
    d.text((90, 32), "id 0A12", fill=DIM, font=f)
    if trip:
        blink = (t // 200) & 1
        word = ["TRIPPED", "INTRUDER", "ALERT!!!"][(t // 400) % 3]
        if blink:
            d.rectangle([8, 44, 152, 72], fill=AMBER)
            d.text((80, 50), word, fill=BLK, font=f2, anchor="mt")
        else:
            d.rectangle([8, 44, 152, 72], outline=AMBER)
            d.text((80, 50), word, fill=AMBER, font=f2, anchor="mt")
    else:
        d.text((2, 46), f"NBRS {nbrs}", fill=AMBER, font=f)
        d.text((70, 46), "LINKS 4", fill=AMBER, font=f)
        d.text((120, 46), "QUIET", fill=DIM, font=f)
        d.text((2, 58), "SIG", fill=AMBER, font=f)
        for i in range(6):
            bh = 3 + i * 2
            x, y = 28 + i * 8, 68 - bh
            if i < 4:
                d.rectangle([x, y, x + 5, y + bh], fill=AMBER)
            else:
                d.rectangle([x, y, x + 5, y + bh], outline=DIM)
        d.rectangle([80, 60, 150, 68], outline=AMBER)
        d.rectangle([81, 61, 81 + 40, 67], fill=AMBER)
    d.text((2, 96), "UP 00:12:44", fill=AMBER, font=f)
    if (t // 400) & 1:
        d.point((78, 102), fill=AMBER)
    # mascot
    mx = 4 + (t // 40) % 144
    my = 110
    bob = 1 if (t // 180) % 2 else 0
    d.point((mx + 3, my - 2 + bob), fill=AMBER)
    d.rectangle([mx + 1, my, mx + 5, my + 2], fill=AMBER)
    d.point((mx + 1, my + 3), fill=AMBER)
    d.point((mx + 5, my + 3), fill=AMBER)
    d.text((110, 112), "CSI-SENSE", fill=DIM, font=f)
    # scale 2x + scanlines
    out = im.resize((320, 240), Image.Resampling.NEAREST)
    px = out.load()
    for y in range(240):
        if (y // 2 + phase) & 1:
            for x in range(320):
                r, g, b = px[x, y]
                px[x, y] = (r // 2, g // 2, b // 2)
    return out


def framed(im, label, name):
    M.frame(im, label, name)


def gif(frames, name, dur=80):
    path = os.path.join(OUT, name)
    frames[0].save(path, save_all=True, append_images=frames[1:], duration=dur, loop=0)
    print("wrote", name, "frames", len(frames))


def retro_hud():
    # 160x120 1-bit style master HUD, scaled like the node screen
    im = Image.new("RGB", (160, 120), BLK)
    d = ImageDraw.Draw(im)
    f = _font(10)
    d.rectangle([0, 0, 159, 119], outline=AMBER)
    d.text((2, 2), "JMSCNC  PERIMETER", fill=AMBER, font=f)
    d.text((2, 12), "square", fill=AMBER, font=f)
    d.text((70, 12), "auto pos. approx.", fill=DIM, font=f)
    def X(u): return 4 + int(u * 100 / 1000)
    def Y(u): return 22 + int(u * 90 / 1000)
    pts = [(500, 500)] + [slot_xy("square", 4, i) for i in range(4)]
    for a, b in [(1, 2), (2, 3), (3, 4), (4, 1), (1, 3), (2, 4)]:
        d.line([(X(pts[a][0]), Y(pts[a][1])), (X(pts[b][0]), Y(pts[b][1]))], fill=AMBER)
    for i, (x, y) in enumerate(pts):
        if i == 0:
            d.rectangle([X(x) - 2, Y(y) - 2, X(x) + 2, Y(y) + 2], fill=AMBER)
        else:
            d.rectangle([X(x) - 1, Y(y) - 1, X(x) + 1, Y(y) + 1], fill=AMBER)
    # contact
    d.rectangle([X(500) - 6, Y(500) - 6, X(500) + 6, Y(500) + 6], outline=AMBER)
    d.text((X(500) - 16, Y(500) - 14), "LOCK", fill=AMBER, font=f)
    d.text((4, 112), "n1 MASTER", fill=DIM, font=f)
    out = im.resize((320, 240), Image.Resampling.NEAREST)
    px = out.load()
    for y in range(240):
        if (y // 2) & 1:
            for x in range(320):
                r, g, b = px[x, y]
                px[x, y] = (r // 2, g // 2, b // 2)
    M.frame(out, "CYD-CSI-SENSE · HUD tab, PERIMETER, RETRO 1-bit theme · layout RENDER, not a photo. "
            "Phosphor + scanlines, adapted from LFD3K-SM / Axis BBS look.",
            "cyd-hud-retro-render.png")


def strip(frames, name, label):
    w, h = frames[0].size
    n = len(frames)
    im = Image.new("RGB", (w * n + 20 * (n + 1), h + 70), (0, 0, 0))
    for i, fr in enumerate(frames):
        im.paste(fr, (20 + i * (w + 20), 20))
    d = ImageDraw.Draw(im)
    d.text((20, h + 32), label, fill=DIM, font=_font(14))
    d.text((im.width - 20, h + 31), "JMSCNC", fill=AMBER, font=_font(16), anchor="ra")
    im.save(os.path.join(OUT, name))
    print("wrote", name)


if __name__ == "__main__":
    os.makedirs(OUT, exist_ok=True)
    shape_hud("triangle", 3, {(0, 1)}, "cyd-hud-triangle-render.png")
    shape_hud("square", 4, {(0, 2)}, "cyd-hud-square-render.png")
    shape_hud("circle", 6, {(1, 2), (2, 3)}, "cyd-hud-circle-render.png")
    shape_hud("octagon", 8, {(0, 4)}, "cyd-hud-octagon-render.png")
    # partial
    # already have 4 full shapes
    setup_perim()
    retro_hud()
    idle = [node_frame(False, t=i * 80, phase=i % 2) for i in range(16)]
    alert = [node_frame(True, t=i * 80, phase=i % 2) for i in range(16)]
    framed(idle[2], "CYD-CSI-SENSE · perimeter CYD node screen, idle · layout RENDER, not a photo. "
           "1-bit phosphor look; always moving (scanlines, mascot, cursor).",
           "cyd-node-idle-render.png")
    framed(alert[3], "CYD-CSI-SENSE · perimeter CYD node screen, tripped / ALERT · layout RENDER, not a photo. "
           "TRIPPED / INTRUDER / ALERT!!! cycle; animated transitions.",
           "cyd-node-alert-render.png")
    gif(idle, "cyd-node-idle-render.gif", 80)
    gif(alert, "cyd-node-alert-render.gif", 80)
    strip(idle[0:6], "cyd-node-idle-strip-render.png",
          "CYD-CSI-SENSE · node screen idle frames · layout RENDER, not a photo")
    strip(alert[0:6], "cyd-node-alert-strip-render.png",
          "CYD-CSI-SENSE · node screen ALERT frames · layout RENDER, not a photo")
    print("done")
