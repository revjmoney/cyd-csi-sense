#!/usr/bin/env python3
# CYD-CSI-SENSE by JMSCNC, Copyright (C) 2026 Rev. J. Money / JMSCNC (jmscnc.com).
# SPDX-License-Identifier: GPL-3.0-or-later; keep this attribution (GPLv3 section 7(b), see NOTICE.md).
"""
Offline companion for CYD-CSI-SENSE.

  log    read the CYD (or helper) serial port and save it to a file
  plot   plot a log: per-link band amplitudes, motion, presence state, breathing
  raw    plot raw CSI_DATA lines (csv mode 2): amplitude waterfall per source MAC
  train  evaluate zone classification offline from labelled F lines
         (on the CYD: `label couch` over serial, stand there, `label` to stop)

Log line formats written by the CYD (921600 baud):
  F,ms,link,rssi,rate,motion,dev,b0..b12,p0..p12,label   10 Hz per link
  S,ms,state,level,bpm,zone,conf,drift,contact,trend,strength,link   1 Hz
  CSI_DATA,...,"[i0,r0,i1,r1,...]"                       raw (esp-csi layout)
"""
import argparse
import collections
import csv
import math
import sys
import time

NB = 13
LINKS = ["AP>CYD", "AP>HLP", "HLP>CYD"]


def read_lines(path):
    with open(path, "r", errors="replace") as f:
        for line in f:
            yield line.rstrip("\n")


def parse_log(path):
    feats = collections.defaultdict(list)  # link -> [(t, rssi, rate, motion, dev, bands, pds, label)]
    status = []
    for line in read_lines(path):
        if line.startswith("F,"):
            p = line.split(",")
            if len(p) < 7 + 2 * NB:
                continue
            try:
                t, link = int(p[1]) / 1000.0, int(p[2])
                vals = [float(x) for x in p[3:7]]
                bands = [float(x) for x in p[7:7 + NB]]
                pds = [float(x) for x in p[7 + NB:7 + 2 * NB]]
            except ValueError:
                continue
            label = p[7 + 2 * NB] if len(p) > 7 + 2 * NB else ""
            feats[link].append((t, *vals, bands, pds, label))
        elif line.startswith("S,"):
            p = line.split(",")
            if len(p) >= 8:
                try:
                    status.append((int(p[1]) / 1000.0, p[2], int(p[3]), float(p[4]), int(p[5]), float(p[6]), float(p[7])))
                except ValueError:
                    pass
    return feats, status


def cmd_log(a):
    import serial  # pyserial
    ser = serial.Serial(a.port, a.baud, timeout=1)
    if a.csv is not None:
        ser.write(("csv %d\n" % a.csv).encode())
    n = 0
    t0 = time.time()
    with open(a.out, "w") as f:
        try:
            while a.seconds <= 0 or time.time() - t0 < a.seconds:
                line = ser.readline().decode(errors="replace")
                if not line:
                    continue
                f.write(line)
                n += 1
                if n % 500 == 0:
                    print("\r%d lines" % n, end="", flush=True)
        except KeyboardInterrupt:
            pass
    print("\nsaved %d lines to %s" % (n, a.out))


def style(plt):
    plt.rcParams.update({"figure.facecolor": "#0b0b0b", "axes.facecolor": "#000000", "axes.edgecolor": "#6e6450",
                         "axes.labelcolor": "#e8e6dc", "xtick.color": "#a09880", "ytick.color": "#a09880",
                         "text.color": "#e8e6dc", "axes.titlecolor": "#FFB800", "font.family": "monospace",
                         "grid.color": "#2a261c"})


def brand(fig, tag):
    fig.text(0.99, 0.985, "JMSCNC", ha="right", va="top", color="#FFB800", fontsize=10, fontweight="bold")
    fig.text(0.01, 0.985, tag, ha="left", va="top", color="#6e6450", fontsize=8)


def cmd_plot(a):
    import matplotlib
    matplotlib.use("Agg")
    import matplotlib.pyplot as plt
    style(plt)
    feats, status = parse_log(a.log)
    if not feats:
        sys.exit("no F lines in %s (set csv mode 1 on the CYD)" % a.log)
    links = sorted(feats)
    fig, axes = plt.subplots(len(links) + 1, 1, figsize=(11, 2.4 * (len(links) + 1)), sharex=True)
    t0 = min(feats[l][0][0] for l in links)
    for ax, l in zip(axes, links):
        rows = feats[l]
        t = [r[0] - t0 for r in rows]
        for b in range(NB):
            ax.plot(t, [r[5][b] for r in rows], lw=0.6, color="#7FFFB0", alpha=0.25 + 0.05 * b)
        ax.set_ylabel("%s\namp bands" % (LINKS[l] if l < 3 else l))
        ax2 = ax.twinx()
        ax2.plot(t, [r[3] for r in rows], color="#FFB800", lw=1)
        ax2.set_ylabel("motion", color="#FFB800")
        ax.grid(True, lw=0.3)
    ax = axes[-1]
    if status:
        st = {"NO SIGNAL": 0, "CALIBRATING": 1, "EMPTY": 2, "STILL": 3, "MOVING": 4}
        ax.step([s[0] - t0 for s in status], [st.get(s[1], 0) for s in status], color="#FFB800", where="post")
        ax.set_yticks(range(len(st)))
        ax.set_yticklabels(list(st))
        bpm = [(s[0] - t0, s[3]) for s in status if s[3] > 0]
        if bpm:
            ax3 = ax.twinx()
            ax3.plot(*zip(*bpm), "o", ms=2, color="#7FFFB0")
            ax3.set_ylabel("breaths/min", color="#7FFFB0")
    ax.set_xlabel("seconds")
    brand(fig, a.tag)
    fig.tight_layout(rect=(0, 0, 1, 0.97))
    fig.savefig(a.out, dpi=110)
    print("wrote", a.out)


