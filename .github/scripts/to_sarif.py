#!/usr/bin/env python3
# CYD-CSI-SENSE by JMSCNC, Copyright (C) 2026 Rev. J. Money / JMSCNC (jmscnc.com). GPL-3.0-or-later, see NOTICE.md.
"""Convert 'file:line:col: severity: message [rule]' lines (clang-tidy, or cppcheck run with that
--template) into SARIF 2.1.0 for GitHub code scanning. Also prints a per-rule / per-severity summary.

Usage: to_sarif.py TOOL_NAME INPUT.txt OUTPUT.sarif [--root DIR]
"""
import json, os, re, sys
from collections import Counter

LINE = re.compile(r"^(?P<file>[^:\s][^:]*):(?P<line>\d+):(?P<col>\d+): (?P<sev>[a-zA-Z]+): (?P<msg>.*?)(?: \[(?P<rule>[^\]]+)\])?$")
LEVEL = {"error": "error", "warning": "warning", "style": "note", "performance": "note",
         "portability": "note", "information": "note", "note": "note"}


def main():
    a = sys.argv[1:]
    root = os.getcwd()
    if "--root" in a:
        i = a.index("--root")
        root = os.path.abspath(a[i + 1])
        a = a[:i] + a[i + 2:]
    tool, src, dst = a
    results, seen, rules = [], set(), {}
    for raw in open(src, errors="replace"):
        m = LINE.match(raw.rstrip("\n"))
        if not m or m["sev"] == "note":
            continue
        path = os.path.relpath(os.path.abspath(m["file"]), root)
        if path.startswith("..") or not path.startswith(("src/", "include/", "test/")):
            continue  # framework / toolchain headers
        key = (path, m["line"], m["col"], m["rule"], m["msg"])
        if key in seen:
            continue
        seen.add(key)
        rule = (m["rule"] or "unknown").split(",")[0]
        rules.setdefault(rule, {"id": rule, "shortDescription": {"text": rule}})
        results.append({
            "ruleId": rule,
            "level": LEVEL.get(m["sev"], "warning"),
            "message": {"text": "%s (%s)" % (m["msg"], m["sev"])},
            "properties": {"severity": m["sev"]},
            "locations": [{"physicalLocation": {
                "artifactLocation": {"uri": path, "uriBaseId": "%SRCROOT%"},
                "region": {"startLine": int(m["line"]), "startColumn": max(1, int(m["col"]))}}}],
        })
    sarif = {"$schema": "https://json.schemastore.org/sarif-2.1.0.json", "version": "2.1.0",
             "runs": [{"tool": {"driver": {"name": tool, "rules": list(rules.values())}}, "results": results}]}
    json.dump(sarif, open(dst, "w"), indent=1)
    sev = Counter(r["properties"]["severity"] for r in results)
    rc = Counter(r["ruleId"] for r in results)
    print("%s: %d findings in project code  %s" % (tool, len(results), dict(sev)))
    for k, v in rc.most_common():
        print("  %5d  %s" % (v, k))
    summ = os.environ.get("GITHUB_STEP_SUMMARY")
    if summ:
        with open(summ, "a") as f:
            f.write("### %s: %d findings\n\n| severity | count |\n|---|---:|\n" % (tool, len(results)))
            for k, v in sev.most_common():
                f.write("| %s | %d |\n" % (k, v))
            f.write("\n| rule | count |\n|---|---:|\n")
            for k, v in rc.most_common(25):
                f.write("| `%s` | %d |\n" % (k, v))
            f.write("\n")


if __name__ == "__main__":
    main()
