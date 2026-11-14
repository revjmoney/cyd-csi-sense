#!/usr/bin/env python3
# CYD-CSI-SENSE by JMSCNC, Copyright (C) 2026 Rev. J. Money / JMSCNC (jmscnc.com).
# SPDX-License-Identifier: GPL-3.0-or-later; keep this attribution (GPLv3 section 7(b), see NOTICE.md).
"""Regenerates the diagrams and SIMULATED plots in docs/media/ (no hardware data here)."""
import math
import os
import random
import sys

import matplotlib
matplotlib.use("Agg")
import matplotlib.pyplot as plt  # noqa: E402
import numpy as np  # noqa: E402

sys.path.insert(0, os.path.dirname(__file__))
from csi_tool import brand, style  # noqa: E402

OUT = os.path.join(os.path.dirname(__file__), "..", "docs", "media")
AMBER, GOLD, GREEN, DIM = "#FFB800", "#F2B52E", "#7FFFB0", "#6e6450"
style(plt)


def architecture():
    fig, ax = plt.subplots(figsize=(11, 6.2))
    ax.set_xlim(0, 110)
    ax.set_ylim(0, 62)
    ax.axis("off")

    def box(x, y, w, h, title, lines, col=AMBER):
        ax.add_patch(plt.Rectangle((x, y), w, h, fill=True, fc="#18160f", ec=col, lw=1.6))
        ax.text(x + w / 2, y + h - 3, title, ha="center", va="top", color=col, fontsize=11, fontweight="bold")
        for i, l in enumerate(lines):
            ax.text(x + 1.5, y + h - 8 - i * 3.2, l, ha="left", va="top", color="#e8e6dc", fontsize=8)

    box(3, 40, 28, 18, "ROUTER / PHONE HOTSPOT", ["beacons ~10/s", "ping replies 50-100/s", "(none in STANDALONE)"], GOLD)
    box(3, 9, 30, 25, "HELPER ESP32", ["ESP-NOW tx 100/s", "pings the AP", "own CSI rx -> Hampel", "-> 10 Hz bins (26 nums)",
                                       "STANDALONE: soft-AP"])
    box(62, 6, 44, 50, "CYD  ESP32-2432S028R", ["CSI rx (promiscuous), MAC filter", "LLTF 52 subcarriers",
                                                "|H| / mean,  H[k+1]*conj(H[k])", "Hampel -> 10 Hz bins",
                                                "2 s moving std -> MOTION", "3 s profile vs empty -> STILL",
                                                "25.6 s FFT 0.1-0.5 Hz -> BREATH", "kNN on 78-dim -> ZONE",
                                                "touch UI + cyd-csi.local web", "fingerprints -> LittleFS"])

    def arrow(x0, y0, x1, y1, label, col=GREEN, dy=1.5, dx=0, ha="center"):
        ax.annotate("", xy=(x1, y1), xytext=(x0, y0), arrowprops=dict(arrowstyle="-|>", color=col, lw=1.8))
        ax.text((x0 + x1) / 2 + dx, (y0 + y1) / 2 + dy, label, ha=ha, color=col, fontsize=8.5)

    arrow(31, 50, 62, 48, "link 0  AP>CYD (CSI)")
    arrow(16, 40, 16, 34, "link 1  AP>HLP (CSI)", dy=-0.8, dx=1.5, ha="left")
    arrow(33, 22, 62, 22, "link 2  HLP>CYD (CSI)")
    arrow(33, 29, 62, 31, "ESP-NOW: link 1 features", AMBER)
    arrow(62, 15, 33, 15, "ESP-NOW cfg (+CYD tx)", "#a09880", dy=-3.2)
    brand(fig, "CYD-CSI-SENSE · architecture")
    fig.savefig(os.path.join(OUT, "architecture.png"), dpi=110, bbox_inches="tight")