def lltf_amp(buf):
    """52 normalised amplitudes from an esp-csi raw buffer ([imag, real] int8 pairs, LLTF 0..31,-32..-1)."""
    out = []
    for s in list(range(-26, 0)) + list(range(1, 27)):
        i = s if s >= 0 else s + 64
        im, re = buf[2 * i], buf[2 * i + 1]
        out.append(math.hypot(re, im))
    m = sum(out) / len(out) or 1
    return [x / m for x in out]


def cmd_raw(a):
    import matplotlib
    matplotlib.use("Agg")
    import matplotlib.pyplot as plt
    import numpy as np
    style(plt)
    rows = collections.defaultdict(list)
    for line in read_lines(a.log):
        if not line.startswith("CSI_DATA"):
            continue
        try:
            head, data = line.split('"[')
            buf = [int(x) for x in data.rstrip(']"').split(",")]
            mac = head.split(",")[2]
        except ValueError:
            continue
        if len(buf) >= 128:
            rows[mac].append(lltf_amp(buf))
    if not rows:
        sys.exit("no CSI_DATA lines (set csv mode 2)")
    fig, axes = plt.subplots(1, len(rows), figsize=(5 * len(rows), 5), squeeze=False)
    for ax, (mac, r) in zip(axes[0], rows.items()):
        ax.imshow(np.array(r), aspect="auto", cmap="summer", vmin=0.2, vmax=1.8, interpolation="nearest")
        ax.set_title("source %d" % (list(rows).index(mac) + 1))  # no MACs in images
        ax.set_xlabel("subcarrier (-26..+26)")
        ax.set_ylabel("packet")
    brand(fig, a.tag)
    fig.tight_layout(rect=(0, 0, 1, 0.95))
    fig.savefig(a.out, dpi=110)
    print("wrote", a.out)


def cmd_train(a):
    import numpy as np
    feats, _ = parse_log(a.log)
    # 1 s windows per link, same as the CYD (mean of 10 bins), joined across links by time
    vecs = collections.defaultdict(list)
    for l, rows in feats.items():
        for i in range(10, len(rows), 10):
            w = rows[i - 10:i]
            lab = w[-1][7]
            if not lab or any(r[7] != lab for r in w):
                continue
            v = np.mean([r[5] + r[6] for r in w], axis=0)
            vecs[(lab, int(w[-1][0]))].append((l, v))
    X, y = [], []
    for (lab, _), parts in vecs.items():
        if len(parts) < len(feats):
            continue
        X.append(np.concatenate([v for _, v in sorted(parts, key=lambda p: p[0])]))
        y.append(lab)
    if len(set(y)) < 2:
        sys.exit("need labelled data for at least 2 zones (serial: `label couch` ... `label`)")
    X, y = np.array(X), np.array(y)
    labels = sorted(set(y))
    # pooled within-class std (as on the CYD)
    sd = np.sqrt(np.mean([np.var(X[y == c], axis=0) for c in labels], axis=0))
    sd = np.maximum(sd, 0.005)
    Z = X / sd
    # leave-one-out kNN (k=5) vs nearest centroid
    ok_knn = ok_nc = 0
    for i in range(len(Z)):
        m = np.ones(len(Z), bool)
        m[i] = False
        d = np.sqrt(np.mean((Z[m] - Z[i]) ** 2, axis=1))
        idx = np.argsort(d)[:5]
        votes = collections.Counter()
        for j in idx:
            votes[y[m][j]] += 1 / (d[j] + 1e-3)
        ok_knn += votes.most_common(1)[0][0] == y[i]
        cents = {c: Z[m][y[m] == c].mean(axis=0) for c in labels}
        nc = min(labels, key=lambda c: np.sqrt(np.mean((cents[c] - Z[i]) ** 2)))
        ok_nc += nc == y[i]
    print("windows: %d, zones: %s" % (len(Z), ", ".join("%s(%d)" % (c, (y == c).sum()) for c in labels)))
    print("leave-one-out accuracy  kNN k=5: %.1f%%   nearest centroid: %.1f%%" %
          (100 * ok_knn / len(Z), 100 * ok_nc / len(Z)))
    print("note: windows next to each other in time are correlated, so this is optimistic; "
          "record each zone twice at different times and test on the second pass.")


def main():
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    sub = ap.add_subparsers(dest="cmd", required=True)
    p = sub.add_parser("log")
    p.add_argument("port")
    p.add_argument("-o", "--out", default="csi_log.csv")
    p.add_argument("-b", "--baud", type=int, default=921600)
    p.add_argument("-s", "--seconds", type=float, default=0)
    p.add_argument("--csv", type=int, choices=[0, 1, 2])
    p.set_defaults(fn=cmd_log)
    for name, fn in (("plot", cmd_plot), ("raw", cmd_raw)):
        p = sub.add_parser(name)
        p.add_argument("log")
        p.add_argument("-o", "--out", default=name + ".png")
        p.add_argument("--tag", default="CYD-CSI-SENSE")
        p.set_defaults(fn=fn)
    p = sub.add_parser("train")
    p.add_argument("log")
    p.set_defaults(fn=cmd_train)
    a = ap.parse_args()
    a.fn(a)


if __name__ == "__main__":
    main()
