#!/usr/bin/env python3
# CYD-CSI-SENSE by JMSCNC, Copyright (C) 2026 Rev. J. Money / JMSCNC (jmscnc.com).
# SPDX-License-Identifier: GPL-3.0-or-later; keep this attribution (GPLv3 section 7(b), see NOTICE.md).
"""Render the tripwire stick-figure sequence from the firmware code (not a reimplementation).

Writes, all labelled as RENDERS not photos:
  docs/media/tripwire-stickman-render.gif
  docs/media/tripwire-stickman-render.mp4          (upscaled, LCD grid + scanlines)
  docs/media/tripwire-stickman-strip-render.png
  docs/media/tripwire-stickman-render.png          (one mid-catch still, framed)
"""
import os
import shutil
import subprocess
import sys

from PIL import Image, ImageDraw, ImageFont

ROOT = os.path.abspath(os.path.join(os.path.dirname(__file__), ".."))
OUT = os.path.join(ROOT, "docs", "media")
FRAME_DIR = os.path.join(ROOT, "tools", "out", "tripwire-frames")
BIN = os.path.join(ROOT, "test", "host", "build", "render_tripwire")
SRC = [
    os.path.join(ROOT, "tools", "render_tripwire.cpp"),
    os.path.join(ROOT, "src", "common", "bitbit.cpp"),
    os.path.join(ROOT, "src", "common", "tripwire_anim.cpp"),
]

AMBER, DIM, BLK = (255, 140, 0), (120, 66, 0), (0, 0, 0)
MONO = "/usr/share/fonts/truetype/dejavu/DejaVuSansMono.ttf"


def font(sz):
    try:
        return ImageFont.truetype(MONO, sz)
    except OSError:
        return ImageFont.load_default()


def compile_renderer():
    os.makedirs(os.path.dirname(BIN), exist_ok=True)
    cxx = os.environ.get("CXX") or shutil.which("g++") or shutil.which("clang++")
    if not cxx:
        sys.exit("no C++ compiler")
    cmd = [cxx, "-std=gnu++17", "-O2", "-Wall", "-Wextra",
           "-I" + os.path.join(ROOT, "src", "common"), *SRC, "-o", BIN, "-lm"]
    print("compile:", " ".join(cmd))
    subprocess.check_call(cmd)


