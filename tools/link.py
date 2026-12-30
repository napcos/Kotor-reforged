#!/usr/bin/env python3
"""Link the assembled program, check its data, and pack it into kotor.img, which the runtime loads on Linux and on Windows.

Usage: link.py swkotor.exe FOLDER
The data stays at its original addresses and only the code moves, so .rdata and .data must equal the original
ones except where they hold the address of code. Every import gets an address of its own.

The file is made from the game: never publish it. Layout, little endian: "KOTORIMG", then
text address and size, .rdata address and size, .data address and size, entry address,
number of imports, number of functions; the three contents; the import names, each ended by
a zero; and for each function its new and its original address, sorted.
"""
import argparse, pathlib, struct, sys

ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
ap.add_argument("exe", type=pathlib.Path); ap.add_argument("folder", type=pathlib.Path)
args = ap.parse_args()
raw, obj = args.exe.read_bytes(), (args.folder / "kotor.o").read_bytes()
PLACES = {".text": 0x10000000, ".rdata": 0x73d5a4, ".data": 0x78d000}
IMPORTS = 0x20000000

# The object file that nasm made: ELF for x86-64
assert obj[:6] == b"\x7fELF\x02\x01" and struct.unpack_from("<HH", obj, 16) == (1, 62), "not an object file for x86-64"
table, = struct.unpack_from("<Q", obj, 40)
count, names_at = struct.unpack_from("<HH", obj, 60)
sections = [struct.unpack_from("<IIQQQQIIQQ", obj, table + 64 * i) for i in range(count)]


def string(section, at):
    start = sections[section][4] + at
    return obj[start:obj.index(b"\0", start)].decode()


contents, place = {}, {}
for i, (name, kind, _, _, offset, size, *_) in enumerate(sections):
    name = string(names_at, name)
    if name in PLACES and size:
        assert name not in contents and kind in (1, 8), name
        contents[name] = bytearray(obj[offset:offset + size]) if kind == 1 else bytearray(size)
        place[i] = PLACES[name]

symbols = next(s for s in sections if s[1] == 2)
listed = [(string(symbols[6], name), info, where, value) for name, info, _, where, value, _ in
          struct.iter_unpack("<IBBHQQ", obj[symbols[4]:symbols[4] + symbols[5]])]
imports = sorted({name for name, _, where, _ in listed if where == 0 and name})
address = {name: IMPORTS + 16 * i for i, name in enumerate(imports)}
values = [address.get(name, 0) if where == 0 else place.get(where, 0) + value if where < 0xff00 else value for name, _, where, value in listed]

for name, kind, _, _, offset, size, _, target, *_ in sections:
    if kind != 4 or target not in place:
        continue
    base, to = place[target], contents[string(names_at, sections[target][0])]
    for at, info, more in struct.iter_unpack("<QQq", obj[offset:offset + size]):
        value, how = values[info >> 32] + more, info & 0xffffffff
        if how in (2, 4):               # PC32, PLT32
            struct.pack_into("<i", to, at, value - base - at)
        elif how in (10, 11):           # 32, 32S
            struct.pack_into("<I", to, at, value)
        elif how == 1:                  # 64
            struct.pack_into("<Q", to, at, value)
        else:
            sys.exit("relocation of type %d" % how)

bad = 0
for name, start in ((".rdata", 0x33d5a4), (".data", 0x38d000)):
    new = contents[name]
    size = min(len(new), 0x17000) if name == ".data" else len(new)
    code = other = 0
    for i in range(0, size - 3, 4):
        if raw[start + i:start + i + 4] != new[i:i + 4]:
            if 0x401000 <= struct.unpack_from("<I", raw, start + i)[0] < 0x73d000:
                code += 1
            else:
                other += 1
    other += any(new[size:])            # the rest of .data starts as zero
    bad += other
    print("%s: %d bytes, %d code addresses moved, %d other differences" % (name, len(new), code, other))
if bad:
    sys.exit("the data is not the one of the original")

functions = sorted((value, int(name[4:], 16)) for (name, _, where, _), value in zip(listed, values)
                   if name.startswith("loc_") and place.get(where) == PLACES[".text"] and all(c in "0123456789ABCDEF" for c in name[4:]))
entry = next(value for (name, *_), value in zip(listed, values) if name == "loc_6FB38D")
text, rdata, data = (bytes(contents[n]) for n in PLACES)
with open(args.folder / "kotor.img", "wb") as f:
    f.write(b"KOTORIMG" + struct.pack("<9I", PLACES[".text"], len(text), PLACES[".rdata"], len(rdata), PLACES[".data"], len(data), entry, len(imports), len(functions)))
    f.write(text + rdata + data + b"".join(n.encode() + b"\0" for n in imports))
    f.write(b"".join(struct.pack("<2I", *x) for x in functions))
print("kotor.img: %d imports, %d labels" % (len(imports), len(functions)))
