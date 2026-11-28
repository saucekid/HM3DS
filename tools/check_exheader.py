"""Print the New 3DS-relevant exheader fields of an unencrypted .cia.

Usage: python -I tools/check_exheader.py hm3ds.cia
Layout per 3dbrew "NCCH/Extended Header": ARM11 local caps at exheader+0x200,
kernel caps (28 descriptors) at exheader+0x370.
"""
import struct
import sys

N3DS_MODE = {0: "Legacy", 1: "Prod (124MB)", 2: "Dev1 (178MB)", 3: "Dev2 (124MB)"}


def main(path):
    data = open(path, "rb").read()
    ncch = data.find(b"NCCH")
    if ncch < 0x100:
        sys.exit("no NCCH header found")
    base = ncch - 0x100                     # NCCH magic sits at +0x100
    exh = base + 0x200
    caps = exh + 0x200
    flag1, flag2, flag0, prio = data[caps + 0xC: caps + 0x10]
    print(f"EnableL2Cache      : {bool(flag1 & 1)}")
    print(f"CpuSpeed 804MHz    : {bool(flag1 & 2)}")
    print(f"New3DS system mode : {N3DS_MODE.get(flag2 & 0xF, flag2 & 0xF)}")
    print(f"Ideal processor    : {flag0 & 3}")
    print(f"Affinity mask      : {(flag0 >> 2) & 3:#04b} (2-bit field; cores >1 allowed via kernel flag)")
    print(f"Priority           : {prio}")
    kern = exh + 0x370
    for i in range(28):
        (d,) = struct.unpack_from("<I", data, kern + 4 * i)
        if d >> 23 == 0x1FE:                # kernel flags descriptor, prefix 0b111111110
            print(f"Kernel flags       : {d & 0x7FFFFF:#08x}  core2 access (bit 13): {bool(d & 0x2000)}")


if __name__ == "__main__":
    main(sys.argv[1])
