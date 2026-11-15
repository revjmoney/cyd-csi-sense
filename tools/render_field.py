#!/usr/bin/env python3
# CYD-CSI-SENSE by JMSCNC, Copyright (C) 2026 Rev. J. Money / JMSCNC (jmscnc.com).
# SPDX-License-Identifier: GPL-3.0-or-later; keep this attribution (GPLv3 section 7(b), see NOTICE.md).
"""Renders for the field-test features. Two kinds, both labelled RENDER / DEMO, never photos:

1-bit scenes drawn by the firmware code itself (tools/render_critters.cpp, same
src/common/tripwire_anim.cpp the nodes run):
  docs/media/critter-cat-render.gif, critter-raccoon-render.gif, critter-ninja-render.gif
  docs/media/critter-strip-render.png            (stick / cat / raccoon / ninja mid-catch)
  docs/media/alert-mix-render.gif                (critter A, words, critter B, words, snap)
  docs/media/node-calm-disarmed-render.gif       (disarmed idle animation)
  docs/media/boot-splash-1bit-render.gif / .png  (JMSCNC wordmark + tagline)
  docs/media/node-walk-test-invert-render.png    (follower walk-test page, inverted palette, mock)

Colour CYD mock-ups using ui_field.cpp coordinates (fonts differ from the panel):
  docs/media/cyd-field-arm-render.png, cyd-field-health-render.png, cyd-field-cal-render.png,
  cyd-field-log-render.png, cyd-test-mode-render.png, cyd-test-mode-invert-render.png
  docs/media/replay-heatmap-demo.gif             (web replay canvas, DEMO frames)
All numbers in these images are DEMO / simulation values; nothing here was measured.
"""
import math
import os
import shutil
import subprocess
import sys

from PIL import Image, ImageDraw, ImageFont

sys.path.insert(0, os.path.dirname(__file__))
import render_cyd_mock as M  # noqa: E402

ROOT = os.path.abspath(os.path.join(os.path.dirname(__file__), ".."))
OUT = os.path.join(ROOT, "docs", "media")
FR = os.path.join(ROOT, "tools", "out", "field-frames")
BIN = os.path.join(ROOT, "test", "host", "build", "render_critters")
AMBER, ADIM, BLK = (255, 140, 0), (120, 66, 0), (0, 0, 0)
S = M.S
ORANGE, DORANGE, TEXT, DIM, GREY, RED, DKRED, WHITE = M.ORANGE, M.DORANGE, M.TEXT, M.DIM, M.GREY, M.RED, M.DKRED, (255, 255, 255)
MONO, SANS = M.MONO, M.SANS
text, rect, font = M.text, M.rect, M.font


def mfont(sz):
    return ImageFont.truetype(MONO, sz)


# ---------------- 1-bit (firmware code) ----------------
def compile_renderer():
    os.makedirs(os.path.dirname(BIN), exist_ok=True)
    cxx = os.environ.get("CXX") or shutil.which("g++") or shutil.which("clang++")
    if not cxx:
        sys.exit("no C++ compiler (set CXX)")
    src = [os.path.join(ROOT, "tools", "render_critters.cpp"), os.path.join(ROOT, "src", "common", "bitbit.cpp"),
           os.path.join(ROOT, "src", "common", "tripwire_anim.cpp")]
    cmd = cxx.split() + ["-std=gnu++17", "-O2", "-I" + os.path.join(ROOT, "src", "common"), *src, "-o", BIN, "-lm"]
    subprocess.check_call(cmd)


