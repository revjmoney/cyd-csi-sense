#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-3.0-or-later
# CYD-CSI-SENSE by JMSCNC, Copyright (C) 2026 Rev. J. Money / JMSCNC (jmscnc.com).
# 1-bit frames follow LFD3K-SM + Axis Micro BBS CRT look (same author).
"""Layout RENDERS (not photos) of the Auto-shape master map with dimensions,
a node distance screen, Auto-shape morph, and square / pie grid modes."""
import math
import os
import sys

from PIL import Image, ImageDraw, ImageFont

sys.path.insert(0, os.path.dirname(__file__))
import render_cyd_mock as M

OUT = os.path.join(os.path.dirname(__file__), "..", "docs", "media")
PI = math.pi
AMBER, DIM, BLK, RED = (255, 140, 0), (110, 70, 0), (0, 0, 0), (255, 32, 32)
OCC, MOVE1, MOVE2, IDLE = (154, 84, 0), (255, 90, 16), (255, 140, 0), (40, 40, 40)
MONO = M.MONO


def font(sz):
    try:
        return ImageFont.truetype(MONO, sz)
    except OSError:
        return ImageFont.load_default()


def auto_shape(n):
    return {2: "line", 3: "triangle", 4: "square", 5: "pentagon",
            6: "hexagon", 7: "heptagon", 8: "octagon"}.get(n, "circle")


def slot_xy(shape, n, slot, c=500.0, r=400.0):
    if shape == "line" or n == 2:
        return (c + (-r if slot == 0 else r), c)
    if shape == "square":
        ang = -0.75 * PI + 0.5 * PI * slot
    elif shape == "octagon":
        ang = -0.5 * PI + 0.125 * PI + (2 * PI * slot / 8.0)
    else:
        ang = -0.5 * PI + 2 * PI * slot / float(n)
    return c + r * math.cos(ang), c + r * math.sin(ang)


def complete(n):
    return [(i, j) for i in range(n) for j in range(i + 1, n)]


def hx(v, x0=10, w=180):
    return x0 + v * w / 1000.0


def caption(im, label):
    out = Image.new("RGB", (im.width + 40, im.height + 70), (0, 0, 0))
    out.paste(im, (20, 20))
    d = ImageDraw.Draw(out)
    d.rectangle([19, 19, 20 + im.width, 20 + im.height], outline=(60, 40, 10))
    d.text((20, im.height + 32), label, fill=DIM, font=font(14))
    d.text((out.width - 20, im.height + 31), "JMSCNC", fill=AMBER, font=font(16), anchor="ra")
    return out


def draw_hud_base(title="PERIMETER", status="CLEAR", contact=None):
    im, d = M.canvas()
    M.tabs(d, 0)
    if contact:
        M.status(d, "n1 MASTER  id 00A1  group DEMO", contact=contact)
    else:
        rcol = M.RED if status == "CONTACT" else (M.ORANGE if status in ("MOVEMENT", "OCCUPIED") else M.TEXT)
        M.status(d, "n1 MASTER  id 00A1  group DEMO", status, rcol)
    # map area
    M.rect(d, 0, 40, 200, 240, fill=BLK, outline=(30, 30, 30))
    return im, d


def map_xy(mx, my):
    # map 0..1000 into HUD 10,50 .. 190,230 (200x200 at 0,40 plus 10 pad)
    return 10 + mx * 180 / 1000.0, 50 + my * 180 / 1000.0


def draw_nodes_links(d, xy, links, hot=(), scores=None):
    for a, b in links:
        s = 3.0 if (a, b) in hot or (b, a) in hot else (scores or {}).get((a, b), 0.4)
        col = M.ramp(s)
        x0, y0 = map_xy(*xy[a])
        x1, y1 = map_xy(*xy[b])
        w = 3 if s >= 1 else 1
        d.line([x0 * M.S, y0 * M.S, x1 * M.S, y1 * M.S], fill=col, width=w * M.S)
    for i, (x, y) in enumerate(xy):
        px, py = map_xy(x, y)
        r = 5 if i == 0 else 4
        col = AMBER if i == 0 else (200, 200, 200)
        if i == 0:
            M.rect(d, px - r, py - r, px + r, py + r, fill=col)
        else:
            d.ellipse([ (px - r) * M.S, (py - r) * M.S, (px + r) * M.S, (py + r) * M.S], fill=col)
        M.text(d, (px, py + 8), f"n{i+1}", (140, 140, 140), M.font(M.MONO, 5.5), "mt")


