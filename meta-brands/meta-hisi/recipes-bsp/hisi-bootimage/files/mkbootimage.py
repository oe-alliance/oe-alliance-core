#!/usr/bin/env python3
"""Build the boot image of a HiSilicon receiver (Hi3798CV200, Hi3798MV200) and check it.

Layout of the original kernel partition:
  0x0000  Hisilicon ADVCA header (0x2000 bytes)
  0x2000  Android boot header (one 16 KiB page)
  0x6000  uImage, ramdisk (page aligned), 256 byte signature

The kernel is padded with zeros to its original size. The ramdisk may be larger
than the original one, its size is changed in both headers then. The loader
copies it to 0x04000000 and has no limit of its own, but "bootcmd" reads only
25 MiB. It does not check the signature.
"""
import argparse
import os
import struct
import sys
import time
import zlib

ANDROID = 0x2000
LIMIT = 0xC800 * 512  # what bootcmd reads


def layout(img):
    if img[:15] != b"Hisilicon_ADVCA" or img[ANDROID:ANDROID + 8] != b"ANDROID!":
        sys.exit("not an ADVCA/Android boot image")
    ksize, _, rsize, _, second, _, _, page = struct.unpack_from("<8I", img, ANDROID + 8)
    if second:
        sys.exit("unexpected second stage")
    align = lambda n: (n + page - 1) // page * page
    kernel = ANDROID + page
    ramdisk = kernel + align(ksize)
    sig = ramdisk + align(rsize)
    if struct.unpack_from("<4I", img, 0x28) != (sig + 0x100, ANDROID, sig, sig):
        sys.exit("ADVCA sizes do not match the Android header")
    return kernel, ksize, ramdisk, rsize, sig


def resize(header, rsize):
    """The headers for another size of the ramdisk."""
    header = bytearray(header)
    struct.pack_into("<I", header, ANDROID + 16, rsize)
    page = struct.unpack_from("<I", header, ANDROID + 36)[0]
    ksize = struct.unpack_from("<I", header, ANDROID + 8)[0]
    sig = ANDROID + page + sum((n + page - 1) // page * page for n in (ksize, rsize))
    struct.pack_into("<4I", header, 0x28, sig + 0x100, ANDROID, sig, sig)
    return bytes(header)


def uimage(payload, name, load=0x02000000):
    head = struct.pack(">7I4B32s", 0x27051956, 0, int(os.environ.get("SOURCE_DATE_EPOCH", time.time())), len(payload), load, load,
                       zlib.crc32(payload), 5, 2, 2, 0, name.encode()[:31])
    return head[:4] + struct.pack(">I", zlib.crc32(head)) + head[8:] + payload


def pad(data, size, what):
    if len(data) > size:
        sys.exit("%s is %d bytes, only %d fit" % (what, len(data), size))
    return data + bytes(size - len(data))


def main():
    p = argparse.ArgumentParser()
    p.add_argument("--header", required=True, help="first 0x6000 bytes of the kernel partition")
    p.add_argument("--signature", required=True, help="256 bytes behind the ramdisk")
    p.add_argument("--ramdisk", required=True)
    p.add_argument("--zimage", required=True)
    p.add_argument("--dtb", required=True)
    p.add_argument("--name", default="Linux")
    p.add_argument("--output", required=True)
    a = p.parse_args()

    orig = open(a.header, "rb").read()
    signature = open(a.signature, "rb").read()
    kernel, ksize, ramdisk, rsize, sig = layout(orig)
    if len(orig) != kernel or len(signature) != 0x100:
        sys.exit("header or signature has the wrong size")
    rd = open(a.ramdisk, "rb").read()
    # a multiple of 4 KiB, so that the size seldom changes
    orig = resize(orig, max(rsize, (len(rd) + 4095) // 4096 * 4096))
    kernel, ksize, ramdisk, rsize, sig = layout(orig)
    if sig + 0x100 > LIMIT:
        sys.exit("the image is %d bytes, bootcmd reads only %d" % (sig + 0x100, LIMIT))
    out = bytearray(orig + bytes(sig - kernel) + signature)
    payload = open(a.zimage, "rb").read() + open(a.dtb, "rb").read()
    out[kernel:kernel + ksize] = pad(uimage(payload, a.name), ksize, "kernel")
    out[ramdisk:ramdisk + rsize] = pad(rd, rsize, "ramdisk")
    open(a.output, "wb").write(out)

    # Read the result back the way the loader does.
    img = open(a.output, "rb").read()
    assert layout(img) == (kernel, ksize, ramdisk, rsize, sig)
    assert img[:kernel] == orig, "headers"
    head = bytearray(img[kernel:kernel + 64])
    hcrc = struct.unpack_from(">I", head, 4)[0]
    head[4:8] = bytes(4)
    size, load, entry, dcrc = struct.unpack_from(">4I", head, 12)
    assert zlib.crc32(head) == hcrc, "uImage header CRC"
    assert zlib.crc32(img[kernel + 64:kernel + 64 + size]) == dcrc, "uImage data CRC"
    assert img[ramdisk:ramdisk + len(rd)] == rd
    print("%s: %d bytes, kernel %d of %d, ramdisk %d of %d, load 0x%x, entry 0x%x" % (
        a.output, len(img), size + 64, ksize, len(rd), rsize, load, entry))


main()
