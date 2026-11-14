#!/usr/bin/env python3
# CYD-CSI-SENSE by JMSCNC, Copyright (C) 2026 Rev. J. Money / JMSCNC (jmscnc.com).
# SPDX-License-Identifier: GPL-3.0-or-later; keep this attribution (GPLv3 section 7(b), see NOTICE.md).
"""PC mock-up of two CYD screens (boot splash, MOTION) using the same coordinates and colours as
src/cyd/ui.cpp, so the layout can be shown before hardware photos exist. A RENDER, not a photo;
fonts differ from the panel's bitmap fonts. Values shown are DEMO values."""
import math
import os

from PIL import Image, ImageDraw, ImageFont

OUT = os.path.join(os.path.dirname(__file__), "..", "docs", "media")
BG, PANEL, AMBER, GOLD, GREEN, DIM, WHITE = (10, 10, 10), (24, 22, 18), (255, 184, 0), (242, 181, 46), (127, 255, 176), (110, 100, 80), (235, 235, 225)
MONO = "/usr/share/fonts/truetype/dejavu/DejaVuSansMono.ttf"
SANS = "/usr/share/fonts/truetype/dejavu/DejaVuSans.ttf"
S = 3  # scale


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
    out = Image.new("RGB", (im.width + 40, im.height + 70), (11, 11, 11))
    out.paste(im, (20, 20))
    d = ImageDraw.Draw(out)
    d.rectangle([19, 19, 20 + im.width, 20 + im.height], outline=(60, 55, 40))
    f = ImageFont.truetype(MONO, 14)
    d.text((20, im.height + 32), label, fill=DIM, font=f)
    fb = ImageFont.truetype(MONO, 16)
    d.text((out.width - 20, im.height + 31), "JMSCNC", fill=AMBER, font=fb, anchor="ra")
    out.save(os.path.join(OUT, name))


def splash():
    im, d = canvas()
    text(d, (8, 8), "JMSCNC", AMBER, font(MONO, 14))
    text(d, (312, 10), "v0.1.0", DIM, font(MONO, 7), "ra")
    text(d, (160, 74), "CYD-CSI-SENSE", AMBER, font(SANS, 20), "mm")
    text(d, (160, 100), "by JMSCNC", GOLD, font(SANS, 11), "mm")
    text(d, (160, 124), "Spin the stock. Read the signal.", GREEN, font(SANS, 11), "mm")
    for x in range(40, 280):
        t = (x - 40) / 240
        y = 150 + int(8 * math.sin(t * 18) * math.sin(t * math.pi))
        d.rectangle([x * S, y * S, x * S + S - 1, (y + 1) * S + S - 1], fill=GREEN)
    f = font(MONO, 6.4)
    text(d, (160, 176), "Copyright (C) 2026 Rev. J. Money / JMSCNC (jmscnc.com)", WHITE, f, "mm")
    text(d, (160, 190), "GPL-3.0-or-later, keep this attribution (see NOTICE.md)", DIM, f, "mm")
    text(d, (160, 206), "jmscnc.com  patreon.com/cw/jmscnc  x.com/stungod", DIM, f, "mm")
    text(d, (160, 218), "youtube.com/@revjmoney  buymeacoffee.com/revjmoney", DIM, f, "mm")
    text(d, (160, 231), "for use in your own home only", DIM, f, "mm")
    frame(im, "CYD-CSI-SENSE · CYD boot splash · layout RENDER from ui.cpp coords, not a photo", "cyd-splash-render.png")


