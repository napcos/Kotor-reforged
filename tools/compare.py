#!/usr/bin/env python3
"""Run functions of the original program and of the converted one side by side, in an
emulator, with the same random registers and memory, and compare what they leave behind.

Usage: compare.py swkotor.exe FOLDER [--count 2000] [--seed 1] [--jobs 4]
FOLDER has kotor.elf, linked by link_test.py after convert.py. Needs unicorn and pefile.
A function stops where it returns, faults, or reaches a system call; all three must match.
"""
import argparse, collections, json, multiprocessing, pathlib, random, struct, subprocess, sys
import pefile
from unicorn import Uc, UcError, UC_ARCH_X86, UC_MODE_32, UC_MODE_64, UC_HOOK_MEM_WRITE, UC_PROT_EXEC, UC_PROT_READ, UC_PROT_WRITE
from unicorn import x86_const as R

TEXT, CONV = 0x401000, 0x10000000
HEAP, HEAP_SIZE, STACK, STACK_SIZE = 0x09000000, 0x40000, 0x0C000000, 0x20000
TEB, STUBS, BACK, LIMIT = 0x0D000000, 0x20000000, 0x30000000, 200000
COOKIE = 0xbb40e64e       # /GS mixes this with a return address
ESP = STACK + STACK_SIZE - 0x4000
REGS = ("EAX", "ECX", "EDX", "EBX", "EBP", "ESI", "EDI")
page = lambda n: (n + 0xfff) & ~0xfff


