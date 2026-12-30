#!/usr/bin/env python3
"""Pack the linked program into kotor.img, which the runtime loads on Linux and on Windows.

Usage: pack.py FOLDER
The file is made from the game: never publish it. Layout, little endian: "KOTORIMG", then
text address and size, .rdata address and size, .data address and size, entry address,
number of imports, number of functions; the three contents; the import names, each ended by
a zero; and for each function its new and its original address, sorted.
"""
import argparse, os, pathlib, re, struct, subprocess

ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
ap.add_argument("folder", type=pathlib.Path)
folder = ap.parse_args().folder
symbols = {}
for line in subprocess.run(["llvm-nm" if os.name == "nt" or "KOTOR_LLVM" in os.environ else "nm", folder / "kotor.elf"], check=True, stdout=subprocess.PIPE, text=True).stdout.splitlines():
    value, _, name = line.split(None, 2)
    symbols[name] = int(value, 16)
# llvm-nm takes the end of names like _BinkWait@4 for a version and drops it
full = {n.split("@")[0]: n for n in re.findall(r"^extern (_\w+@\d+)$", (folder / "inc" / "extern.inc").read_text(), re.M)}
imports = sorted((v, full.get(n, n)) for n, v in symbols.items() if 0x20000000 <= v < 0x20010000)
assert [v for v, _ in imports] == [0x20000000 + 16 * i for i in range(len(imports))]
functions = sorted((v, int(n[4:], 16)) for n, v in symbols.items() if n.startswith("loc_") and 0x10000000 <= v < 0x20000000
                   and all(c in "0123456789ABCDEF" for c in n[4:]))
text, rdata, data = ((folder / (n + ".bin")).read_bytes() for n in ("text", "rdata", "data"))
with open(folder / "kotor.img", "wb") as f:
    f.write(b"KOTORIMG" + struct.pack("<9I", 0x10000000, len(text), 0x73d5a4, len(rdata), 0x78d000, len(data),
                                      symbols["loc_6FB38D"], len(imports), len(functions)))
    f.write(text + rdata + data + b"".join(n.encode() + b"\0" for _, n in imports))
    f.write(b"".join(struct.pack("<2I", *x) for x in functions))
print("kotor.img: %d imports, %d labels" % (len(imports), len(functions)))
