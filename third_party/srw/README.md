# SRW (static recompiler for Windows programs)

Copied from <https://github.com/M-HT/SR>, directory `SRW`, commit `ac690ddf3010bc3d2c875cb1b5e8da4f53a8d5b3`, by Roman Pauer.

- Included: the source without the optional Judy containers, and the parts of udis86 1.7.2 that SRW compiles.
- `README-upstream.md` is the original readme.
- License: SRW is MIT (see the header of each file), also offered under GPLv2+ and LGPLv2.1+. udis86 is BSD (see the header of each file).

## Local changes

`SR_defs.h`
- `OUTPUT_TYPE` is `OUT_X64`.

`SR_full_x64_instr.c`
- Added `cmpsd` and `cmpsw` as string instructions.
- Added the SSE, SSE2 and x87 instructions that the C library of the game uses; they pass unchanged except for the stack register.
- `jecxz` becomes a short jump over a near one, because its target can be too far.
- Fix: `mov fs:[...], esp` stored the 64-bit `esp` instead of the stack register of the program (`r11d`).
- Fix: the SSE2 `movsd` and `cmpsd` were written as the string instructions of the same name.
- Fix: of more than 15 `push` or `pop` instructions in a row, only the last 15 were written.