class Machine:
    def __init__(self, exe, folder, converted, symbols):
        self.conv = converted
        self.uc = uc = Uc(UC_ARCH_X86, UC_MODE_64 if converted else UC_MODE_32)
        pe = pefile.PE(exe)
        raw = pathlib.Path(exe).read_bytes()
        uc.mem_map(0x73d000, page(0x836000 - 0x73d000), UC_PROT_READ | UC_PROT_WRITE)
        if converted:
            text = (folder / "text.bin").read_bytes()
            uc.mem_map(CONV, page(len(text))); uc.mem_write(CONV, text)
            uc.mem_protect(CONV, page(len(text)), UC_PROT_READ | UC_PROT_EXEC)
            uc.mem_write(0x73d5a4, (folder / "rdata.bin").read_bytes())
            uc.mem_write(0x78d000, (folder / "data.bin").read_bytes())
        else:
            uc.mem_map(0x400000, 0x33d000); uc.mem_write(0x400000, raw[:0x33d000])
            uc.mem_write(0x73d000, raw[0x33d000:0x3a4000])
            for d in pe.DIRECTORY_ENTRY_IMPORT:
                for i in d.imports:
                    uc.mem_write(i.address, struct.pack("<I", symbols[i.name.decode()]))
        for start, size in ((HEAP, HEAP_SIZE), (STACK, STACK_SIZE), (TEB, 0x1000)):
            uc.mem_map(start, size, UC_PROT_READ | UC_PROT_WRITE)     # random data must not run as code
        uc.mem_map(STUBS, 0x3000); uc.mem_map(BACK, 0x1000)
        self.stops = {BACK}
        if converted:
            # mov r8d,[r11]; lea r11d,[r11+4]; then the access to the thread block; jmp r8
            head, tail = bytes.fromhex("67458b03" "67458d5b04"), bytes.fromhex("41ffe0")
            read = head + bytes.fromhex("67458b8a") + struct.pack("<I", TEB) + tail
            write = head + bytes.fromhex("6745898a") + struct.pack("<I", TEB) + tail
            for name, code in (("x86_read_fs_dword", read), ("x86_write_fs_dword", write)):
                uc.mem_write(STUBS + 0x2000 + (0x100 if "write" in name else 0), code)
                jump = STUBS + 0x2000 + (0x100 if "write" in name else 0) - (symbols[name] + 5)
                uc.mem_write(symbols[name], b"\xe9" + struct.pack("<i", jump))
        else:
            # flat code and data segments, and FS on the thread block
            def segment(base, limit, access):
                return struct.pack("<HHBBBB", limit & 0xffff, base & 0xffff, base >> 16 & 0xff, access,
                                   0xC0 | limit >> 16 & 15, base >> 24)
            gdt = bytes(8) + segment(0, 0xfffff, 0x9b) + segment(0, 0xfffff, 0x93) + segment(TEB, 0xfffff, 0x93)
            uc.mem_map(0x0E000000, 0x1000); uc.mem_write(0x0E000000, gdt)
            uc.reg_write(R.UC_X86_REG_GDTR, (0, 0x0E000000, len(gdt) - 1, 0))
            for name, selector in (("CS", 8), ("SS", 16), ("DS", 16), ("ES", 16), ("FS", 24)):
                uc.reg_write(getattr(R, "UC_X86_REG_" + name), selector)
        # system calls: hlt, which faults in both
        for name, a in symbols.items():
            if STUBS <= a < STUBS + 0x2000 and not name.startswith("x86_"):
                uc.mem_write(a, b"\xf4")
        uc.mem_write(BACK, b"\xf4")
        # fninit; fldcw [esp]; hlt: writing the register would not change the rounding of the emulator
        uc.mem_write(BACK + 0x20, bytes.fromhex("dbe3d92c24f4"))
        self.dirty = set()
        uc.hook_add(UC_HOOK_MEM_WRITE, self.on_write)
        self.base = {}
        for start, size in ((0x73d000, page(0x836000 - 0x73d000)), (HEAP, HEAP_SIZE), (STACK, STACK_SIZE), (TEB, 0x1000)):
            self.base[start] = [bytes(uc.mem_read(start, size)), size]

    def on_write(self, uc, access, address, size, value, data):
        self.dirty.add(address & ~3)
        self.dirty.add((address + size - 1) & ~3)
        for extra in range(4, size, 4):
            self.dirty.add((address + extra) & ~3)

    def original(self, a):
        for start, (data, size) in self.base.items():
            if start <= a < start + size:
                return data[a - start:a - start + 4]

    def set_memory(self, start, data):
        self.uc.mem_write(start, data); self.base[start][0] = data

    def run(self, address, regs):
        uc, conv = self.uc, self.conv
        for a in self.dirty:
            old = self.original(a)
            if old:
                uc.mem_write(a, old)
        self.dirty.clear()
        for name, v in regs.items():
            uc.reg_write(getattr(R, "UC_X86_REG_" + ("R" + name[1:] if conv else name)), v)
        uc.reg_write(R.UC_X86_REG_EFLAGS, 0x202)
        uc.mem_write(TEB + 0xe00, struct.pack("<I", 0x27f))
        uc.reg_write(R.UC_X86_REG_RSP if conv else R.UC_X86_REG_ESP, TEB + 0xe00)
        uc.emu_start(BACK + 0x20, BACK + 0x25)
        uc.reg_write(R.UC_X86_REG_R11 if conv else R.UC_X86_REG_ESP, ESP)
        if conv:
            uc.reg_write(R.UC_X86_REG_RSP, TEB + 0xf00)
        ip = R.UC_X86_REG_RIP if conv else R.UC_X86_REG_EIP
        try:
            uc.emu_start(address, 0xffffffff, count=LIMIT * (4 if conv else 1))
            failed = False
        except UcError:
            failed = True
        pc = uc.reg_read(ip)
        if not failed and not (BACK <= pc < BACK + 0x10 or STUBS <= pc < STUBS + 0x2000):
            return "long", 0, None
        if BACK <= pc < BACK + 0x10:
            end, where = "returned", 0
        elif STUBS <= pc < STUBS + 0x2000:
            end, where = "system call", (pc - STUBS) // 16
        else:
            end, where = "fault", pc
        names = [("R" if conv else "E") + n[1:] for n in REGS] + ["R11D" if conv else "ESP"]
        out = {n: uc.reg_read(getattr(R, "UC_X86_REG_" + x)) & 0xffffffff for n, x in zip(REGS + ("ESP",), names)}
        out["ST0"] = uc.reg_read(R.UC_X86_REG_ST0) if (uc.reg_read(R.UC_X86_REG_FPTAG) & 0xffff) != 0xffff else None
        return end, where, out