def phase_demo():
    """SIMULATED: why raw phase is useless between two boards and what survives."""
    rng = random.Random(3)
    s = [x for x in range(-26, 27) if x != 0]
    H = [complex((18 + 5 * math.sin(k * .21)) * math.cos(.3 * math.sin(k * .15)),
                 (18 + 5 * math.sin(k * .21)) * math.sin(.3 * math.sin(k * .15))) for k in s]
    fig, axes = plt.subplots(1, 3, figsize=(13, 4))
    for _ in range(25):
        p0, sl, g = rng.uniform(0, 2 * math.pi), rng.uniform(-.15, .15), rng.uniform(.7, 1.4)
        pk = [h * g * complex(math.cos(p0 + sl * k), math.sin(p0 + sl * k)) for h, k in zip(H, s)]
        axes[0].plot(s, [math.atan2(z.imag, z.real) for z in pk], color=AMBER, alpha=.35, lw=.8)
        a = [abs(z) for z in pk]
        m = sum(a) / len(a)
        axes[1].plot(s, [x / m for x in a], color=GREEN, alpha=.35, lw=.8)
        z = [pk[i + 1] * pk[i].conjugate() for i in range(len(pk) - 1)]
        mean = sum(v / abs(v) for i, v in enumerate(z) if i != 25)  # 25 = the -1 -> +1 jump over DC
        mean /= abs(mean)
        axes[2].plot(s[:-1], [np.angle(v * mean.conjugate() ** (2 if i == 25 else 1)) for i, v in enumerate(z)],
                     color=GREEN, alpha=.35, lw=.8)
    axes[0].set_title("raw phase: random every packet")
    axes[1].set_title("amplitude / packet mean")
    axes[2].set_title("de-sloped adjacent phase diff")
    for ax in axes:
        ax.set_xlabel("subcarrier")
        ax.grid(True, lw=.3)
    brand(fig, "CYD-CSI-SENSE · SIMULATED: 25 packets, random PLL phase, STO slope, gain")
    fig.tight_layout(rect=(0, 0, 1, .93))
    fig.savefig(os.path.join(OUT, "sim-phase-cancel.png"), dpi=110)


def breathing_demo():
    """SIMULATED: spectrum the breathing estimator sees (same math as estimateBreathing)."""
    rng = np.random.default_rng(5)
    fs, n = 10.0, 256
    t = np.arange(n) / fs
    series = [1 + .004 * np.sin(2 * np.pi * .27 * t + k) + .003 * rng.standard_normal(n) for k in range(13)]
    pw = np.zeros(n // 2 + 1)
    w = np.hanning(n)
    for x in series:
        x = x - np.polyval(np.polyfit(np.arange(n), x, 1), np.arange(n))
        X = np.fft.rfft(x * w)
        pw += np.abs(X) ** 2 / np.sum((x * w) ** 2)
    f = np.fft.rfftfreq(n, 1 / fs)
    fig, ax = plt.subplots(figsize=(9, 3.6))
    ax.axvspan(.1, .5, color="#14462d", label="breathing band 0.1-0.5 Hz")
    ax.plot(f, pw, color=GREEN, lw=1.4)
    k = np.argmax(np.where((f >= .1) & (f <= .5), pw, 0))
    ax.annotate("%.1f /min" % (f[k] * 60), (f[k], pw[k]), xytext=(f[k] + .25, pw[k] * .8), color=AMBER,
                arrowprops=dict(arrowstyle="->", color=AMBER))
    ax.set_xlim(0, 1.5)
    ax.set_xlabel("Hz (25.6 s window, 13 bands summed)")
    ax.set_ylabel("power")
    ax.legend(loc="upper right", facecolor="#0b0b0b", edgecolor=DIM)
    brand(fig, "CYD-CSI-SENSE · SIMULATED breathing at 16.2/min in noise")
    fig.tight_layout(rect=(0, 0, 1, .92))
    fig.savefig(os.path.join(OUT, "sim-breathing-spectrum.png"), dpi=110)


if __name__ == "__main__":
    os.makedirs(OUT, exist_ok=True)
    architecture()
    phase_demo()
    breathing_demo()
    print("wrote architecture.png, sim-phase-cancel.png, sim-breathing-spectrum.png")