def motion(contact=False):
    im, d = canvas()
    tabs = ["WAVE", "MOTION", "ZONES", "SETUP"]
    for i, t in enumerate(tabs):
        on = i == 1
        d.rectangle([i * 80 * S, 0, (i * 80 + 79) * S - 1, 24 * S - 1], fill=AMBER if on else PANEL)
        text(d, (i * 80 + 40, 13), t, BG if on else AMBER, font(SANS, 9), "mm")
    RED = (255, 70, 60)
    state, scol = ("MOVING", AMBER) if contact else ("STILL", GREEN)
    if contact:
        d.rectangle([0, 24 * S, 320 * S - 1, 40 * S - 1], fill=RED)
        text(d, (4, 28), "CONTACT  sig CLOSING ^", WHITE, font(MONO, 6.5))
        text(d, (316, 28), "HLP>CYD x2.4", WHITE, font(MONO, 6.5), "ra")
    else:
        text(d, (4, 28), "ROUTER ch6 HLP ok", DIM, font(MONO, 6.5))
        text(d, (316, 28), "STILL", GREEN, font(MONO, 6.5), "ra")
    y = 46
    text(d, (6, y), state, scol, font(SANS, 18))
    if contact:
        bx, by, bw, bh, c = 2, y - 4, 200, 30, 8
        for (x0, y0, x1, y1) in [(bx, by, bx + c, by), (bx, by, bx, by + c), (bx + bw - c, by, bx + bw, by), (bx + bw, by, bx + bw, by + c),
                                 (bx, by + bh, bx + c, by + bh), (bx, by + bh - c, bx, by + bh), (bx + bw - c, by + bh, bx + bw, by + bh),
                                 (bx + bw, by + bh - c, bx + bw, by + bh)]:
            d.line([x0 * S, y0 * S, x1 * S, y1 * S], fill=RED, width=S)
        text(d, (316, y + 4), "CONTACT CLOSING", RED, font(SANS, 9), "ra")
    text(d, (6, y + 28), "motion", DIM, font(SANS, 9))

    def bar(x, yy, w, h, frac, col, mark=None):
        d.rectangle([x * S, yy * S, (x + w) * S, (yy + h) * S], fill=PANEL)
        d.rectangle([x * S, yy * S, (x + int(w * frac)) * S, (yy + h) * S], fill=col)
        if mark is not None:
            d.rectangle([(x + int(w * mark)) * S, (yy - 2) * S, (x + int(w * mark)) * S + S, (yy + h + 2) * S], fill=WHITE)
    bar(60, y + 30, 250, 12, .85 if contact else .22, GREEN, .5)
    ly = y + 52
    demo = [("AP>CYD", 96, .21, .8), ("AP>HLP", 98, .17, .6), ("HLP>CYD", 100, .26, 1.05)]
    if contact:
        demo = [("AP>CYD", 96, .45, .9), ("AP>HLP", 98, .3, .7), ("HLP>CYD", 100, 1.0, 1.4)]
    for i, (n, r, m, dv) in enumerate(demo):
        text(d, (6, ly + i * 22), "%-7s %3d/s" % (n, r), AMBER, font(MONO, 6.5))
        bar(100, ly + i * 22, 100, 8, m, GREEN, .5)
        bar(210, ly + i * 22, 100, 8, dv / 2, GOLD if dv >= 1 else DIM, .5)
        if contact and n == "HLP>CYD":
            d.rectangle([4 * S, (ly + i * 22 - 2) * S, 96 * S, (ly + i * 22 + 10) * S], outline=RED, width=S)
    text(d, (100, ly + 66), "motion/thr      static change", DIM, font(MONO, 6.5))
    if contact:
        text(d, (6, ly + 82), "breathing --  (sit still ~25 s)", GREEN, font(SANS, 9))
        text(d, (6, ly + 100), "zone --", AMBER, font(SANS, 9))
        frame(im, "CYD-CSI-SENSE · CONTACT HUD · layout RENDER with DEMO values, not a photo", "cyd-contact-render.png")
        return
    text(d, (6, ly + 82), "breathing 15.8 /min (HLP>CYD)", GREEN, font(SANS, 9))
    text(d, (6, ly + 100), "zone COUCH 86%", AMBER, font(SANS, 9))
    frame(im, "CYD-CSI-SENSE · MOTION screen · layout RENDER with DEMO values, not a photo", "cyd-motion-render.png")


if __name__ == "__main__":
    os.makedirs(OUT, exist_ok=True)
    splash()
    motion()
    motion(contact=True)
    print("wrote cyd-splash-render.png, cyd-motion-render.png, cyd-contact-render.png")