def colorize(im, phase, inv=False):
    im = im.convert("1")
    w, h = im.size
    bg = (245, 245, 240) if inv else BLK
    out = Image.new("RGB", (w * 2, h * 2), bg)
    px, op = im.load(), out.load()
    for y in range(h):
        col = (0, 0, 0) if inv else (ADIM if (y + phase) & 1 else AMBER)
        for x in range(w):
            if px[x, y] != 0:
                continue
            for dy in range(2):
                for dx in range(2):
                    op[x * 2 + dx, y * 2 + dy] = col
            if not inv:
                op[x * 2 + 1, y * 2 + 1] = tuple(c // 2 for c in col)
    return out


def scene(name):
    d = os.path.join(FR, name)
    shutil.rmtree(d, ignore_errors=True)
    out = subprocess.check_output([BIN, d, name], text=True).split()
    n, fps = int(out[1]), int(out[3])
    return [Image.open(os.path.join(d, f"frame_{i:04d}.pbm")) for i in range(n)], fps


def caption(im, label, scale=2):
    """Panel + caption under it (wrapped to the panel width) + the JMSCNC mark."""
    f = mfont(10)
    words, lines, cur = label.split(" "), [], ""
    for w in words:
        t = (cur + " " + w).strip()
        if f.getlength(t) > im.width and cur:
            lines.append(cur)
            cur = w
        else:
            cur = t
    lines.append(cur)
    out = Image.new("RGB", (im.width + 24, im.height + 30 + 13 * len(lines) + 14), BLK)
    out.paste(im, (12, 12))
    d = ImageDraw.Draw(out)
    for i, l in enumerate(lines):
        d.text((12, im.height + 20 + i * 13), l, fill=DIM, font=f)
    d.text((out.width - 12, out.height - 16), "JMSCNC", fill=AMBER, font=mfont(12), anchor="ra")
    return out


def save_gif(frames, fps, name, label):
    fr = [caption(f, label) for f in frames]
    fr[0].save(os.path.join(OUT, name), save_all=True, append_images=fr[1:], duration=int(1000 / fps), loop=0, optimize=True)
    print("wrote", name, len(fr), "frames")


def one_bit():
    compile_renderer()
    stills = []
    for c in ["stick", "cat", "raccoon", "ninja"]:
        pbm, fps = scene(c)
        fr = [colorize(p, i & 1) for i, p in enumerate(pbm)]
        if c != "stick":
            save_gif(fr, fps, f"critter-{c}-render.gif", f"{c} alert scene · firmware 1-bit code · RENDER, not a photo")
        stills.append(fr[int(2.3 * fps)])
    w, h = stills[0].size
    strip = Image.new("RGB", (w * 4 + 16 * 5, h + 60), BLK)
    for i, s in enumerate(stills):
        strip.paste(s, (16 + i * (w + 16), 16))
    d = ImageDraw.Draw(strip)
    d.text((16, h + 26), "alert critters: stick figure / cat / raccoon / ninja hit the wire · picked at random, "
           "alternating with the blinking alert words · RENDER", fill=DIM, font=mfont(12))
    d.text((strip.width - 16, h + 25), "JMSCNC", fill=AMBER, font=mfont(14), anchor="ra")
    strip.save(os.path.join(OUT, "critter-strip-render.png"))
    print("wrote critter-strip-render.png")

    pbm, fps = scene("mix")
    fr = [colorize(p, i & 1) for i, p in enumerate(pbm)]
    save_gif(fr, fps, "alert-mix-render.gif", "alert sequence: critter, words, other critter, words, snap · RENDER")
    pbm, fps = scene("calm")
    fr = [colorize(p, i & 1) for i, p in enumerate(pbm)]
    save_gif(fr[::2], fps / 2, "node-calm-disarmed-render.gif", "DISARMED node idle (sleeping critter, slack wire) · RENDER")
    pbm, fps = scene("splash")
    fr = [colorize(p, i & 1) for i, p in enumerate(pbm)]
    save_gif(fr, fps, "boot-splash-1bit-render.gif", "1-bit boot splash · firmware code · RENDER, not a photo")
    caption(fr[-1], "1-bit boot splash, last frame · RENDER").save(os.path.join(OUT, "boot-splash-1bit-render.png"))
    print("wrote boot-splash-1bit-render.png")


def walk_invert_mock():
    """Follower walk-test page (node_ui.cpp layout) in the inverted daylight palette. DEMO values."""
    W, H = 160, 120
    im = Image.new("1", (W, H), 1)
    d = ImageDraw.Draw(im)
    big = ImageFont.truetype(MONO, 26)
    sm = ImageFont.truetype(MONO, 8)
    d.text((2, -2), "N3", font=big, fill=0)
    d.text((70, 4), "WALK TEST", font=sm, fill=0)
    d.text((70, 14), "no alarm", font=sm, fill=0)
    d.text((70, 24), "LAST: ME x2.1", font=sm, fill=0)
    for i, (nm, s) in enumerate([("n2", 2.1), ("n4", 0.6), ("n1", 0.3)]):
        y = 40 + i * 12
        d.text((2, y), nm, font=sm, fill=0)
        d.rectangle([26, y, 127, y + 8], outline=0)
        d.rectangle([27, y + 1, 27 + int(min(100, s / 3 * 100)), y + 7], fill=0)
        d.line([60, y - 1, 60, y + 10], fill=0)
        d.text((132, y), f"{s:.1f}", font=sm, fill=0)
    rgb = Image.new("RGB", (W * 2, H * 2), (245, 245, 240))
    px = im.load()
    op = rgb.load()
    for y in range(H):
        for x in range(W):
            if px[x, y] == 0:
                for dy in range(2):
                    for dx in range(2):
                        op[x * 2 + dx, y * 2 + dy] = (0, 0, 0)
    caption(rgb, "follower WALK TEST page, INVERT (sunlight) palette · mock, DEMO values").save(
        os.path.join(OUT, "node-walk-test-invert-render.png"))
    print("wrote node-walk-test-invert-render.png")


# ---------------- colour CYD mocks (ui_field.cpp coordinates) ----------------
TABS = ["HUD", "WAVE", "MOTION", "ZONES", "FIELD", "SETUP"]
PAGES = ["ARM", "TEST", "HEALTH", "CAL", "LOG"]
TOP = 40


def tabs(d, sel=4):
    w = 320 // 6
    for i, t in enumerate(TABS):
        on = i == sel
        rect(d, i * w, 0, i * w + w - 1, 24, fill=ORANGE if on else BLK, outline=None if on else DORANGE, width=S)
        text(d, (i * w + w / 2, 12), t, BLK if on else TEXT, font(SANS, 7.5), "mm")


def status(d, left, right, rcol=TEXT):
    text(d, (4, 28), left, DIM, font(MONO, 6.5))
    text(d, (316, 28), right, rcol, font(MONO, 6.5), "ra")


def subtabs(d, sel):
    w = 320 // 5
    for i, p in enumerate(PAGES):
        on = i == sel
        rect(d, i * w, TOP, i * w + w - 2, TOP + 20, fill=DORANGE if on else BLK, outline=ORANGE if on else DORANGE, width=S)
        text(d, (i * w + w / 2 - 1, TOP + 11), p, WHITE if on else GREY, font(SANS, 8), "mm")


def button(d, x, y, w, h, label, fg=ORANGE, on=False, bg=BLK, fs=8):
    d.rounded_rectangle([x * S, y * S, (x + w) * S, (y + h) * S], radius=3 * S, fill=fg if on else bg, outline=fg, width=S)
    col = bg if on else (fg if fg != ORANGE else (TEXT if bg == BLK else BLK))
    text(d, (x + w / 2, y + h / 2 + 1), label, col, font(SANS, fs), "mm")


def base(sel, right="ARMED", rcol=RED):
    im, d = M.canvas()
    tabs(d)
    status(d, "PERIM n1 master  6 nodes", right, rcol)
    subtabs(d, sel)
    return im, d


def field_arm():
    im, d = base(0)
    y0 = TOP + 24
    text(d, (6, y0), "ARMED", RED, font(SANS, 17))
    f = font(MONO, 6.2)
    text(d, (190, y0 + 2), "sched window 1", GREY, f)
    text(d, (190, y0 + 13), "21:42:10 browser", GREY, f)
    button(d, 4, y0 + 30, 100, 40, "DISARM", GREY)
    button(d, 110, y0 + 30, 100, 40, "ARM", RED, True)
    button(d, 216, y0 + 30, 100, 40, "QUIET", ORANGE)
    button(d, 4, y0 + 76, 100, 30, "LEARN 30s")
    button(d, 110, y0 + 76, 30, 30, "T", GREY)
    button(d, 146, y0 + 76, 82, 30, "WALK")
    button(d, 234, y0 + 76, 82, 30, "CHIRP", GREY)
    text(d, (6, y0 + 114), "learned 9 links (keep the area empty while learning)", GREY, f)
    text(d, (6, y0 + 126), "output: GPIO 22 buzzer (set on web / serial)", GREY, f)
    text(d, (6, y0 + 138), "last trip n2-n5 x2.4  7s ago  events 31", RED, f)
    text(d, (6, y0 + 150), "NODE LOST: 1 unit(s) silent - see HEALTH", RED, f)
    rect(d, 0, 226, 320, 240, fill=RED)
    text(d, (160, 233), "ALARM: INTRUDER (tap DISARM to silence)", WHITE, f, "mm")
    M.frame(im, "FIELD > ARM · layout RENDER with DEMO values (simulation), not a photo", "cyd-field-arm-render.png")


def field_health():
    im, d = base(2)
    y = TOP + 24
    f = font(MONO, 6.2)
    text(d, (4, y), "node  id    supply  rssi  seen  uptime    status", ORANGE, f)
    rows = [("n1", "A1F0", "n/a", "--", "0s", "02:14:09", "master", TEXT),
            ("n2", "3C22", "4.02V", "-58", "0s", "02:14:01", "ok", TEXT),
            ("n3", "77B1", "3.71V", "-63", "1s", "02:13:55", "ok", TEXT),
            ("n4", "0D9E", "n/a", "-71", "4s", "01:02:40", "stale", ORANGE),
            ("n5", "E412", "3.88V", "-60", "0s", "02:13:50", "ok", TEXT),
            ("n6", "5B07", "3.42V", "-74", "41s", "00:47:12", "LOST", RED)]
    for i, r in enumerate(rows):
        text(d, (4, y + 12 + i * 12), "%-5s %s  %-6s  %-4s  %-4s  %-8s  %s" % r[:7], r[7], f)
    text(d, (4, 228), "NODE LOST after 12s silent. supply n/a = no divider wired.", DIM, f)
    M.frame(im, "FIELD > HEALTH · layout RENDER with DEMO values (simulation), not a photo", "cyd-field-health-render.png")


def field_cal():
    im, d = base(3, "DISARMED", GREY)
    y = TOP + 24
    text(d, (6, y), "n2 <-> n3", WHITE, font(SANS, 15))
    text(d, (314, y + 4), "pair 2/6", GREY, font(SANS, 8), "ra")
    text(d, (6, y + 28), "2 WALK TO B", ORANGE, font(SANS, 9))
    f = font(MONO, 6.2)
    text(d, (6, y + 46), "Walk the straight line to n3. NEXT when there.", TEXT, f)
    text(d, (6, y + 58), "link peak x2.71  TRIPPED - tripwire ok", ORANGE, f)
    for (x, l) in [(6, "-1"), (50, "-.1"), (228, "+.1"), (272, "+1")]:
        button(d, x, y + 72, 40, 30, l)
    text(d, (159, y + 88), "6.4 m", WHITE, font(SANS, 15), "mm")
    text(d, (6, y + 106), "start value: RSSI est. +/-", DIM, f)
    button(d, 6, y + 120, 70, 32, "BACK", GREY)
    button(d, 82, y + 120, 70, 32, "SKIP", GREY)
    button(d, 158, y + 120, 82, 32, "NEXT")
    button(d, 246, y + 120, 68, 32, "STOP", GREY)
    M.frame(im, "FIELD > CAL wizard · layout RENDER with DEMO values (simulation), not a photo", "cyd-field-cal-render.png")


def field_log():
    im, d = base(4)
    y = TOP + 24
    f = font(MONO, 6.2)
    text(d, (4, y), "events 31 (newest first)  CSV + replay on the web", ORANGE, f)
    rows = [("21:42:03", "TRIP", "n2-n5 x2.40 ARMED", RED), ("21:41:20", "NODE_LOST", "n6", ORANGE),
            ("21:40:02", "ARMED", "", TEXT), ("21:37:44", "WALK", "n3-n4 x1.62 DISARMED", TEXT),
            ("21:37:31", "WALK", "n2-n3 x2.71 DISARMED", TEXT), ("21:35:10", "LEARN", "", TEXT),
            ("21:33:58", "CAL", "", TEXT), ("21:33:12", "CAL", "", TEXT), ("+412s", "NODE_BACK", "n4", TEXT),
            ("+3s", "BOOT", "", TEXT)]
    for i, (t, e, s, c) in enumerate(rows):
        text(d, (4, y + 12 + i * 12), "%-8.8s %-9s %s" % (t, e, s), c, f)
    M.frame(im, "FIELD > LOG · layout RENDER with DEMO values (simulation), not a photo", "cyd-field-log-render.png")


def test_mode(inv):
    im, d = M.canvas()
    bg = (255, 255, 255) if inv else BLK
    fg = BLK if inv else WHITE
    acc = (170, 70, 0) if inv else ORANGE
    dim = (90, 90, 90) if inv else GREY
    alarm = (200, 0, 0) if inv else RED
    rect(d, 0, 0, 320, 240, fill=bg)
    text(d, (6, 4), "WALK TEST", fg, font(SANS, 17))
    text(d, (314, 2), "tap here to exit", dim, font(SANS, 8), "ra")
    text(d, (314, 20), "NODE LOST x1", alarm, font(SANS, 8), "ra")
    rect(d, 0, 42, 320, 43, fill=acc)
    links = [("n1-n2", .4, False), ("n2-n3", 2.6, True), ("n3-n4", .7, False), ("n4-n5", .3, False),
             ("n5-n6", .2, False), ("n2-n5", 1.3, True)]
    for i, (nm, e, tr) in enumerate(links):
        y = 48 + i * 22
        text(d, (4, y + 9), nm, fg, font(SANS, 8), "lm")
        bx, bw = 70, 196
        w = min(bw, int(e / 3 * bw))
        rect(d, bx, y + 1, bx + bw, y + 18, outline=dim, width=S)
        rect(d, bx + 1, y + 2, bx + max(w, 1), y + 17, fill=alarm if tr else acc)
        rect(d, bx + bw // 3, y - 1, bx + bw // 3 + 1, y + 20, fill=fg)
        text(d, (272, y + 9), "x%.1f" % e, alarm if tr else fg, font(SANS, 8), "lm")
    text(d, (4, 186), "LAST n2-n3 x2.6  1s ago", fg, font(SANS, 8))
    button(d, 4, 206, 100, 32, "WALK ON", acc, True, bg)
    button(d, 110, 206, 100, 32, "INV ON" if inv else "INVERT", dim, inv, bg)
    button(d, 216, 206, 100, 32, "CHIRP", dim, False, bg)
    name = "cyd-test-mode-invert-render.png" if inv else "cyd-test-mode-render.png"
    M.frame(im, "daylight TEST mode%s · layout RENDER with DEMO values (simulation), not a photo" %
            (" (INVERT for sun)" if inv else ""), name)


def replay_gif():
    """Web replay canvas look, DEMO frames: a walker crossing a 6x6 grid between six nodes."""
    W, H = 420, 300
    k = (H - 30) / 1000
    X = lambda v: (W - (H - 30)) / 2 + v * k  # noqa: E731
    Y = lambda v: 10 + v * k  # noqa: E731
    nodes = [(500 + 420 * math.cos(a), 500 + 420 * math.sin(a), i + 1) for i, a in enumerate([i * math.pi / 3 for i in range(6)])]
    links = [(i, (i + 1) % 6) for i in range(6)] + [(0, 3), (1, 4), (2, 5)]
    frames = []
    for f in range(24):
        dt = (f - 8) * 0.5
        px, py = 150 + f * 30, 300 + f * 18
        im = Image.new("RGB", (W, H + 40), BLK)
        d = ImageDraw.Draw(im)
        for a in range(6):
            for b in range(6):
                cx, cy = 80 + (a + .5) * 140, 80 + (b + .5) * 140
                v = max(0, 255 - math.hypot(cx - px, cy - py) * 1.3) if f >= 6 else 0
                col = RED if v > 160 else ORANGE if v > 80 else ADIM if v > 20 else (20, 20, 20)
                d.rectangle([X(80 + a * 140) + 1, Y(80 + b * 140) + 1, X(80 + (a + 1) * 140) - 1, Y(80 + (b + 1) * 140) - 1], fill=col)
        hot = None
        best = 1e9
        for (a, b) in links:
            ax, ay, _ = nodes[a]
            bx, by, _ = nodes[b]
            dd = abs((by - ay) * px - (bx - ax) * py + bx * ay - by * ax) / math.hypot(bx - ax, by - ay)
            if dd < best:
                best, hot = dd, (a, b)
        for (a, b) in links:
            on = f >= 8 and (a, b) == hot and best < 90
            d.line([X(nodes[a][0]), Y(nodes[a][1]), X(nodes[b][0]), Y(nodes[b][1])], fill=RED if on else (70, 70, 70), width=3 if on else 1)
        for x, y, n in nodes:
            d.ellipse([X(x) - 4, Y(y) - 4, X(x) + 4, Y(y) + 4], fill=TEXT)
            d.text((X(x), Y(y) + 8), "n%d" % n, fill=TEXT, font=mfont(11), anchor="ma")
        d.text((6, H - 18), "t %s%.1fs  frame %d/24" % ("+" if dt >= 0 else "", dt, f + 1), fill=RED if dt >= 0 else TEXT, font=mfont(11))
        d.text((6, H + 10), "event replay (web) · DEMO frames, simulation", fill=DIM, font=mfont(11))
        d.text((W - 6, H + 9), "JMSCNC", fill=AMBER, font=mfont(13), anchor="ra")
        frames.append(im)
    frames[0].save(os.path.join(OUT, "replay-heatmap-demo.gif"), save_all=True, append_images=frames[1:], duration=350, loop=0)
    print("wrote replay-heatmap-demo.gif")


if __name__ == "__main__":
    os.makedirs(OUT, exist_ok=True)
    os.makedirs(FR, exist_ok=True)
    one_bit()
    walk_invert_mock()
    field_arm()
    field_health()
    field_cal()
    field_log()
    test_mode(False)
    test_mode(True)
    replay_gif()
    print("done")
