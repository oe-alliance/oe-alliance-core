#!/usr/bin/env python3
"""Patch the platform-util dvb.ko (gbquad4kpro) so USB tuners work through /dev/misc/vtunerN.

Enigma2 tunes the USB frontend itself and uses the vtuner only to get the TS into a demux.  Two
things in the driver stop that:

1. vtunerc_miscdev_write forwards the data to the playpump only if a cached frontend status is
   non-zero.  Only the driver's proxy frontend ever writes that status and Enigma2 never opens it,
   so every write() is silently discarded => scan finds nothing, "got pat, err -1".
2. ioctl(fd, VTUNER_SET_ADAPTER /* 0x21 */, adapter_nr) stores adapter_nr in a field used as an
   on/off switch for a throttled mode: write() then sleeps 100 ms per call and poll() fakes a
   MSG_PIDLIST while no feed is active => "orphan request type 14 detected".

The patch nops the status branch in write() and the store in the ioctl handler (4 bytes each).
Vu+ removed both the status check and the sleep from their vuduo4klite 20261222 driver, which the
patcher therefore refuses.

Both places are located by instruction pattern and relocations.  Stdlib only, patches in place,
file size unchanged, any order relative to the other dvb.ko patchers.  Exit 0 = patched or
already patched, 2 = unrecognised build (file left untouched).  --check = dry run.

Usage: patch_dvb_vtuner.py [--check] <path/to/dvb.ko>
"""
import struct
import sys

NOP = 0xe1a00000                                    # mov r0, r0


class Refuse(Exception):
    pass


def u32(b, o):
    return struct.unpack_from("<I", b, o)[0]


def parse_elf(d):
    """Return (function name -> (file_offset, size), {file_offset: relocated symbol name})."""
    if d[:6] != b"\x7fELF\x01\x01" or struct.unpack_from("<H", d, 18)[0] != 40:
        raise Refuse("not a 32-bit little endian ARM ELF")
    shoff = u32(d, 32)
    shentsize, shnum, shstrndx = struct.unpack_from("<HHH", d, 46)
    raw = [struct.unpack_from("<10I", d, shoff + i * shentsize) for i in range(shnum)]

    def name(table, off):
        s = table + off
        return d[s:d.index(b"\0", s)].decode("latin1")

    secs = {name(raw[shstrndx][4], r[0]): (i, r) for i, r in enumerate(raw)}
    for need in (".text", ".symtab", ".strtab", ".rel.text"):
        if need not in secs:
            raise Refuse("no " + need)
    text_idx, text = secs[".text"]
    sym, strtab = secs[".symtab"][1], secs[".strtab"][1]
    names, funcs = [], {}
    for o in range(sym[4], sym[4] + sym[5], 16):
        st_name, value, size, info, _other, shndx = struct.unpack_from("<IIIBBH", d, o)
        names.append(name(strtab[4], st_name))
        if shndx == text_idx and (info & 0xf) == 2:
            funcs[names[-1]] = (text[4] + value, size)
    rel = secs[".rel.text"][1]
    relocs = {}
    for o in range(rel[4], rel[4] + rel[5], 8):
        r_offset, r_info = struct.unpack_from("<II", d, o)
        relocs[text[4] + r_offset] = names[r_info >> 8]
    return funcs, relocs


