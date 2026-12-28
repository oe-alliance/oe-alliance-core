#!/usr/bin/env python3
"""Android boot image for the U-Boot of the first WeTek Core.

    make-bootimg.py <uImage> <device tree> <output>

The layout and the addresses are those of the boot partition of the box. The
initramfs is part of the kernel, the U-Boot wants a ramdisk nevertheless: it
gets an empty one. The slot initramfs compares the first 64 bytes of kernels, so
the product name in there carries the start of the checksum.
"""
import gzip
import hashlib
import struct
import sys

PAGE = 2048
KERNEL, RAMDISK, SECOND, TAGS = 0x10008000, 0x11000000, 0x10f00000, 0x10000100


def pad(data):
    return data + bytes(-len(data) % PAGE)


def cpio(name, mode):
    name = name.encode() + b"\0"
    fields = (0, mode, 0, 0, 1, 0, 0, 0, 0, 0, 0, len(name), 0)
    entry = b"070701" + b"".join(b"%08X" % field for field in fields) + name
    return entry + bytes(-len(entry) % 4)


def main():
    kernel, dtb, output = sys.argv[1:]
    with open(kernel, "rb") as f:
        kernel = f.read()
    with open(dtb, "rb") as f:
        dtb = f.read()
    if kernel[:4] != b"\x27\x05\x19\x56" or dtb[:4] != b"\xd0\x0d\xfe\xed":
        sys.exit("not an uImage and a device tree")
    ramdisk = cpio("root", 0o040755) + cpio("TRAILER!!!", 0)
    ramdisk = gzip.compress(ramdisk + bytes(-len(ramdisk) % 512), 9, mtime=0)
    digest = hashlib.sha1()
    for part in (kernel, ramdisk, dtb):
        digest.update(part)
        digest.update(struct.pack("<I", len(part)))
    header = b"ANDROID!" + struct.pack(
        "<10I", len(kernel), KERNEL, len(ramdisk), RAMDISK, len(dtb), SECOND, TAGS, PAGE, 0, 0)
    header += digest.hexdigest()[:15].encode().ljust(16, b"\0")
    header += bytes(512) + digest.digest().ljust(32, b"\0")
    with open(output, "wb") as f:
        f.write(pad(header) + pad(kernel) + pad(ramdisk) + pad(dtb))


if __name__ == "__main__":
    main()