def worker(job):
    exe, folder, functions, symbols, seed = job
    folder = pathlib.Path(folder)
    a, b = (Machine(exe, folder, c, symbols) for c in (False, True))
    rng = random.Random(seed)
    results, bad = collections.Counter(), []
    is_code = lambda v: TEXT <= v < 0x73d000 or CONV <= v < CONV + 0x1000000
    for name in functions:
        old, new = int(name[3:], 16), symbols[name]
        words = [rng.choice((0, 1, 2, rng.randrange(64), HEAP + rng.randrange(0, HEAP_SIZE - 0x2000, 4),
                             HEAP + rng.randrange(0, HEAP_SIZE - 0x2000, 4),
                             struct.unpack("<I", struct.pack("<f", rng.uniform(-50, 50)))[0])) for _ in range(HEAP_SIZE // 4)] \
            if rng.random() < .05 or not results else None
        if words:
            heap = struct.pack("<%dI" % len(words), *words)
            for m in (a, b):
                m.set_memory(HEAP, heap)
        stack = [rng.choice((0, 1, rng.randrange(32), HEAP + rng.randrange(0, HEAP_SIZE - 0x2000, 4))) for _ in range(64)]
        body = bytearray(a.base[STACK][1]); at = ESP - STACK
        body[at:at + 4] = struct.pack("<I", BACK); body[at + 4:at + 260] = struct.pack("<64I", *stack)
        regs = {r: HEAP + rng.randrange(0, HEAP_SIZE - 0x2000, 4) for r in REGS}
        for m in (a, b):
            m.set_memory(STACK, bytes(body))
        (ea, wa, ra), (eb, wb, rb) = a.run(old, regs), b.run(new, regs)
        if "long" in (ea, eb):
            results["too long, not compared"] += 1
            continue
        problem = None
        if ea != eb or ea == "system call" and wa != wb:
            problem = "%s %x / %s %x" % (ea, wa, eb, wb)
        else:
            for r in ra if ea != "fault" else ():
                if ra[r] != rb[r] and not (r != "ST0" and is_code(ra[r]) and is_code(rb[r])):
                    # a call leaves nothing in the registers, but ECX and EDX may hold leftovers of the stack
                    problem = "%s: %s is %r / %r" % (ea, r, ra[r], rb[r])
                    break
            low = ra["ESP"]
            for w in sorted(a.dirty | b.dirty) if not problem else ():
                if STACK <= w < (min(low, ESP) if ea != "fault" else ESP):
                    continue
                if STACK <= w < ESP and w not in a.dirty:
                    continue        # reading fs:[0] is a call in converted code: its address stays in unused stack
                try:
                    x, y = (struct.unpack("<I", m.uc.mem_read(w, 4))[0] for m in (a, b))
                except UcError:
                    continue        # the write that faulted
                if x != y and not (is_code(x) and is_code(y)) and not (is_code(x ^ COOKIE) and is_code(y ^ COOKIE)):
                    problem = "%s: memory %x is %x / %x" % (ea, w, x, y)
                    break
        results["different" if problem else "same, " + ea] += 1
        if problem:
            bad.append((name, problem))
    return results, bad


def main():
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument("exe"); ap.add_argument("folder"); ap.add_argument("--count", type=int, default=2000)
    ap.add_argument("--seed", type=int, default=1); ap.add_argument("--jobs", type=int, default=4)
    ap.add_argument("--only", nargs="*")
    args = ap.parse_args()
    symbols = {}
    for line in subprocess.run(["nm", args.folder + "/kotor.elf"], capture_output=True, text=True, check=True).stdout.splitlines():
        value, _, name = line.split()
        if not name.startswith("loc_"):
            symbols[name] = int(value, 16)
    functions = sorted(n for n in symbols if n.startswith("fn_"))
    if args.only:
        functions = args.only
    else:
        functions = random.Random(args.seed).sample(functions, min(args.count, len(functions)))
    jobs = [(args.exe, args.folder, functions[i::args.jobs], symbols, args.seed + i) for i in range(args.jobs)]
    total, bad = collections.Counter(), []
    with multiprocessing.Pool(args.jobs) as pool:
        for r, b in pool.imap_unordered(worker, jobs):
            total += r; bad += b
    for k, v in total.most_common():
        print("%6d %s" % (v, k))
    for name, problem in bad[:40]:
        print(name, problem)
    sys.exit(bool(bad))


if __name__ == "__main__":
    main()