def panel_dims(d, shape, n_units, n_links, n_hot=0, status="CLEAR",
               area=None, peri=None, view="both", cal=False, strength=2.4):
    M.text(d, (204, 42), "PERIMETER", AMBER, M.font(M.SANS, 9))
    M.text(d, (204, 58), f"units {n_units}/{n_units} links {n_links}", DIM, M.font(M.MONO, 5.5))
    hot_col = (255, 140, 0) if n_hot else DIM
    M.text(d, (204, 70), f"hot links {n_hot}", hot_col, M.font(M.MONO, 5.5))
    if status == "CONTACT":
        M.rect(d, 204, 88, 316, 132, fill=RED)
        M.text(d, (260, 96), "CONTACT", (240, 240, 240), M.font(M.SANS, 10), "mm")
        M.text(d, (260, 112), "est. on links", (240, 240, 240), M.font(M.MONO, 5), "mm")
        M.text(d, (260, 122), f"LOCK x{strength:.1f}", (240, 240, 240), M.font(M.MONO, 5), "mm")
    elif status == "MOVEMENT":
        M.rect(d, 204, 88, 316, 132, fill=AMBER)
        M.text(d, (260, 100), "MOVEMENT", BLK, M.font(M.SANS, 10), "mm")
        M.text(d, (260, 118), "grid cells lit", BLK, M.font(M.MONO, 5), "mm")
    elif status == "OCCUPIED":
        M.rect(d, 204, 88, 316, 132, fill=(154, 84, 0))
        M.text(d, (260, 100), "OCCUPIED", (240, 240, 240), M.font(M.SANS, 10), "mm")
        M.text(d, (260, 118), "low motion est.", (240, 240, 240), M.font(M.MONO, 5), "mm")
    else:
        M.rect(d, 204, 88, 316, 132, outline=DIM)
        M.text(d, (260, 100), "CLEAR", DIM, M.font(M.SANS, 10), "mm")
    if area and peri:
        M.text(d, (204, 138), f"{area}  {peri}", (200, 200, 200), M.font(M.MONO, 5.5))
        M.text(d, (204, 148), "est. +/- (RSSI/tape)" if cal else "uncal. est. +/-", DIM, M.font(M.MONO, 5))
    else:
        M.text(d, (204, 138), "range uncal. est.", DIM, M.font(M.MONO, 5.5))
        M.text(d, (204, 148), "CAL at a known dist", DIM, M.font(M.MONO, 5))
    M.text(d, (204, 158), f"{shape}  {view}", DIM, M.font(M.MONO, 5.5))
    M.text(d, (204, 168), "grid approx./density", DIM, M.font(M.MONO, 5))
    M.text(d, (204, 178), "brg rel n1, not sense", DIM, M.font(M.MONO, 5))
    M.button(d, 204, 190, 54, 20, "M")
    M.button(d, 262, 190, 54, 20, "VIEW")
    M.button(d, 204, 212, 112, 24, "REBASELINE")


def side_label(d, x, y, text, fill=AMBER, size=6):
    """Amber label with a 1 px black halo so it stays readable on links and cells."""
    f = M.font(M.MONO, size)
    px, py = x * M.S, y * M.S
    for dx, dy in ((-1, 0), (1, 0), (0, -1), (0, 1), (-1, -1), (1, 1), (-1, 1), (1, -1)):
        d.text((px + dx, py + dy), text, fill=(0, 0, 0), font=f, anchor="mm")
    d.text((px, py), text, fill=fill, font=f, anchor="mm")


def render_dims():
    n, shape = 4, "square"
    xy = [slot_xy(shape, n, i) for i in range(n)]
    links = complete(n)
    hot = [(0, 2)]
    im, d = draw_hud_base(status="CONTACT", contact=("CONTACT  est. on link map", "1 link  x2.4"))
    draw_nodes_links(d, xy, links, hot=hot)
    # side labels (est.) — amber + halo, not the dim caption colour
    for a, b, lab in [(0, 1, "4.0 m est."), (1, 2, "4.0 m est."), (2, 3, "4.1 m est."), (3, 0, "3.9 m est.")]:
        x0, y0 = map_xy(*xy[a])
        x1, y1 = map_xy(*xy[b])
        side_label(d, (x0 + x1) / 2, (y0 + y1) / 2, lab, fill=(255, 210, 80), size=6)
    panel_dims(d, "auto→square", n, len(links), n_hot=1, status="CONTACT",
               area="A 16.0 m2", peri="P 16.0 m", cal=True)
    caption(im, "master map + dimensions  RENDER, not a photo  (DEMO / est. ±)").save(
        os.path.join(OUT, "cyd-hud-dims-render.png")
    )
    print("wrote cyd-hud-dims-render.png")


