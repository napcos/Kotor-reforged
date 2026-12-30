#!/usr/bin/env python3
"""What the launcher runs to make kotor.img, in the packages that bring all the tools with them.

Usage: prepare.py swkotor.exe FOLDER
Writes "@ N" lines, N from 0 to 100. Ends with 3 for the encrypted program of Steam and 4 for one that is not GOG 1.03.
"""
import hashlib, os, pathlib, shutil, subprocess, sys, tempfile

GOG = "9c10e0450a6eeca417e036e3cde7474fed1f0a92aab018446d156944dea91435"
HERE = pathlib.Path(__file__).resolve().parent
PLACE = HERE.parent             # of the package: tools, hints, runtime/x64, bin
exe, folder = pathlib.Path(sys.argv[1]).resolve(), pathlib.Path(sys.argv[2]).resolve()

version = (PLACE / "version").read_text().strip() if (PLACE / "version").exists() else ""
image, stamp = folder / "kotor.img", folder / "kotor.img.version"

print("@ 0", flush=True)
data = exe.read_bytes()
if hashlib.sha256(data).hexdigest() != GOG:
    print("%s is not swkotor.exe of GOG 1.03" % exe)
    sys.exit(3 if b".bind\0\0\0" in data[:0x1000] else 4)
if version and image.exists() and stamp.exists() and stamp.read_text().strip() == version:
    print("already made\n@ 100", flush=True)
    sys.exit()
end = ".exe" if os.name == "nt" else ""
env = dict(os.environ, PYTHONDONTWRITEBYTECODE="1", PYTHONUTF8="1", PYTHONUNBUFFERED="1",
           KOTOR_SRW=str(PLACE / "bin" / ("srw" + end)), KOTOR_NASM=str(PLACE / "bin" / ("nasm" + end)))
flags = {"creationflags": subprocess.CREATE_NO_WINDOW} if os.name == "nt" else {}
# How far each step of convert.py begins
steps = {"finding code": 1, "converting": 20, "assembling": 28, "linking": 97, "done": 99}
folder.mkdir(parents=True, exist_ok=True)
with tempfile.TemporaryDirectory(prefix="kotor-", dir=folder, ignore_cleanup_errors=True) as work:
    run = subprocess.Popen([sys.executable, HERE / "convert.py", exe, work], env=env, stdout=subprocess.PIPE, stderr=subprocess.STDOUT, text=True, errors="replace", **flags)
    turn = 0
    for line in run.stdout:
        print(line, end="", flush=True)
        for name, n in steps.items():
            if "s] " + name in line:
                print("@ %d" % n, flush=True)
        if line.startswith("pass "):
            turn += 1
            print("@ %d" % min(28 + 17 * turn, 96), flush=True)
    if run.wait():
        sys.exit(1)
    # Beside the final name first, so that a half-written file never has it
    shutil.move(pathlib.Path(work) / "kotor.img", folder / "kotor.img.new")
stamp.unlink(missing_ok=True)
os.replace(folder / "kotor.img.new", image)
if version:
    stamp.write_text(version + "\n")
print("@ 100", flush=True)
