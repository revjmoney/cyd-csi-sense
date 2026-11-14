#!/usr/bin/env python3
# CYD-CSI-SENSE by JMSCNC, Copyright (C) 2026 Rev. J. Money / JMSCNC (jmscnc.com).
# SPDX-License-Identifier: GPL-3.0-or-later; keep this attribution (GPLv3 section 7(b), see NOTICE.md).
"""PC mock-ups of the CYD screens (boot, MOTION, CONTACT, WAVE, ZONES, SETUP) using the same
coordinates and device theme as src/cyd/ui.cpp: pure black, orange frames, light grey text, red
alerts, orange -> red signal ramp (grey when quiet). RENDERS, not photos; fonts differ from the
panel's bitmap fonts. Values shown are DEMO values. Animations are shown as one frame."""
import math
import os
import random

from PIL import Image, ImageDraw, ImageFont

OUT = os.path.join(os.path.dirname(__file__), "..", "docs", "media")
BG, PANEL = (0, 0, 0), (20, 20, 20)
ORANGE, DORANGE = (255, 140, 0), (120, 66, 0)
TEXT, DIM, GREY = (200, 200, 200), (100, 100, 100), (150, 150, 150)
RED, DKRED, WHITE = (255, 32, 32), (110, 8, 8), (240, 240, 240)
AMBER = ORANGE  # kept for render_perimeter.py
MONO = "/usr/share/fonts/truetype/dejavu/DejaVuSansMono.ttf"
SANS = "/usr/share/fonts/truetype/dejavu/DejaVuSans.ttf"
S = 3  # scale


def ramp(r):
    return DIM if r < .5 else DORANGE if r < 1 else ORANGE if r < 2 else (255, 90, 16) if r < 4 else RED


def font(p, size):
    try:
        return ImageFont.truetype(p, int(size * S))
    except OSError:
        return ImageFont.load_default()


def canvas():
    im = Image.new("RGB", (320 * S, 240 * S), BG)
    return im, ImageDraw.Draw(im)


def text(d, xy, s, col, f, anchor="la"):
    d.text((xy[0] * S, xy[1] * S), s, fill=col, font=f, anchor=anchor)


def frame(im, label, name):
    out = Image.new("RGB", (im.width + 40, im.height + 70), (0, 0, 0))
    out.paste(im, (20, 20))
    d = ImageDraw.Draw(out)
    d.rectangle([19, 19, 20 + im.width, 20 + im.height], outline=(60, 40, 10))
    f = ImageFont.truetype(MONO, 14)
    d.text((20, im.height + 32), label, fill=DIM, font=f)
    fb = ImageFont.truetype(MONO, 16)
    d.text((out.width - 20, im.height + 31), "JMSCNC", fill=ORANGE, font=fb, anchor="ra")
    out.save(os.path.join(OUT, name))


def rect(d, x0, y0, x1, y1, **kw):
    d.rectangle([x0 * S, y0 * S, x1 * S - 1, y1 * S - 1], **kw)


def tabs(d, sel):
    names = ["HUD", "WAVE", "MOTION", "ZONES", "SETUP"]
    for i, t in enumerate(names):
        on = i == sel
        rect(d, i * 64, 0, i * 64 + 63, 24, fill=ORANGE if on else BG, outline=None if on else DORANGE, width=S)
        text(d, (i * 64 + 32, 12), t, BG if on else TEXT, font(SANS, 8.5), "mm")


def status(d, left, right=None, rcol=TEXT, contact=None):
    if contact:
        rect(d, 0, 24, 320, 40, fill=RED)
        text(d, (4, 28), contact[0], WHITE, font(MONO, 6.5))
        text(d, (316, 28), contact[1], WHITE, font(MONO, 6.5), "ra")
    else:
        text(d, (4, 28), left, DIM, font(MONO, 6.5))
        if right:
            text(d, (316, 28), right, rcol, font(MONO, 6.5), "ra")


def button(d, x, y, w, h, label, fg=ORANGE, on=False):
    d.rounded_rectangle([x * S, y * S, (x + w) * S, (y + h) * S], radius=3 * S, fill=fg if on else BG, outline=fg, width=S)
    text(d, (x + w / 2, y + h / 2 + 1), label, BG if on else (TEXT if fg == ORANGE else fg), font(SANS, 7.5), "mm")