def render_node_range():
    # Same 160x120 amber + 2x scanlines path as render_shapes.node_frame
    im = Image.new("RGB", (160, 120), BLK)
    d = ImageDraw.Draw(im)
    f, f2 = font(10), font(16)
    d.text((2, 2), "JMSCNC", fill=AMBER, font=f)
    d.line([(0, 11), (159, 11)], fill=AMBER)
    d.text((2, 14), "DIST", fill=AMBER, font=f2)
    d.text((70, 20), "est. +/-", fill=DIM, font=f)
    d.text((2, 36), "n2  4.2 m", fill=AMBER, font=f)
    d.text((2, 46), "n3  5.1 m  +/-", fill=AMBER, font=f)
    d.text((2, 56), "n4  3.8 m", fill=AMBER, font=f)
    d.text((2, 96), "uncal. until CAL", fill=DIM, font=f)
    d.rectangle([8, 108, 14, 111], fill=AMBER)
    d.point((11, 106), fill=AMBER)
    d.text((110, 112), "CSI-SENSE", fill=DIM, font=f)
    out = im.resize((320, 240), Image.Resampling.NEAREST)
    px = out.load()
    for y in range(240):
        if (y // 2) & 1:
            for x in range(320):
                r, g, b = px[x, y]
                px[x, y] = (r // 2, g // 2, b // 2)
    M.frame(out, "node distance screen  RENDER, not a photo  (DEMO / est. +/-)",
            "cyd-node-range-render.png")
    print("wrote cyd-node-range-render.png")


def lerp(a, b, t):
    return a + (b - a) * t


def render_morph_gif():
    frames = []
    # 2,3,4,5,6 live nodes, 8 frames of morph between each, plus holds
    counts = [2, 3, 4, 5, 6]
    pos = {}
    for n in counts:
        sh = auto_shape(n)
        pos[n] = [slot_xy(sh, n, i) for i in range(n)]
    for i in range(len(counts) - 1):
        a, b = counts[i], counts[i + 1]
        # hold
        for _ in range(6):
            frames.append(frame_morph(pos[a], a, 0, pos[a]))
        for k in range(10):
            t = (k + 1) / 10.0
            cur = []
            for j in range(b):
                if j < a:
                    cur.append((lerp(pos[a][j][0], pos[b][j][0], t), lerp(pos[a][j][1], pos[b][j][1], t)))
                else:
                    # new node fades in from centre
                    cx, cy = 500, 500
                    cur.append((lerp(cx, pos[b][j][0], t), lerp(cy, pos[b][j][1], t)))
            frames.append(frame_morph(cur, b if t > 0.5 else a, t, pos[b]))
    for _ in range(10):
        frames.append(frame_morph(pos[6], 6, 1, pos[6]))
    path = os.path.join(OUT, "cyd-auto-morph-render.gif")
    frames[0].save(path, save_all=True, append_images=frames[1:], duration=80, loop=0)
    print(f"wrote cyd-auto-morph-render.gif ({len(frames)} frames)")


def frame_morph(xy, n, t, _final):
    n_live = len(xy)
    n_links = n_live * (n_live - 1) // 2
    sh = auto_shape(n)
    im, d = draw_hud_base(status="CLEAR")
    draw_nodes_links(d, xy, complete(n_live))
    # morph frames have no CAL yet — same wording as the firmware when metricReady is false
    panel_dims(d, f"auto→{sh}", n_live, n_links, n_hot=0, status="CLEAR")
    M.text(d, (10, 42), "AUTO morph (approx.)", DIM, M.font(M.MONO, 5))
    return caption(im, "Auto-shape morph  RENDER, not a photo  (DEMO)")


def cell_color(state, blink):
    if state == "move":
        return MOVE1 if blink else MOVE2
    if state == "occ":
        return OCC
    return IDLE


def render_grid(kind, name, blink=False):
    im, d = draw_hud_base(status="CONTACT", contact=("CONTACT  est. on link map", "2 links  x2.4"))
    n, shape = 5, "pentagon"
    xy = [slot_xy(shape, n, i) for i in range(n)]
    links = complete(n)
    # bounding box
    xs, ys = zip(*xy)
    pad = 40
    minx, maxx = min(xs) - pad, max(xs) + pad
    miny, maxy = min(ys) - pad, max(ys) + pad
    cx, cy = sum(xs) / n, sum(ys) / n
    states = {}
    # demo: a tripped chord 0-2 and 1-3 cross, movement near the cross, occupied mid-band elsewhere
    if kind == "square":
        div = 6
        cw, ch = (maxx - minx) / div, (maxy - miny) / div
        # mark a cluster of move / occ
        for (c, r, st) in [(2, 2, "move"), (3, 2, "move"), (2, 3, "occ"), (3, 3, "occ"), (1, 2, "occ")]:
            states[(c, r)] = st
        for r in range(div):
            for c in range(div):
                x0, y0 = map_xy(minx + c * cw, miny + r * ch)
                x1, y1 = map_xy(minx + (c + 1) * cw, miny + (r + 1) * ch)
                st = states.get((c, r), "idle")
                col = cell_color(st, blink)
                if st == "idle":
                    d.rectangle([x0 * M.S, y0 * M.S, x1 * M.S, y1 * M.S], outline=(50, 50, 50), width=M.S)
                else:
                    d.rectangle([x0 * M.S, y0 * M.S, x1 * M.S, y1 * M.S], fill=col)
    else:
        wedges, rings = 8, 2
        maxr = max(math.hypot(x - cx, y - cy) for x, y in xy) + pad
        # movement in a couple of wedges of the inner/outer rings
        pie_st = {(0, 0): "move", (1, 0): "move", (0, 1): "occ", (7, 0): "occ", (2, 1): "occ"}
        for ring in range(rings):
            for w in range(wedges):
                st = pie_st.get((w, ring), "idle")
                col = cell_color(st, blink)
                r0 = ring / rings * maxr
                r1 = (ring + 1) / rings * maxr
                a0 = w / wedges * 2 * PI
                a1 = (w + 1) / wedges * 2 * PI
                pts = []
                for k in range(6):
                    ang = a0 + (a1 - a0) * k / 5
                    pts.append(map_xy(cx + r1 * math.cos(ang), cy + r1 * math.sin(ang)))
                for k in range(5, -1, -1):
                    ang = a0 + (a1 - a0) * k / 5
                    pts.append(map_xy(cx + r0 * math.cos(ang), cy + r0 * math.sin(ang)))
                flat = [(p[0] * M.S, p[1] * M.S) for p in pts]
                if st == "idle":
                    d.polygon(flat, outline=(50, 50, 50))
                else:
                    d.polygon(flat, fill=col)
    # Same ring radius as the 4 m square in the dims render → pentagon sides ~3.3 m
    side = 2 * 400.0 * math.sin(PI / 5) * (4.0 / (400.0 * math.sqrt(2)))
    peri = 5 * side
    area = 1.25 * side * side / math.tan(PI / 5)
    hot = [(0, 2), (1, 3)]
    draw_nodes_links(d, xy, links, hot=hot, scores={(0, 2): 2.4, (1, 3): 1.8})
    panel_dims(d, "auto→pentagon", n, len(links), n_hot=len(hot), status="CONTACT",
               area=f"A {area:.1f} m2", peri=f"P {peri:.1f} m", cal=True, view="both")
    M.text(d, (10, 42), f"GRID {kind}  approx.", DIM, M.font(M.MONO, 5))
    caption(im, f"{kind} grid mode  RENDER, not a photo  (DEMO / approx.)").save(
        os.path.join(OUT, name)
    )
    print("wrote", name)
    return im


def main():
    os.makedirs(OUT, exist_ok=True)
    render_dims()
    render_node_range()
    render_morph_gif()
    render_grid("square", "cyd-hud-grid-square-render.png", blink=True)
    render_grid("pie", "cyd-hud-grid-pie-render.png", blink=False)
    print("all layout renders written to", OUT)


if __name__ == "__main__":
    main()
