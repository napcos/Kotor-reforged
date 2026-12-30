#!/usr/bin/env python3
"""Find the code and the relocations of swkotor.exe, for SRW.

The program has no relocation table, and SRW only converts code it is told about.
This follows the code from the entry point and from known function addresses, adds
jump tables and code addresses held in data, and writes into the output folder:

  relocations.csv              every address in code and data, with its target
  global_aliases.sci           functions that no relocation leads to
  fixup_interpret_as_code.sci  targets of relocations that are code
  fixup_do_not_interpret_as_code.sci  targets of relocations that are tables
  report.json                  counts, and what remains unexplained

Usage: analyze.py swkotor.exe OUTDIR [--seeds hints/functions.txt] [--data hints/data.txt]
                  [--numbers hints/numbers.txt]
Needs capstone. Nothing it writes may be published except the counts.
"""
import argparse, bisect, collections, hashlib, json, pathlib, struct, sys
import capstone
from capstone import x86_const as X

VERSIONS = {
    "9c10e0450a6eeca417e036e3cde7474fed1f0a92aab018446d156944dea91435": "GOG 1.03",
}
BITWISE = {"and", "or", "xor", "test"}


class Image:
    def __init__(self, path):
        d = self.raw = pathlib.Path(path).read_bytes()
        pe = struct.unpack_from("<I", d, 60)[0]
        if d[:2] != b"MZ" or d[pe:pe + 4] != b"PE\0\0":
            sys.exit("not a PE file")
        count, optsize = struct.unpack_from("<H", d, pe + 6)[0], struct.unpack_from("<H", d, pe + 20)[0]
        o = pe + 24
        self.base = struct.unpack_from("<I", d, o + 28)[0]
        self.entry = self.base + struct.unpack_from("<I", d, o + 16)[0]
        # (imports are at the end of .rdata, followed by their names)
        # directories whose contents hold no plain addresses: imports and the IAT
        self.skip = [(self.base + r, self.base + r + s) for r, s in
                     (struct.unpack_from("<II", d, o + 96 + 8 * i) for i in (1, 12)) if s]
        self.sections = {}
        for i in range(count):
            h = o + optsize + 40 * i
            name = d[h:h + 8].rstrip(b"\0").decode()
            vs, va, rs, rp = struct.unpack_from("<IIII", d, h + 8)
            self.sections[name] = (self.base + va, max(vs, rs), d[rp:rp + min(vs, rs)])
        self.lo, size, self.text = self.sections[".text"]
        self.hi = self.lo + len(self.text)
        s = self.sections[".data"]
        self.end = s[0] + s[1]
        rdata = self.sections[".rdata"]
        self.skip = [(b, rdata[0] + rdata[1] if b > rdata[0] else e) for b, e in self.skip]
        self.numbers = set()

    def is_code(self, a):
        return self.lo <= a < self.hi

    def dword(self, a):
        for start, _, data in self.sections.values():
            if start <= a and a + 4 <= start + len(data):
                return struct.unpack_from("<I", data, a - start)[0]
        return None


def looks_like_text(data, off):
    """The end of a string such as "...ned" reads as an address in .text (41xxxx to 73xxxx)."""
    def printable(b):
        return all(32 <= c < 127 for c in b)
    return data[off + 3] == 0 and printable(data[off:off + 3])