def brackets(d, bx, by, bw, bh, c, col):
    for (x0, y0, x1, y1) in [(bx, by, bx + c, by), (bx, by, bx, by + c), (bx + bw - c, by, bx + bw, by), (bx + bw, by, bx + bw, by + c),
                             (bx, by + bh, bx + c, by + bh), (bx, by + bh - c, bx, by + bh), (bx + bw - c, by + bh, bx + bw, by + bh),
                             (bx + bw, by + bh - c, bx + bw, by + bh)]:
        d.line([x0 * S, y0 * S, x1 * S, y1 * S], fill=col, width=S)


def tape(d, x, y, w, ph=3):
    for i in range(-ph, w, 10):
        if i < 0:
            continue
        big = ((i + ph) // 10) % 5 == 0
        rect(d, x + i, y + (0 if big else 2), x + i + 1, y + 5, fill=GREY if big else DIM)


def splash(scan_y=None):
    im, d = canvas()
    text(d, (8, 8), "JMSCNC", ORANGE, font(MONO, 14))
    text(d, (312, 10), "v0.2.0", DIM, font(MONO, 7), "ra")
    rect(d, 4, 34, 316, 186, outline=DORANGE, width=S)
    for k in range(4):
        x, y = (315 if k & 1 else 4), (185 if k & 2 else 34)
        dx, dy = (-1 if k & 1 else 1), (-1 if k & 2 else 1)
        d.line([x * S, y * S, (x + dx * 14) * S, y * S], fill=ORANGE, width=2 * S)
        d.line([x * S, y * S, x * S, (y + dy * 14) * S], fill=ORANGE, width=2 * S)
    text(d, (160, 74), "CYD-CSI-SENSE", ORANGE, font(SANS, 20), "mm")
    text(d, (160, 100), "by JMSCNC", TEXT, font(SANS, 11), "mm")
    text(d, (160, 124), "Spin the stock. Read the signal.", RED, font(SANS, 11), "mm")
    for x in range(40, 280):
        t = (x - 40) / 240
        a = math.sin(t * math.pi)
        y = 150 + int(8 * math.sin(t * 18) * a)
        rect(d, x, y, x + 1, y + 2, fill=ramp(a * 2.6))
    f = font(MONO, 6.4)
    text(d, (160, 176), "Copyright (C) 2026 Rev. J. Money / JMSCNC (jmscnc.com)", TEXT, f, "mm")
    text(d, (160, 196), "GPL-3.0-or-later, keep this attribution (see NOTICE.md)", GREY, f, "mm")
    text(d, (160, 208), "jmscnc.com  patreon.com/cw/jmscnc  x.com/stungod", GREY, f, "mm")
    text(d, (160, 220), "youtube.com/@revjmoney  buymeacoffee.com/revjmoney", GREY, f, "mm")
    text(d, (160, 232), "for use in your own home only", DIM, f, "mm")
    if scan_y is not None:  # one frame of the boot scanline sweep
        rect(d, 0, scan_y, 320, 240, fill=BG)
        rect(d, 0, scan_y, 320, scan_y + 1, fill=ORANGE)
        rect(d, 0, scan_y + 1, 320, scan_y + 2, fill=DORANGE)
        frame(im, "CYD-CSI-SENSE · boot scanline sweep (one frame) · RENDER, not a photo", "cyd-boot-scan-render.png")
    else:
        frame(im, "CYD-CSI-SENSE · boot / about screen · RENDER from ui.cpp coords, not a photo", "cyd-splash-render.png")


def bar(d, x, yy, w, h, frac, col, mark=None):
    frac = max(0, min(1, frac))
    rect(d, x, yy, x + w, yy + h, fill=PANEL)
    rect(d, x, yy, x + int(w * frac), yy + h, fill=col)
    if mark is not None:
        rect(d, x + int(w * mark), yy - 2, x + int(w * mark) + 1, yy + h + 2, fill=TEXT)


def motion(contact=False):
    im, d = canvas()
    tabs(d, 2)
    if contact:
        status(d, "", contact=("CONTACT  sig CLOSING ^", "HLP>CYD x2.4"))
    else:
        status(d, "ROUTER ch6 HLP ok NET", "STILL", TEXT)
    y = 46
    text(d, (6, y), "MOVING" if contact else "STILL", ORANGE if contact else TEXT, font(SANS, 18))
    if contact:
        brackets(d, 2, y - 4, 200, 30, 8, RED)
        text(d, (316, y + 4), "CONTACT CLOSING", RED, font(SANS, 9), "ra")
    text(d, (6, y + 28), "motion", DIM, font(SANS, 9))
    lvl = 1.7 if contact else 0.44
    bar(d, 60, y + 30, 250, 12, lvl / 2, ramp(lvl), .5)
    tape(d, 60, y + 44, 250)
    ly = y + 52
    demo = [("AP>CYD", 96, .42, .8), ("AP>HLP", 98, .34, .6), ("HLP>CYD", 100, .52, 1.05)]
    if contact:
        demo = [("AP>CYD", 96, .9, .9), ("AP>HLP", 98, .6, .7), ("HLP>CYD", 100, 2.4, 1.4)]
    for i, (n, r, m, dv) in enumerate(demo):
        text(d, (6, ly + i * 22), "%-7s %3d/s" % (n, r), TEXT, font(MONO, 6.5))
        bar(d, 100, ly + i * 22, 100, 8, m / 2, ramp(m), .5)
        bar(d, 210, ly + i * 22, 100, 8, dv / 2, ramp(dv), .5)
        if contact and n == "HLP>CYD":
            rect(d, 4, ly + i * 22 - 2, 96, ly + i * 22 + 10, outline=RED, width=S)
    text(d, (100, ly + 66), "motion/thr      static change", DIM, font(MONO, 6.5))
    if contact:
        text(d, (6, ly + 82), "breathing --  (sit still ~25 s)", TEXT, font(SANS, 9))
        text(d, (6, ly + 100), "zone --", TEXT, font(SANS, 9))
        frame(im, "CYD-CSI-SENSE · CONTACT on MOTION · layout RENDER with DEMO values, not a photo", "cyd-contact-render.png")
        return
    text(d, (6, ly + 82), "breathing 15.8 /min (HLP>CYD)", TEXT, font(SANS, 9))
    text(d, (6, ly + 100), "zone COUCH 86%", TEXT, font(SANS, 9))
    frame(im, "CYD-CSI-SENSE · MOTION screen · layout RENDER with DEMO values, not a photo", "cyd-motion-render.png")


def wave():
    im, d = canvas()
    tabs(d, 1)
    status(d, "ROUTER ch6 HLP ok NET", "MOVING", ORANGE)
    x0, y0, w, h = 56, 42, 260, 196
    rect(d, x0 - 1, y0 - 1, x0 + w + 1, y0 + h + 1, outline=DORANGE, width=S)
    random.seed(3)
    base = [1 + .35 * math.sin(i * .21) + .15 * math.cos(i * .07) for i in range(52)]
    for row in range(h // 2):
        moving = 20 < row < 55
        for i in range(52):
            a = base[i] + random.gauss(0, .02)
            dev = abs(random.gauss(0, .25 * math.exp(-((i - 30) / 9) ** 2))) if moving else abs(random.gauss(0, .02))
            if dev < .08:
                g = 30 + int(max(0, min(1, (a - .2) / 1.6)) * 4 + .5) * 30
                col = (g, g, g)
            else:
                k = min(9, int((dev - .08) / .04))
                u = k / 9
                col = (255, int(140 - 108 * u), int(32 * u))
            rect(d, x0 + i * 5, y0 + row * 2, x0 + i * 5 + 5, y0 + row * 2 + 2, fill=col)
    text(d, (2, y0), "AP>CYD", ORANGE, font(MONO, 6.5))
    text(d, (2, y0 + 14), "97/s", TEXT, font(MONO, 6.5))
    text(d, (2, y0 + 26), "-48dBm", TEXT, font(MONO, 6.5))
    for k, s in enumerate(["tap to", "switch", "link"]):
        text(d, (2, y0 + 50 + 10 * k), s, DIM, font(MONO, 6.5))
    frame(im, "CYD-CSI-SENSE · WAVE (grey = steady, orange -> red = change) · RENDER with DEMO data", "cyd-wave-render.png")


def zones():
    im, d = canvas()
    tabs(d, 3)
    status(d, "ROUTER ch6 HLP ok NET", "STILL", TEXT)
    mx, my, mw, mh = 4, 44, 228, 192
    rect(d, mx, my, mx + mw, my + mh, outline=ORANGE, width=S)
    for name, zx, zy, cur, sel in [("COUCH", 250, 700, True, False), ("DESK", 760, 300, False, True), ("DOOR", 860, 820, False, False)]:
        sx, sy = mx + 8 + zx * (mw - 16) / 1000, my + 8 + zy * (mh - 16) / 1000
        if cur:
            d.ellipse([(sx - 12) * S, (sy - 12) * S, (sx + 12) * S, (sy + 12) * S], fill=DKRED)
            brackets(d, sx - 17, sy - 17, 34, 34, 6, RED)
        d.ellipse([(sx - 6) * S, (sy - 6) * S, (sx + 6) * S, (sy + 6) * S], fill=RED if cur else ORANGE)
        if sel:
            d.ellipse([(sx - 10) * S, (sy - 10) * S, (sx + 10) * S, (sy + 10) * S], outline=TEXT, width=S)
        text(d, (sx, sy + 9), name, RED if cur else TEXT, font(MONO, 6.5), "ma")
    text(d, (mx + 4, my + mh - 3), "tap a dot to select", DIM, font(MONO, 6.5), "lb")
    bx = 238
    button(d, bx, my, 78, 30, "+ZONE")
    button(d, bx, my + 36, 78, 30, "REC")
    button(d, bx, my + 72, 78, 30, "DEL")
    button(d, bx, my + 108, 78, 30, "CLEAR", RED)
    text(d, (bx - 2, my + 146), "DESK: 20 samples", TEXT, font(MONO, 6.5))
    frame(im, "CYD-CSI-SENSE · ZONES map · layout RENDER with DEMO zones, not a photo", "cyd-zones-render.png")


def setup():
    im, d = canvas()
    tabs(d, 4)
    status(d, "PERIMETER ch1 HLP ok AP", "EMPTY", DIM)
    y = 46
    for k, (lab, val) in enumerate([("MODE", "PERIMETER"), ("CHANNEL", "1"), ("k MOVE", "4.0"), ("k STILL", "3.0")]):
        yy = y + 28 * k
        text(d, (6, yy + 12), lab, DIM, font(SANS, 8), "lm")
        button(d, 84, yy, 30, 24, "<")
        text(d, (170, yy + 12), val, TEXT, font(SANS, 8.5), "mm")
        button(d, 226, yy, 30, 24, ">")
    text(d, (6, y + 124), "AP", DIM, font(SANS, 8), "lm")
    text(d, (84, y + 124), "set", TEXT, font(SANS, 8), "lm")
    button(d, 140, y + 112, 64, 24, "SCAN")
    button(d, 262, y, 54, 52, "APPLY")
    button(d, 262, y + 56, 54, 52, "ABOUT")
    button(d, 4, y + 144, 100, 26, "REBASELINE")
    button(d, 110, y + 144, 94, 26, "CSV off")
    text(d, (212, y + 150), "web: cyd-csi.local", DIM, font(MONO, 6))
    text(d, (212, y + 162), "csi 18234 drop 0", DIM, font(MONO, 6))
    frame(im, "CYD-CSI-SENSE · SETUP · layout RENDER with DEMO values, not a photo", "cyd-setup-render.png")


if __name__ == "__main__":
    os.makedirs(OUT, exist_ok=True)
    splash()
    splash(scan_y=132)
    motion()
    motion(contact=True)
    wave()
    zones()
    setup()
    print("wrote cyd-splash-render.png, cyd-boot-scan-render.png, cyd-motion-render.png, cyd-contact-render.png, "
          "cyd-wave-render.png, cyd-zones-render.png, cyd-setup-render.png")
