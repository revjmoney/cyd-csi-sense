#!/usr/bin/env python3
# CYD-CSI-SENSE by JMSCNC, Copyright (C) 2026 Rev. J. Money / JMSCNC (jmscnc.com).
# SPDX-License-Identifier: GPL-3.0-or-later; keep this attribution (GPLv3 section 7(b), see NOTICE.md).
"""Project include graph check: header cycles, file cycles and module cycles.

Modules are file stems (foo.h + foo.cpp = foo); csi_dsp_impl folds into csi_dsp, font5x7
into bitbit, app_config / csi_config* into config. Only #include "..." edges inside src/ and
include/ count. Prints Ca / Ce / I per module and exits 1 if any cycle is found.
Usage: python3 tools/include_graph.py [repo root]
"""
import os, re, sys
from collections import defaultdict

root = sys.argv[1] if len(sys.argv) > 1 else os.path.join(os.path.dirname(__file__), "..")
files = {}   # repo-relative path -> absolute path
byname = {}  # basename -> repo-relative path (headers are unique by name)
for d in ("src", "include"):
    for dp, _, fs in os.walk(os.path.join(root, d)):
        for f in fs:
            if f.endswith((".h", ".hpp", ".cpp")):
                rel = os.path.relpath(os.path.join(dp, f), root)
                files[rel] = os.path.join(dp, f)
                byname.setdefault(f, rel)

def module(f):
    stem = os.path.splitext(os.path.basename(f))[0]
    if stem == "csi_dsp_impl": return "csi_dsp"
    if stem == "font5x7": return "bitbit"
    if stem in ("app_config",) or stem.startswith("csi_config"): return "config"
    if stem == "web_index_gz": return "web_index"
    if stem == "main":
        return os.path.basename(os.path.dirname(files[f])) + "_main"
    return stem

fedges = defaultdict(set)
for f, p in files.items():
    for line in open(p, encoding="utf-8", errors="replace"):
        m = re.match(r'\s*#\s*include\s+"([^"]+)"', line)
        if m:
            inc = byname.get(os.path.basename(m.group(1)))
            if inc and inc != f: fedges[f].add(inc)

def sccs(nodes, edges):
    idx, low, st, on, out, n = {}, {}, [], set(), [], [0]
    sys.setrecursionlimit(10000)
    def visit(v):
        idx[v] = low[v] = n[0]; n[0] += 1; st.append(v); on.add(v)
        for w in edges.get(v, ()):
            if w not in idx: visit(w); low[v] = min(low[v], low[w])
            elif w in on: low[v] = min(low[v], idx[w])
        if low[v] == idx[v]:
            c = []
            while True:
                w = st.pop(); on.discard(w); c.append(w)
                if w == v: break
            out.append(c)
    for v in nodes:
        if v not in idx: visit(v)
    return [c for c in out if len(c) > 1 or v in edges.get(c[0], ())]

hdr = {f for f in files if f.endswith((".h", ".hpp"))}
hedges = {f: {g for g in fedges[f] if g in hdr} for f in hdr}
medges = defaultdict(set)
for f, gs in fedges.items():
    for g in gs:
        a, b = module(f), module(g)
        if a != b: medges[a].add(b)
mods = sorted({module(f) for f in files})

hc = [c for c in sccs(sorted(hdr), hedges) if len(c) > 1]
fc = [c for c in sccs(sorted(files), fedges) if len(c) > 1]
mc = [c for c in sccs(mods, medges) if len(c) > 1]
ca = defaultdict(int)
for a, bs in medges.items():
    for b in bs: ca[b] += 1
print("module            Ca  Ce     I  depends on")
for m in sorted(mods, key=lambda m: (-(len(medges[m]) / ((ca[m] + len(medges[m])) or 1)), m)):
    ce = len(medges[m]); tot = ca[m] + ce
    print(f"{m:16} {ca[m]:3} {ce:3}  {ce / tot if tot else 0:4.2f}  {', '.join(sorted(medges[m]))}")
print(f"\nheader cycles: {len(hc)}  file cycles: {len(fc)}  module cycles: {len(mc)}")
for c in hc + fc + mc: print("  cycle:", " <-> ".join(sorted(c)))
sys.exit(1 if (hc or fc or mc) else 0)
