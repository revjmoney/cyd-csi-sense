#!/usr/bin/env python3
# CYD-CSI-SENSE by JMSCNC, Copyright (C) 2026 Rev. J. Money / JMSCNC (jmscnc.com). GPL-3.0-or-later, see NOTICE.md.
"""Turn PlatformIO's xtensa-gcc compile_commands.json into one clang-tidy can parse.

Usage: clang_compiledb.py IN.json [IN2.json ...] -o OUT_DIR/compile_commands.json

* keeps only project sources (src/), de-duplicated by file (first env wins)
* swaps xtensa-esp32-elf-g++ for clang++ on a 32-bit target, drops gcc-only flags
* adds the xtensa toolchain's own libstdc++/newlib include dirs (asked from the gcc itself)
  so the Arduino-ESP32 / ESP-IDF headers resolve the same way they do for the real build
"""
import json, os, re, shlex, subprocess, sys

GCC_ONLY = {
    "-mlongcalls", "-mtext-section-literals", "-fstrict-volatile-bitfields", "-freorder-blocks",
    "-fno-jump-tables", "-fno-tree-switch-conversion", "-Wno-frame-address", "-fno-rtti",
    "-Wno-error=unused-but-set-variable", "-fexceptions", "-ggdb", "-fstack-protector",
    "-Wno-old-style-declaration", "-mfix-esp32-psram-cache-issue",
}
GCC_ONLY_PREFIX = ("-mfix-esp32", "-fno-tree", "-Wno-error=")


def gcc_includes(gcc):
    out = subprocess.run([gcc, "-std=gnu++17", "-E", "-x", "c++", "-", "-v"], input="",
                         capture_output=True, text=True).stderr
    inc, on = [], False
    for line in out.splitlines():
        if line.startswith("#include <...>"):
            on = True
            continue
        if line.startswith("End of search"):
            break
        if on:
            p = os.path.normpath(line.strip())
            # gcc's own builtin headers (stddef, stdarg, intrinsics) are replaced by clang's
            if re.search(r"/lib/gcc/xtensa-esp32-elf/[^/]+/include(-fixed)?$", p):
                continue
            inc.append(p)
    return inc


def convert(entries, root):
    seen, out = set(), []
    for e in entries:
        f = e["file"]
        absf = os.path.normpath(os.path.join(e.get("directory", root), f))
        rel = os.path.relpath(absf, root)
        if not rel.startswith("src" + os.sep) or rel in seen:
            continue
        seen.add(rel)
        args = e.get("arguments") or shlex.split(e["command"])
        gcc = args[0]
        new = ["clang++", "--target=i686-unknown-none-elf", "-nostdlibinc",
               "-D__XTENSA__=1", "-D__xtensa__=1", "-Wno-unknown-warning-option", "-Wno-unknown-attributes"]
        skip = False
        for i, a in enumerate(args[1:], 1):
            if skip:
                skip = False
                continue
            if a == "-o":
                skip = True
                continue
            if a == "-c" or a in GCC_ONLY or a.startswith(GCC_ONLY_PREFIX):
                continue
            if a.endswith((".cpp", ".c", ".cc")) and os.path.normpath(os.path.join(e.get("directory", root), a)) == absf:
                continue
            new.append(a)
        for inc in gcc_includes(gcc) if os.path.exists(gcc) else []:
            new += ["-isystem", inc]
        new += ["-c", absf]
        out.append({"directory": e.get("directory", root), "file": absf, "arguments": new})
    return out


def main():
    argv = sys.argv[1:]
    if "-o" not in argv:
        sys.exit(__doc__)
    i = argv.index("-o")
    dst, ins = argv[i + 1], argv[:i] + argv[i + 2:]
    root = os.getcwd()
    entries = []
    for p in ins:
        entries += json.load(open(p))
    res = convert(entries, root)
    os.makedirs(os.path.dirname(os.path.abspath(dst)), exist_ok=True)
    json.dump(res, open(dst, "w"), indent=1)
    print("clang_compiledb: %d project translation units -> %s" % (len(res), dst))


if __name__ == "__main__":
    main()
