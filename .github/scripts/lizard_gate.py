#!/usr/bin/env python3
# CYD-CSI-SENSE by JMSCNC, Copyright (C) 2026 Rev. J. Money / JMSCNC (jmscnc.com). GPL-3.0-or-later, see NOTICE.md.
"""Complexity gate: fail on any function with CCN > LIMIT that is not in the baseline.

Existing hot spots are listed in .github/lizard-baseline.txt (CSV: file,function,ccn; .txt because
.gitignore drops *.csv) and only
reported (a warning if one grew). Shrink or delete baseline rows as functions get split.

Usage: lizard_gate.py LIZARD.csv BASELINE.csv [--limit 30] [--write-baseline]
"""
import csv, os, sys

def load_lizard(p):
    out = {}
    for r in csv.reader(open(p)):
        # lizard --csv: NLOC,CCN,token,PARAM,length,location,file,function,long_name,start,end
        if len(r) < 11 or not r[1].isdigit():
            continue
        key = (os.path.normpath(r[6]), r[7])
        ccn = int(r[1])
        if ccn > out.get(key, (0,))[0]:
            out[key] = (ccn, int(r[9]), int(r[10]))
    return out

def main():
    a = sys.argv[1:]
    limit = 30
    if "--limit" in a:
        i = a.index("--limit"); limit = int(a[i + 1]); a = a[:i] + a[i + 2:]
    write = "--write-baseline" in a
    a = [x for x in a if x != "--write-baseline"]
    cur, base_p = load_lizard(a[0]), a[1]
    hot = {k: v for k, v in cur.items() if v[0] > limit}
    if write:
        with open(base_p, "w", newline="") as f:
            w = csv.writer(f)
            w.writerow(["file", "function", "ccn"])
            for (fn, name), v in sorted(hot.items(), key=lambda kv: -kv[1][0]):
                w.writerow([fn, name, v[0]])
        print("baseline written: %d functions with CCN > %d" % (len(hot), limit))
        return 0
    base = {}
    if os.path.exists(base_p):
        for r in csv.DictReader(open(base_p)):
            base[(os.path.normpath(r["file"]), r["function"])] = int(r["ccn"])
    new, grew, known = [], [], []
    for k, v in sorted(hot.items(), key=lambda kv: -kv[1][0]):
        if k not in base:
            new.append((k, v))
        elif v[0] > base[k]:
            grew.append((k, v, base[k]))
        else:
            known.append((k, v, base[k]))
    lines = ["### lizard complexity gate (CCN > %d)" % limit, ""]
    lines.append("%d functions over the limit: %d baseline, %d grew, **%d new**" % (len(hot), len(known), len(grew), len(new)))
    lines.append("")
    lines.append("| status | CCN | function | location |")
    lines.append("|---|---:|---|---|")
    for (fn, name), v in new:
        lines.append("| NEW | %d | `%s` | %s:%d |" % (v[0], name, fn, v[1]))
        print("::error file=%s,line=%d::new function over CCN %d: %s (CCN %d)" % (fn, v[1], limit, name, v[0]))
    for (fn, name), v, b in grew:
        lines.append("| grew (was %d) | %d | `%s` | %s:%d |" % (b, v[0], name, fn, v[1]))
        print("::warning file=%s,line=%d::baseline function grew: %s CCN %d -> %d" % (fn, v[1], name, b, v[0]))
    for (fn, name), v, b in known:
        lines.append("| baseline | %d | `%s` | %s:%d |" % (v[0], name, fn, v[1]))
    gone = [k for k in base if k not in hot]
    if gone:
        lines.append("")
        lines.append("Fixed since the baseline (delete these rows): " + ", ".join("`%s`" % n for _, n in gone))
    text = "\n".join(lines) + "\n"
    print(text)
    if os.environ.get("GITHUB_STEP_SUMMARY"):
        open(os.environ["GITHUB_STEP_SUMMARY"], "a").write(text)
    return 1 if new else 0

if __name__ == "__main__":
    sys.exit(main())
