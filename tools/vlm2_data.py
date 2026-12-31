"""VLM-2's own data out of a Nuon player's firmware -> Private\\VLM2\\vlm2.dat, the game file we ship.

python -I tools/vlm2_data.py [firmware dump] [out]     (defaults: Private/VLM2/vlm2.bin, .../vlm2.dat)

What goes in: the effect bank (Jeff Minter's: 152 effects' records and programs, colours, textures, shapes), the small
number tables its renderer routines load, the analysis' band presets. What stays out: the rest of the player's
firmware, and the eleven renderer routines' Nuon code inside the bank (blanked: ours is native and never reads it).
Offsets inside the bank stay as they are.

The file: "VLM2DATA", then big-endian words: format (1), flags (1 = the 2002 renderer), the bank's size, the bands'
size; 16 bytes of version text; then bank + bands as raw deflate. Read by src/vlm2_firmware.cpp."""
import os
import struct
import sys
import zlib

ROOT = os.path.abspath(os.path.join(os.path.dirname(os.path.abspath(__file__)), '..'))
VERSION, PE, BANK, BANDS = b'3.1.43.89', 0x50000, 0x8062644C, 0x806614AC   # the RCA DRC480N's flash dump
IRAM = 0x20300000


def sections(d):
    count, opt = struct.unpack_from('>H', d, PE + 2)[0], struct.unpack_from('>H', d, PE + 16)[0]
    for i in range(count):
        s = PE + 20 + opt + i * 44
        addr, _, size, ptr = struct.unpack_from('>4I', d, s + 8)
        if ptr and size:
            x = d[PE + ptr:PE + ptr + size]
            yield addr, zlib.decompressobj(-15).decompress(x) if struct.unpack_from('>I', d, s + 40)[0] & 0x10000 else x


def main():
    src = sys.argv[1] if len(sys.argv) > 1 else os.path.join(ROOT, 'Private', 'VLM2', 'vlm2.bin')
    out = sys.argv[2] if len(sys.argv) > 2 else os.path.join(ROOT, 'Private', 'VLM2', 'vlm2.dat')
    d = open(src, 'rb').read()
    if struct.unpack_from('>H', d, PE)[0] != 0x0120 or VERSION not in b''.join(x for _, x in sections(d)):
        sys.exit(f'{src}: not the RCA DRC480N\'s firmware {VERSION.decode()}')
    bank = bands = None
    for addr, x in sections(d):
        if addr <= BANK < addr + len(x):
            bank = bytearray(x[BANK - addr:])
        if addr <= BANDS < addr + len(x):
            bands = x[BANDS - addr:BANDS - addr + 0x208]
    u = lambda o: struct.unpack_from('>I', bank, o)[0]
    entry, keep = u(0x10), []
    first = len(bank)
    while u(entry + 4) == IRAM:   # the load table: code offset, to, size, 0, data offset, to, size, 0
        first = min(first, u(entry), u(entry + 16))
        keep.append((u(entry + 16), u(entry + 16) + u(entry + 24)))
        entry += 32
    end = max(e for _, e in keep)
    clean = bytearray(end)
    clean[:first] = bank[:first]
    for a, e in keep:
        clean[a:e] = bank[a:e]
    z = zlib.compressobj(9, zlib.DEFLATED, -15)
    body = z.compress(bytes(clean) + bands) + z.flush()
    with open(out, 'wb') as f:
        f.write(b'VLM2DATA' + struct.pack('>4I', 1, 1, len(clean), len(bands)) + VERSION.ljust(16, b'\0') + body)
    print(f'{out}: {os.path.getsize(out)} bytes; bank {len(clean)} of {len(bank)}, {len(keep)} routines\' code left out')


if __name__ == '__main__':
    main()
