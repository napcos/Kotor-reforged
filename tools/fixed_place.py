#!/usr/bin/env python3
"""Reserves the addresses of the game's data inside our own Windows program.

The converted game keeps its data at 0x400000-0x836000. Windows (and above all Wine) may put something else there
before our program runs. The program itself is loaded first, at 0x400000 because it is linked for that address: this adds to it an
empty section that covers the area. The sections of the program begin after it (see CMakeLists.txt).

    fixed_place.py PROGRAM.EXE END
"""
import struct
import sys

name, end = sys.argv[1], int(sys.argv[2], 16)
d = bytearray(open(name, 'rb').read())
pe = struct.unpack_from('<I', d, 0x3c)[0]
count, = struct.unpack_from('<H', d, pe + 6)
optional, = struct.unpack_from('<H', d, pe + 20)
table = pe + 24 + optional
base, = struct.unpack_from('<Q', d, pe + 24 + 24)
headers, = struct.unpack_from('<I', d, pe + 24 + 60)
if d[table:table + 5] == b'.game':
    sys.exit()
first, = struct.unpack_from('<I', d, table + 12)
if base + first != end:
    sys.exit('the first section is at %x, not at %x' % (base + first, end))
if table + 40 * (count + 1) > headers:
    sys.exit('no room for another section')
entry = struct.pack('<8sIIIIIIHHI', b'.game', first - 0x1000, 0x1000, 0, 0, 0, 0, 0, 0, 0xc0000080)   # empty, read and write
d[table:table + 40 * (count + 1)] = entry + d[table:table + 40 * count]
struct.pack_into('<H', d, pe + 6, count + 1)
struct.pack_into('<II', d, pe + 12, 0, 0)       # the table of symbols counts sections: drop it
struct.pack_into('<I', d, pe + 24 + 64, 0)      # no checksum
open(name, 'wb').write(d)