def colorize(im, phase, grid=False):
    """1-bit PBM -> amber phosphor on black, 2x, scanlines, optional LCD grid."""
    im = im.convert("1")
    w, h = im.size
    out = Image.new("RGB", (w * 2, h * 2), BLK)
    px = im.load()
    op = out.load()
    for y in range(h):
        dim = ((y + phase) & 1) != 0
        col = DIM if dim else AMBER
        for x in range(w):
            # PBM: 1 = black. Our framebuffer sets that bit for a lit pixel.
            # PIL mode 1 therefore gives 0 (black) for lit, 255 (white) for unlit.
            if px[x, y] != 0:
                continue
            for dy in range(2):
                for dx in range(2):
                    op[x * 2 + dx, y * 2 + dy] = col
            if grid:
                # thin dark grid on the right/bottom of each logical pixel
                op[x * 2 + 1, y * 2] = tuple(c * 2 // 3 for c in col)
                op[x * 2, y * 2 + 1] = tuple(c * 2 // 3 for c in col)
                op[x * 2 + 1, y * 2 + 1] = tuple(c // 2 for c in col)
    return out


def framed(im, label, name):
    pad, foot = 20, 50
    out = Image.new("RGB", (im.width + pad * 2, im.height + pad + foot), BLK)
    out.paste(im, (pad, pad))
    d = ImageDraw.Draw(out)
    d.rectangle([pad - 1, pad - 1, pad + im.width, pad + im.height], outline=(60, 40, 10))
    d.text((pad, im.height + pad + 10), label, fill=DIM, font=font(13))
    d.text((out.width - pad, im.height + pad + 9), "JMSCNC", fill=AMBER, font=font(15), anchor="ra")
    path = os.path.join(OUT, name)
    out.save(path)
    print("wrote", name, out.size)
    return out


def main():
    os.makedirs(OUT, exist_ok=True)
    compile_renderer()
    shutil.rmtree(FRAME_DIR, ignore_errors=True)
    os.makedirs(FRAME_DIR, exist_ok=True)
    out = subprocess.check_output([BIN, FRAME_DIR], text=True)
    print(out.strip())
    parts = dict(zip(out.split()[0::2], out.split()[1::2]))
    n, fps = int(parts["frames"]), int(parts["fps"])

    frames = []
    for i in range(n):
        pbm = Image.open(os.path.join(FRAME_DIR, f"frame_{i:04d}.pbm"))
        frames.append(colorize(pbm, phase=i % 2, grid=True))

    # GIF at native 320x240 (2x of 160x120) with scanlines + LCD grid
    gif_path = os.path.join(OUT, "tripwire-stickman-render.gif")
    dur = int(round(1000 / fps))
    frames[0].save(gif_path, save_all=True, append_images=frames[1:], duration=dur, loop=0)
    print("wrote tripwire-stickman-render.gif", "frames", n, "dur", dur)

    # Still: a mid-catch frame, framed
    still_i = min(int(2.5 * fps), n - 1)  # ~2500 ms, stumble + bowed string
    framed(frames[still_i],
           "stickman RENDER, not a photo",
           "tripwire-stickman-render.png")

    # Frame strip: walk, contact, bow, stumble, TRIPPED in, a mid word, EL WARNO, wrapped phrase
    # Pick indices spread across the period, plus known scene times.
    # walk, contact, bow, stumble, TRIPPED, ACHTUNG!, ¡INTRUSO!, DE LA ALARMO, snap
    # hold mid for word i is 3720 + i*1080 ms; snap mid is past 15360
    picks_ms = [500, 1400, 1900, 2500, 3720, 8040, 11280, 14520, 15610]
    picks = []
    for ms in picks_ms:
        i = min(int(ms * fps / 1000), n - 1)
        if i not in picks:
            picks.append(i)
    strip_frames = [frames[i] for i in picks]
    w, h = strip_frames[0].size
    nf = len(strip_frames)
    strip = Image.new("RGB", (w * nf + 16 * (nf + 1), h + 70), BLK)
    for i, fr in enumerate(strip_frames):
        strip.paste(fr, (16 + i * (w + 16), 16))
    d = ImageDraw.Draw(strip)
    d.text((16, h + 28),
           "CYD-CSI-SENSE · tripwire stickman frames · layout RENDER, not a photo. "
           "Walk, catch, stumble, alert words with transitions.",
           fill=DIM, font=font(13))
    d.text((strip.width - 16, h + 27), "JMSCNC", fill=AMBER, font=font(15), anchor="ra")
    strip_path = os.path.join(OUT, "tripwire-stickman-strip-render.png")
    strip.save(strip_path)
    print("wrote tripwire-stickman-strip-render.png", "frames", picks)

    # Upscaled MP4: 4x the 320x240 panel with nearest-neighbour, caption bar
    cap_h = 48
    up = []
    for i, fr in enumerate(frames):
        big = fr.resize((fr.width * 2, fr.height * 2), Image.Resampling.NEAREST)
        canvas = Image.new("RGB", (big.width, big.height + cap_h), BLK)
        canvas.paste(big, (0, 0))
        d = ImageDraw.Draw(canvas)
        d.text((12, big.height + 14),
               "stickman RENDER, not a photo",
               fill=DIM, font=font(16))
        d.text((canvas.width - 12, big.height + 12), "JMSCNC", fill=AMBER, font=font(18), anchor="ra")
        up.append(canvas)
    tmp = os.path.join(FRAME_DIR, "mp4")
    os.makedirs(tmp, exist_ok=True)
    for i, im in enumerate(up):
        im.save(os.path.join(tmp, f"u_{i:04d}.png"))
    mp4 = os.path.join(OUT, "tripwire-stickman-render.mp4")
    cmd = [
        "ffmpeg", "-y", "-loglevel", "error",
        "-framerate", str(fps),
        "-i", os.path.join(tmp, "u_%04d.png"),
        "-c:v", "libx264", "-pix_fmt", "yuv420p", "-crf", "18",
        "-movflags", "+faststart",
        mp4,
    ]
    subprocess.check_call(cmd)
    print("wrote tripwire-stickman-render.mp4", up[0].size)

    # leave the PBM dir for debugging but it's under tools/out (gitignored)
    print("done")


if __name__ == "__main__":
    main()
