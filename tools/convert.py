#!/usr/bin/env python3
"""Convert swkotor.exe: find its code, run SRW, assemble, link, and pack it as kotor.img for the runtime.

Usage: convert.py swkotor.exe FOLDER
FOLDER is created if needed. It will hold code generated from the game: never publish it.
Needs nasm, and the Python modules capstone and pefile. SRW is compiled with gcc and g++, unless
KOTOR_SRW says where it is already; KOTOR_NASM can do the same for nasm.
"""
import argparse, concurrent.futures, os, pathlib, re, shutil, subprocess, sys, time
import pefile

ROOT = pathlib.Path(__file__).resolve().parent.parent
ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
ap.add_argument("exe", type=pathlib.Path); ap.add_argument("folder", type=pathlib.Path)
args = ap.parse_args()
exe, out = args.exe.resolve(), args.folder.resolve()
out.mkdir(parents=True, exist_ok=True)
start = time.time()


def step(text):
    print("[%3d s] %s" % (time.time() - start, text), flush=True)


def tool(name, *rest):
    subprocess.run([sys.executable, ROOT / "tools" / name, *rest], check=True)


def build_srw():
    step("building SRW")
    src, objects = ROOT / "third_party" / "srw", out / "srw"
    objects.mkdir(exist_ok=True)

    def compile_one(path):
        target = objects / (path.name + ".o")
        if not target.exists() or target.stat().st_mtime < path.stat().st_mtime:
            cpp = path.suffix == ".cpp"
            subprocess.run(["g++" if cpp else "gcc", *(["-std=c++20"] if cpp else []), "-O2", "-w", "-DHAVE_STRING_H=1",
                            "-I", src / "udis86-1.7.2", "-c", path, "-o", target], check=True)
        return target

    with concurrent.futures.ThreadPoolExecutor(4) as pool:
        built = list(pool.map(compile_one, [*src.glob("*.c"), *src.glob("*.cpp"), *(src / "udis86-1.7.2" / "libudis86").glob("*.c")]))
    subprocess.run(["g++", *built, "-o", objects / "srw"], check=True)
    return objects / "srw"


srw = os.environ.get("KOTOR_SRW") or build_srw()

step("finding code and addresses")
hints = ROOT / "hints"
tool("analyze.py", exe, out, "--seeds", hints / "functions.txt", "--data", hints / "data.txt",
     "--numbers", hints / "numbers.txt")

step("converting")
(out / "SR.cfg").write_text("esp_dword_aligned=yes\nebp_dword_aligned=no\n")
for old in out.glob("*.inc"):
    old.unlink()
with open(out / "srw.log", "w") as log:
    code = subprocess.run([srw, exe, "kotor.asm"], cwd=out, stdout=log, stderr=log).returncode
errors = [line for line in (out / "srw.log").read_text(errors="replace").splitlines() if "Error" in line]
if code or errors:
    sys.exit("SRW stopped with %d\n%s" % (code, "\n".join(errors[:20])))

# names that the code calls and does not define: the imports, and the helpers of the runtime
inc = out / "inc"
inc.mkdir(exist_ok=True)
for path in (ROOT / "runtime" / "x64").glob("*.inc"):
    shutil.copy(path, inc)
text = "\n".join(p.read_text() for p in out.glob("seg*.inc"))
used = set(re.findall(r"(?<![\w.])[A-Za-z_@?][\w@?$]*", re.sub(r";.*", "", text)))
imports = {i.name.decode() for d in pefile.PE(str(exe)).DIRECTORY_ENTRY_IMPORT for i in d.imports}
names = {n for n in imports if n in used or n.lstrip("_") in used}
for n in re.findall(r"^CALL ([A-Za-z_]\w*)$", text, re.M):
    if not n.startswith(("loc_", "fn_", "program_")) and not re.fullmatch(r"e?[a-ds][ixp]l?|r\d+d?", n):
        names.add(n)
(inc / "extern.inc").write_text("".join("extern %s\n" % n for n in sorted(names)))

step("assembling")
tool("assemble.py", out)
step("linking")
tool("link.py", exe, out)
step("done")
