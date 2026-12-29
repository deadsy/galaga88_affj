#!/usr/bin/env python3
"""Pack the Galaga '88 ROM zips into one blob for the emulator.

usage: mkroms.py <romdir> <set> <out.bin>

<set> is one of the sets in SETS below. Every file is checked against its
CRC32 (MAME's values). The blob layout is described by src/core/romblob.h:
a 64-byte header (magic, version, flags, region table) and the regions,
each at a 4 KB aligned offset.
"""
import struct
import sys
import zipfile
import zlib

# region ids (romblob.h)
R_MAIN, R_AUDIO, R_MCU, R_VOICE, R_MASK, R_CHR, R_OBJ = range(7)
NREGIONS = 7
FLAG_ROT270 = 1     # World sets: the monitor is mounted the other way up

COMMON = {
    # region: [(zip, file, crc, offset)]
    R_AUDIO: [("galaga88.zip", "g81_s0.bin", 0x164a3fdc, 0x00000),
              ("galaga88.zip", "g81_s1.bin", 0x16a4b784, 0x10000)],
    R_MCU:   [("galaga88.zip", "ns1-mcu.bin", 0xffb5c0bd, 0)],
    R_VOICE: [("galaga88.zip", "g81_v%d.bin" % i, c, i * 0x10000) for i, c in
              enumerate([0x86921dd4, 0x9c300e16, 0x5316b4b0, 0xdc077af4, 0xac0279a7, 0x014ddba1])],
    R_MASK:  [("galaga88.zip", "g8_chr-8.bin", 0x3862ed0a, 0)],
    R_CHR:   [("galaga88.zip", "g8_chr-%d.bin" % i, c, i * 0x20000) for i, c in
              enumerate([0x68559c78, 0x3dc0f93f, 0xdbf26f1f, 0xf5d6cac5])],
    R_OBJ:   [("galaga88.zip", "g8_obj-%d.bin" % i, c, i * 0x20000) for i, c in
              enumerate([0xd7112e3f, 0x680db8e7, 0x13c97512, 0x3ed3941b, 0x370ff4ad, 0xb0645169])],
}

# main program ROMs: 64 KB each, one per 512 KB slot of the 4 MB ROM space (slot n at 0x400000 + n * 0x80000)
MAIN_COMMON = [("galaga88.zip", "g81_p0.bin", 0x0f0778ca, 0),
               ("galaga88.zip", "g81_p1.bin", 0xe68cb351, 1),
               ("galaga88.zip", "g81_p5.bin", 0x4fbd3f6c, 5)]

SETS = {
    # MAME's current "galaga88" (World, G82 program ROMs): p6 is in galag88b.zip
    "galaga88": (FLAG_ROT270, MAIN_COMMON + [("galag88b.zip", "g8x_p6x.bin", 0x403d01c1, 6),
                                             ("galaga88.zip", "g8x_p7.bin", 0xdf75b7fc, 7)]),
    # the older World set in galaga88.zip (p6 7e3471d3, not in current MAME)
    "galaga88o": (FLAG_ROT270, MAIN_COMMON + [("galaga88.zip", "g8x_p6.bin", 0x7e3471d3, 6),
                                              ("galaga88.zip", "g8x_p7.bin", 0xdf75b7fc, 7)]),
    # Japan
    "galaga88j": (0, MAIN_COMMON + [("galag88j.zip", "g81_p6.bin", 0xe7203707, 6),
                                    ("galag88j.zip", "g81_p7.bin", 0x7c10965d, 7)]),
}

SIZES = {R_MAIN: 8 * 0x10000, R_AUDIO: 0x20000, R_MCU: 0x1000, R_VOICE: 6 * 0x10000,
         R_MASK: 0x20000, R_CHR: 0x80000, R_OBJ: 0xc0000}


def load(romdir, zname, fname, crc, cache={}):
    path = "%s/%s" % (romdir, zname)
    if path not in cache:
        cache[path] = zipfile.ZipFile(path)
    data = cache[path].read(fname)
    got = zlib.crc32(data) & 0xffffffff
    if got != crc:
        sys.exit("mkroms: %s/%s: crc %08x, expected %08x" % (zname, fname, got, crc))
    return data


def main():
    if len(sys.argv) != 4 or sys.argv[2] not in SETS:
        sys.exit("usage: mkroms.py <romdir> <%s> <out.bin>" % "|".join(SETS))
    romdir, setname, out = sys.argv[1:]
    flags, mains = SETS[setname]
    regions = {r: bytearray(SIZES[r]) for r in SIZES}
    for zname, fname, crc, slot in mains:
        regions[R_MAIN][slot * 0x10000:(slot + 1) * 0x10000] = load(romdir, zname, fname, crc)
    present = sum(1 << slot for _, _, _, slot in mains)
    for r, files in COMMON.items():
        for zname, fname, crc, off in files:
            d = load(romdir, zname, fname, crc)
            regions[r][off:off + len(d)] = d

    hdr_size = 4096
    table = []
    blob = bytearray()
    off = hdr_size
    for r in range(NREGIONS):
        table.append((off, len(regions[r])))
        blob += regions[r]
        off += len(regions[r])
        pad = (-off) & 0xfff
        blob += bytes(pad)
        off += pad
    hdr = struct.pack("<4sIII", b"NS1R", 1, flags, present)
    for o, s in table:
        hdr += struct.pack("<II", o, s)
    name = setname.encode()
    hdr += struct.pack("<16s", name)
    hdr += bytes(hdr_size - len(hdr))
    with open(out, "wb") as f:
        f.write(hdr + blob)
    print("mkroms: %s -> %s (%d bytes)" % (setname, out, len(hdr) + len(blob)))


if __name__ == "__main__":
    main()