class Analysis:
    def __init__(self, image):
        self.im = image
        self.md = capstone.Cs(capstone.CS_ARCH_X86, capstone.CS_MODE_32)
        self.md.detail = True
        n = len(image.text)
        self.start = bytearray(n)      # 1 where an instruction starts
        self.used = bytearray(n)       # 1 code, 2 table
        self.relocs = {}               # address of the dword: target
        self.immediates, self.texts, self.odd, self.seeds = set(), set(), {}, set()
        self.suspect = []              # small constants that look like addresses
        self.calls, self.reached = set(), set()
        self.displaced = {}            # table address whose first entry is not real
        self.tables = {}               # address: number of entries
        self.pending_tables = {}
        self.conflicts, self.bad = [], []

    def explore(self, seeds):
        todo = [a for a in seeds]
        text, lo = self.im.text, self.im.lo
        while todo:
            a = todo.pop()
            if not self.im.is_code(a) or self.start[a - lo]:
                continue
            if self.used[a - lo]:
                self.conflicts.append(a)
                continue
            done = False
            while not done:
                last = None
                for i in self.md.disasm(text[a - lo:a - lo + 512], a):
                    p = i.address - lo
                    if self.start[p]:
                        done = True
                        break
                    if any(self.used[p:p + i.size]):
                        self.conflicts.append(i.address)
                        done = True
                        break
                    self.start[p] = 1
                    self.used[p:p + i.size] = b"\1" * i.size
                    last = i
                    done = self.visit(i, todo)
                    if done:
                        break
                if last is None and not done:
                    self.bad.append(a)
                    break
                if last is not None:
                    a = last.address + last.size
                    if not self.im.is_code(a):
                        break

    def visit(self, i, todo):
        """Note what one instruction refers to. True when the code does not go on after it."""
        im, ops = self.im, i.operands
        branch = any(g in i.groups for g in (X.X86_GRP_JUMP, X.X86_GRP_CALL))
        if branch and ops and ops[0].type == X.X86_OP_IMM:
            t = ops[0].imm & 0xffffffff
            todo.append(t)
            if i.id == X.X86_INS_CALL:
                self.calls.add(t)
            self.reached.add(t)
        else:
            for size, off, kind in ((i.disp_size, i.disp_offset, "disp"), (i.imm_size, i.imm_offset, "imm")):
                if size != 4 or not off:
                    continue
                v = struct.unpack_from("<I", i.bytes, off)[0]
                if im.lo <= v < im.end:
                    if kind == "imm" and i.mnemonic in BITWISE:
                        self.suspect.append((i.address, v, i.mnemonic))
                        continue
                    self.relocs[i.address + off] = v
                    if kind == "imm":
                        self.immediates.add(i.address + off)
            if i.id == X.X86_INS_JMP and ops[0].type == X.X86_OP_MEM and ops[0].mem.index \
                    and im.is_code(ops[0].mem.disp & 0xffffffff):
                self.pending_tables[ops[0].mem.disp & 0xffffffff] = i.address
        return i.id in (X.X86_INS_JMP, X.X86_INS_RET, X.X86_INS_RETF, X.X86_INS_INT3, X.X86_INS_HLT)

    def read_tables(self):
        """Jump tables lie in .text. An entry leads near the jump; the table ends at code or another table."""
        new, lo = [], self.im.lo
        for table, jump in sorted(self.pending_tables.items()):   # grows below: next round
            n = self.tables.get(table, 0)
            a = table + 4 * n
            while a + 4 <= self.im.hi and not any(self.used[a - lo:a - lo + 4]):
                if n and a in self.pending_tables:
                    break
                v = self.im.dword(a)
                if not self.im.is_code(v) or abs(v - jump) > 0x10000 or self.used[v - lo] == 2:
                    break
                if self.used[v - lo] == 1 and not self.start[v - lo]:
                    break
                self.used[a - lo:a - lo + 4] = b"\2" * 4
                self.relocs[a] = v
                new.append(v)
                n += 1
                a += 4
            self.tables[table] = n
            # memcpy counts some of its tables downwards: entries lie before the address
            a = table - 4
            while not any(self.used[a - lo:a - lo + 4]) and self.im.is_code(v := self.im.dword(a)) \
                    and abs(v - jump) < 0x400 and self.used[v - lo] != 2:
                self.used[a - lo:a - lo + 4] = b"\2" * 4
                self.relocs[a] = v
                new.append(v)
                a -= 4
            # ... and never uses entry 0 of others, whose place is taken by code
            if not n and a == table - 4 and self.used[table - lo] == 1 and self.used[a - lo] == 1 \
                    and table not in self.displaced:
                self.displaced[table] = 4
                self.pending_tables.setdefault(table + 4, jump)
        return new

    def scan_data(self):
        """Code addresses in .rdata and .data: vtables, exception tables, callbacks."""
        found, lo = {}, self.im.lo
        for name in (".rdata", ".data"):
            start, _, data = self.im.sections[name]
            for off in range(0, len(data) - 3, 4):
                a = start + off
                if a in self.im.numbers or any(b <= a < e for b, e in self.im.skip):
                    continue
                v = struct.unpack_from("<I", data, off)[0]
                if not self.im.lo <= v < self.im.end:
                    continue
                if not self.im.is_code(v):
                    self.relocs[a] = v
                    continue
                p = v - lo
                if a in self.relocs:
                    continue
                if off >= 4 and looks_like_text(data, off) and all(32 <= c < 127 for c in data[off - 4:off]):
                    self.texts.add(a)       # the end of a longer text
                    continue
                if v not in self.calls and looks_like_text(data, off) and not self.after_function(v) \
                        and not self.in_vtable(data, off, v):
                    self.texts.add(a)
                    continue
                if self.start[p]:
                    self.relocs[a] = v
                    if v not in self.calls and v not in self.seeds and not self.after_function(v) \
                            and not self.in_scope_table(data, off):
                        self.odd[a] = v         # check these by hand: hints/numbers.txt for the wrong ones
                elif not self.used[p]:
                    found[a] = v
        return found

    def in_vtable(self, data, off, v):
        """A real address such as 453E20 (" >E") stands next to other addresses, not next to text."""
        if data[off - 8:off] == b"\xff\xff\xff\xff\0\0\0\0":
            return True         # a __finally block in the table of a function with __try
        for o in (off - 4, off + 4):
            if v % 16 == 0 and 0 <= o <= len(data) - 4:
                w = struct.unpack_from("<I", data, o)[0]
                if self.im.is_code(w) and self.start[w - self.im.lo] and not looks_like_text(data, o):
                    return True
        return False

    def in_scope_table(self, data, off):
        """Tables of functions with __try: level around it (-1 for none), filter or 0, handler."""
        if off < 8 or off + 8 > len(data):
            return False
        b, a, _, c = struct.unpack_from("<iiii", data, off - 8)
        near = lambda x: self.im.is_code(x) and self.start[x - self.im.lo]
        return -1 <= b < 16 and (a == 0 or near(a)) or -1 <= a < 16 and near(c)

    def exception_tables(self):
        """MSVC C++ exception tables: the cleanup code and catch blocks they lead to."""
        start, _, data = self.im.sections[".rdata"]
        rd, funcs, count = self.im.dword, set(), 0

        def pointer(a):
            v = rd(a)
            if v and self.im.is_code(v):
                self.relocs[a] = v
                funcs.add(v)

        for off in range(0, len(data) - 28, 4):
            magic, states, unwind, tries, trymap = struct.unpack_from("<IIIII", data, off)
            if magic != 0x19930520 or states > 10000 or tries > 1000:
                continue
            count += 1
            for i in range(states if unwind else 0):
                pointer(unwind + 8 * i + 4)
            for i in range(tries if trymap else 0):
                handlers, table = rd(trymap + 20 * i + 12), rd(trymap + 20 * i + 16)
                for j in range(handlers):
                    pointer(table + 16 * j + 12)
        return funcs, count

    def scope_tables(self):
        """Tables of the functions with __try: push size; push table; call __SEH_prolog. The filter of
        an entry can look like text (705a75 is "uZp"), so read them by their form."""
        im, funcs, count = self.im, set(), 0
        prolog = im.text.find(bytes.fromhex("68588470006 4a100000000".replace(" ", "")))
        if prolog < 0:
            return funcs, count
        prolog += im.lo
        for p in range(5, len(im.text) - 5):
            if im.text[p] != 0xe8 or im.lo + p + 5 + struct.unpack_from("<i", im.text, p + 1)[0] != prolog or im.text[p - 5] != 0x68:
                continue
            table, n = struct.unpack_from("<I", im.text, p - 4)[0], 0
            count += 1
            while True:
                level, test, handler = (im.dword(table + 12 * n + 4 * k) for k in range(3))
                if not (level == 0xffffffff or level < n) or not im.is_code(handler) or test and not im.is_code(test):
                    break
                for k, v in ((1, test), (2, handler)):
                    if v:
                        self.relocs[table + 12 * n + 4 * k] = v
                        funcs.add(v)
                n += 1
            if not n:
                sys.exit("cannot read the exception table at %x" % table)
        return funcs, count

    def after_function(self, v):
        """Padding or a return right before it, and not a short text such as "pth" in the data."""
        p = v - self.im.lo
        return v % 16 == 0 and self.im.text[p - 1] in (0x90, 0xcc, 0xc3)

    def plausible(self, v):
        """Is this the start of a function: after padding, after the end of known code, or push ebp; mov ebp, esp?"""
        p = v - self.im.lo
        return self.im.text[p:p + 3] == b"\x55\x8b\xec" or v % 16 == 0 or p == 0 or self.im.text[p - 1] in (0x90, 0xcc, 0xc3) or bool(self.used[p - 1])

    def gaps(self):
        out, n, p = [], len(self.used), 0
        while p < n:
            if self.used[p]:
                p += 1
                continue
            q = self.used.find(b"\1", p)
            r = self.used.find(b"\2", p)
            q = min(x if x >= 0 else n for x in (q, r))
            out.append((p, q))
            p = q
        return out


