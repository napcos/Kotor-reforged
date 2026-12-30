#!/usr/bin/env python3
"""Link the converted program as ELF, for compare.py, and check its data.

The data stays at its original addresses and only the code moves, so .rdata and .data
must equal the original ones except where they hold the address of code.
Every import gets an address of its own that compare.py turns into a stop.

Usage: link_test.py swkotor.exe FOLDER
Needs ld, nm and objcopy; on Windows, where those know only PE files, ld.lld, llvm-nm and llvm-objcopy.
"""
import argparse, os, pathlib, struct, subprocess, sys

ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
ap.add_argument("exe", type=pathlib.Path); ap.add_argument("folder", type=pathlib.Path)
args = ap.parse_args()
LLVM = os.name == "nt" or "KOTOR_LLVM" in os.environ
LD, NM, OBJCOPY = ("ld.lld", "llvm-nm", "llvm-objcopy") if LLVM else ("ld", "nm", "objcopy")
run = lambda *a: subprocess.run(a, cwd=args.folder, check=True, stdout=subprocess.PIPE, text=True).stdout
raw = args.exe.read_bytes()

missing = sorted(line.split()[-1] for line in run(NM, "-u", "kotor.o").splitlines())
(args.folder / "test.ld").write_text(
    "SECTIONS{\n .text 0x10000000 : {*(.text)}\n .rdata 0x73d5a4 : SUBALIGN(4) {*(.rdata)}\n .data 0x78d000 : {*(.data)}\n}\n"
    + "".join('"%s" = 0x%x;\n' % (n, 0x20000000 + 16 * i) for i, n in enumerate(missing)))
run(LD, "-T", "test.ld", "-o", "kotor.elf", "kotor.o")

bad = 0
for name, start in (("text", 0), ("rdata", 0x33d5a4), ("data", 0x38d000)):
    run(OBJCOPY, "-O", "binary", "-j", "." + name, "kotor.elf", name + ".bin")
    new = (args.folder / (name + ".bin")).read_bytes()
    if name == "text":
        print("text: %d bytes, %d outside symbols" % (len(new), len(missing)))
        continue
    size = min(len(new), 0x17000) if name == "data" else len(new)
    old, code, other = raw[start:start + size], 0, 0
    for i in range(0, size - 3, 4):
        if old[i:i + 4] != new[i:i + 4]:
            if 0x401000 <= struct.unpack_from("<I", old, i)[0] < 0x73d000:
                code += 1
            else:
                other += 1
    other += any(new[size:])        # the rest of .data starts as zero
    bad += other
    print("%s: %d bytes, %d code addresses moved, %d other differences" % (name, len(new), code, other))
sys.exit(bool(bad))
