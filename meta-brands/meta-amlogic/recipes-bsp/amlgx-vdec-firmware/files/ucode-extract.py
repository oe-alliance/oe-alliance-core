#!/usr/bin/env python3
"""List or extract the firmwares of an Amlogic video_ucode.bin package.

    scripts/ucode-extract.py video_ucode.bin            # list
    scripts/ucode-extract.py video_ucode.bin outdir     # extract all
    scripts/ucode-extract.py video_ucode.bin outdir gxl_avs_multi.bin

The package (LibreELEC meson-firmware, branch amrisc) is a 256-byte header
followed by entries of a 256-byte info block, a 512-byte firmware header and
the raw microcode. The microcode has the same layout as the single files
amvdec loads from /lib/firmware/meson/vdec.
"""
import os
import struct
import sys

PACKAGE_HEAD = 256
INFO_HEAD = 256
FW_HEAD = 512


def cstr(b):
    return b.split(b'\0')[0].decode(errors='replace')


def entries(d):
    off = PACKAGE_HEAD
    while off + INFO_HEAD + FW_HEAD <= len(d):
        name, fmt, cpu = (cstr(d[off + o:off + o + 32]) for o in (0, 32, 64))
        length, = struct.unpack_from('<i', d, off + 96)
        fw = off + INFO_HEAD
        # struct fw_head_s: magic, checksum, name[32], cpu[16], format[32],
        # version[32], maker[32], date[32], commit[16], data_size
        version = cstr(d[fw + 88:fw + 120])
        size, = struct.unpack_from('<i', d, fw + 200)
        if length < 0 or size < 0:
            break
        if length == 0:
            # an empty block (the first one after the package header)
            off = fw
            continue
        yield name, fmt, cpu, version, d[fw + FW_HEAD:fw + FW_HEAD + size]
        off = fw + length


def main():
    if len(sys.argv) < 2:
        sys.exit(__doc__)
    d = open(sys.argv[1], 'rb').read()
    out = sys.argv[2] if len(sys.argv) > 2 else None
    want = set(sys.argv[3:])
    for name, fmt, cpu, version, data in entries(d):
        if not out:
            print(f'{name:32} {fmt:20} {cpu:8} {len(data):6} {version}')
        elif not want or name in want:
            with open(os.path.join(out, name), 'wb') as f:
                f.write(data)


if __name__ == '__main__':
    main()