def words_of(d, funcs, fn):
    if fn not in funcs:
        raise Refuse(fn + " not found")
    start, size = funcs[fn]
    return start, [u32(d, start + 4 * i) for i in range(size // 4)]


def sleep_field(d, funcs, relocs):
    """Offset of the field write() tests before its BKNI_Sleep(100)."""
    start, words = words_of(d, funcs, "vtunerc_miscdev_write")
    found = set()
    for i in range(len(words) - 3):
        ldr, cmp_, beq, mov = words[i:i + 4]
        if (ldr & 0xfff00000) != 0xe5900000:                         # ldr rt, [rn, #imm12]
            continue
        rt = (ldr >> 12) & 0xf
        if cmp_ != 0xe3500000 | (rt << 16) or (beq & 0xff000000) != 0x0a000000 or mov != 0xe3a00064:
            continue
        for k in range(i + 4, min(i + 9, len(words))):              # literal load of BKNI_Sleep
            w = words[k]
            if (w & 0xffff0000) == 0xe59f0000 and \
                    relocs.get(start + 4 * k + 8 + (w & 0xfff), "").startswith("BKNI_Sleep"):
                found.add(ldr & 0xfff)
    if len(found) != 1:
        raise Refuse("vtuner write throttle not recognised")
    return found.pop()


def status_gate(d, funcs, relocs):
    """(file offset, already_patched) of the "status == 0, discard the data" branch in write()."""
    start, words = words_of(d, funcs, "vtunerc_miscdev_write")
    found = []
    for i in range(3, len(words)):
        w = words[i]                                                 # ldr r3, =dev_dmx_get_fops
        if (w & 0xffff0000) != 0xe59f0000 or \
                relocs.get(start + 4 * i + 8 + (w & 0xfff)) != "dev_dmx_get_fops":
            continue
        ldr, cmp_, br = words[i - 3:i]
        rt = (ldr >> 12) & 0xf
        if (ldr & 0xfff00000) != 0xe5900000 or cmp_ != 0xe3500000 | (rt << 16):
            continue
        if br == NOP or (br & 0xff000000) == 0x0a000000:             # beq
            found.append((start + 4 * (i - 1), br == NOP))
    if len(found) != 1:
        raise Refuse("vtuner write status check not recognised")
    return found[0]


def ioctl_store(d, funcs, relocs):
    """(file offset, already_patched) of the store in the ioctl 0x21 case."""
    field = sleep_field(d, funcs, relocs)
    start, words = words_of(d, funcs, "vtunerc_miscdev_ioctl")
    targets = []
    for i in range(len(words) - 1):
        cmp_, beq = words[i], words[i + 1]
        if (cmp_ & 0xfff0ffff) == 0xe3500021 and (beq & 0xff000000) == 0x0a000000:
            off = beq & 0xffffff
            off -= (off & 0x800000) << 1
            targets.append(i + 3 + off)
    if len(targets) != 1 or not 0 <= targets[0] < len(words) - 1:
        raise Refuse("ioctl 0x21 case not recognised")
    t = targets[0]
    w = words[t]
    if (words[t + 1] & 0xff000000) != 0xea000000:                    # b <common exit>
        raise Refuse("unexpected code after the ioctl 0x21 case")
    if w == NOP:
        return start + 4 * t, True
    if (w & 0xfff00fff) != 0xe5800000 | field:                       # str rt, [rn, #field]
        raise Refuse("ioctl 0x21 case does not store the throttle field")
    return start + 4 * t, False


def plan(d):
    """Return [(file_offset, already_patched)]."""
    funcs, relocs = parse_elf(d)
    return [status_gate(d, funcs, relocs), ioctl_store(d, funcs, relocs)]


def main(argv):
    check = "--check" in argv
    args = [a for a in argv if a != "--check"]
    if len(args) != 1:
        print(__doc__)
        return 1
    path = args[0]
    with open(path, "rb") as f:
        d = bytearray(f.read())
    try:
        sites = plan(bytes(d))
    except (Refuse, struct.error, IndexError, ValueError) as e:
        print("%s: unrecognised build: %s (file untouched)" % (path, e))
        return 2
    todo = [off for off, done in sites if not done]
    if not todo:
        print("%s: already patched" % path)
        return 0
    for off in todo:
        print("%s: file offset 0x%x: %08x -> %08x%s" % (path, off, u32(d, off), NOP, " (check only)" if check else ""))
        struct.pack_into("<I", d, off, NOP)
    if not check:
        with open(path, "r+b") as f:
            f.write(d)
    return 0


if __name__ == "__main__":
    sys.exit(main(sys.argv[1:]))
