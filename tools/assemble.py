#!/usr/bin/env python3
"""Assemble what SRW wrote. Converted code is longer, so many short jumps no longer
reach their target: make those near and assemble again until none is left.

Usage: assemble.py FOLDER [-f elf64|win64] [-I INCLUDES]
"""
import argparse, collections, os, pathlib, re, subprocess, sys

ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
ap.add_argument("folder", type=pathlib.Path); ap.add_argument("-f", default="elf64"); ap.add_argument("-I", default="inc")
args = ap.parse_args()
for turn in range(10):
    run = subprocess.run([os.environ.get("KOTOR_NASM") or "nasm", "-f" + args.f, "-O1", "-w+orphan-labels", "-w-number-overflow",
                          "-i" + args.I.rstrip("/") + "/", "kotor.asm", "-o", "kotor.o"],
                         cwd=args.folder, stderr=subprocess.PIPE, text=True)
    far, other = collections.defaultdict(set), []
    for line in run.stderr.splitlines():
        m = re.match(r"([^:]+):(\d+): error: short jump is out of range", line)
        if m:
            far[m[1]].add(int(m[2]))
        else:
            other.append(line)
    print("pass %d: %d jumps too far, %d other messages" % (turn + 1, sum(map(len, far.values())), len(other)))
    if other:
        print("\n".join(other[:20]))
    if not far:
        sys.exit(run.returncode)
    for name, lines in far.items():
        path = args.folder / name
        text = path.read_text().split("\n")
        for n in lines:
            word, target = text[n - 1].split(None, 1)
            target = target.removeprefix("short ").strip()
            text[n - 1] = "jmp " + target if word == "jmp" else "%s near %s" % (word, target)
        path.write_text("\n".join(text))
sys.exit("still jumps out of range")