def main():
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument("exe"); ap.add_argument("outdir"); ap.add_argument("--seeds"); ap.add_argument("--data"); ap.add_argument("--numbers")
    args = ap.parse_args()
    im = Image(args.exe)
    digest = hashlib.sha256(im.raw).hexdigest()
    if digest not in VERSIONS:
        sys.exit("unknown swkotor.exe (SHA-256 %s); supported: %s" % (digest, ", ".join(VERSIONS.values())))
    an = Analysis(im)
    seeds = [im.entry]
    if args.seeds:
        seeds += [int(l.split()[0], 16) for l in open(args.seeds) if l.strip() and l[0] != "#"]
    if args.numbers:
        im.numbers = {int(l.split()[0], 16) for l in open(args.numbers) if l.strip() and l[0] != "#"}
    for line in open(args.data) if args.data else ():
        if line.strip() and line[0] != "#":
            a, b = (int(x, 16) for x in line.split()[:2])
            an.used[a - im.lo:b - im.lo] = b"\2" * (b - a)
            for p in range(a, b, 4):
                if im.lo <= im.dword(p) < im.end:
                    an.relocs[p] = im.dword(p)
    seedset = {s for s in seeds if im.is_code(s)}
    an.seeds = seedset
    an.explore(seeds)
    from_data, eh_count = an.exception_tables()
    eh_code = len(from_data)
    scope_code, scope_count = an.scope_tables()
    from_data |= scope_code
    an.explore(sorted(from_data))
    while True:
        new = an.read_tables()
        if new:                 # all tables first: data must not be mistaken for code
            an.explore(new)
            continue
        cand = {v for v in an.scan_data().values() if an.plausible(v)}
        cand |= {an.relocs[a] for a in an.immediates
                 if im.is_code(v := an.relocs[a]) and not an.used[v - im.lo] and v not in an.pending_tables
                 and an.plausible(v)}
        cand = {v for v in cand if not an.used[v - im.lo]}
        from_data |= cand
        before = sum(an.start)
        an.explore(sorted(cand))
        if sum(an.start) == before:
            break
    left = an.scan_data()
    # 5000000 or 7200000 are numbers: an immediate never points into the middle of an instruction
    numbers = sorted(a for a, v in an.relocs.items()
                     if a in an.immediates and im.is_code(v) and an.used[v - im.lo] == 1 and not an.start[v - im.lo])
    for a in numbers:
        del an.relocs[a]

    # what is left over in .text
    padding = unknown = 0
    unknown_list = []
    for p, q in an.gaps():
        b = im.text[p:q]
        if not b.strip(b"\x90\xcc\0") or q - p < 16 and bytes(b) in PAD_CACHE:
            padding += q - p
        else:
            unknown += q - p
            unknown_list.append((im.lo + p, q - p))

    out = pathlib.Path(args.outdir); out.mkdir(parents=True, exist_ok=True)
    with open(out / "relocations.csv", "w") as f:
        for a, v in sorted(an.relocs.items()):
            f.write("0x%x,0x%x,\n" % (a, v))
    funcs = sorted(a for a in seedset | an.calls | from_data if im.is_code(a) and an.start[a - im.lo])
    with open(out / "global_aliases.sci", "w") as f:
        for a in funcs:
            f.write("loc_%X,%s\n" % (a, "program_entry" if a == im.entry else "fn_%X" % a))
    (out / "code_map.bin").write_bytes(an.start)     # 1 where an instruction starts
    with open(out / "displaced_labels.sci", "w") as f:
        f.writelines("loc_%X,%d\n" % x for x in sorted(an.displaced.items()))
    targets = {v for v in an.relocs.values() if im.is_code(v)}
    for name, wanted in (("fixup_interpret_as_code.sci", 1), ("fixup_do_not_interpret_as_code.sci", 0)):
        with open(out / name, "w") as f:
            f.writelines("loc_%X\n" % v for v in sorted(targets) if an.start[v - im.lo] == wanted)
    # an address that the code uses, and that is neither code nor a table, must be a mistake
    tables = {v for a, v in an.relocs.items() if a not in an.immediates}
    lost = sorted(v for v in targets if not an.used[v - im.lo] and v not in tables)
    midcode = sorted({v for v in an.relocs.values() if im.is_code(v) and an.used[v - im.lo] == 1 and not an.start[v - im.lo]})
    rep = {
        "version": VERSIONS[digest], "instructions": sum(an.start), "text": len(im.text),
        "code_bytes": an.used.count(1), "table_bytes": an.used.count(2), "padding_bytes": padding,
        "unknown_bytes": unknown, "functions": len(funcs), "jump_tables": len(an.tables), "exception_tables": eh_count,
        "exception_code": eh_code, "try_tables": scope_count, "try_code": len(scope_code),
        "relocations": len(an.relocs), "to_code": sum(im.is_code(v) for v in an.relocs.values()),
        "suspect_constants": len(an.suspect), "conflicts": len(an.conflicts), "undecodable": len(an.bad),
        "mid_instruction_targets": len(midcode), "lost_targets": len(lost), "lost_list": ["%x" % v for v in lost], "numbers": len(numbers), "texts": len(an.texts), "odd_pointers": len(an.odd), "unexplained_data_pointers": len(left),
        "unknown_list": [["%x" % a, n] for a, n in sorted(unknown_list, key=lambda x: -x[1])[:200]],
        "branch_conflicts": ["%x" % a for a in sorted(set(an.conflicts) & an.reached)], "conflict_list": ["%x" % a for a in an.conflicts[:200]], "bad_list": ["%x" % a for a in an.bad[:200]],
        "number_list": ["%x" % a for a in numbers], "text_list": ["%x" % a for a in sorted(an.texts)], "odd_list": [["%x" % a, "%x" % v] for a, v in sorted(an.odd.items())], "mid_list": ["%x" % a for a in midcode[:200]],
        "left_list": [["%x" % a, "%x" % v] for a, v in list(left.items())[:200]],
        "suspect_list": [["%x" % a, "%x" % v, m] for a, v, m in an.suspect[:200]],
    }
    (out / "report.json").write_text(json.dumps(rep, indent=1))
    for k, v in rep.items():
        if not isinstance(v, list):
            print("%-28s %s" % (k, v))


# fillers that linkers and assemblers put between functions
PAD_CACHE = {bytes.fromhex(h) for h in (
    "8bff", "8d4900", "8d642400", "8d9b00000000", "8da42400000000", "8da4240000000090", "8d490090",
    "8bc0", "8d6d00", "8d9b0000000090", "8da424000000008bff", "8d9b000000008bff")}

if __name__ == "__main__":
    main()
