#!/usr/bin/env python3
"""Patch a VU+ dvb-bcm*.ko so closing recording filters can no longer hang enigma2.

A filter with DMX_OUT_TS(DEMUX)_TAP is served by a Nexus recpump. Two faults show when such
filters are opened and closed in quick succession, as on zapping with a reader on the video PID:

1. bcm7335_recpump_dataready, the callback for new data, finds its recpump by a number in the
   private data of the filter the recpump was opened for. The recpump outlives that filter when
   others share it, and the private data goes to the next filter, which keeps a pointer in the
   same place. The callback indexes its table with it: kernel Oops in the Nexus scheduler,
   enigma2 hangs. The patch makes the callback return if the number is not one of the 23.

2. bcm7335_recpump_stop closes the recpump with the recpump mutex held. NEXUS_Recpump_Close
   waits for a running callback to end, and that callback waits for the mutex: both hang, and
   every later open or close of a filter with them. The patch takes the recpump out of the table,
   lets go of the mutex for NEXUS_Recpump_Close and takes it again afterwards.

Both fit into the existing code: the first replaces a printk, the second values that the driver
computes twice. The file size stays the same. One relocation is turned into R_ARM_NONE (the
printk), one moves along with its call (NEXUS_Recpump_Close).

The script does not depend on a particular build: it finds the functions through the symbol table
and compares every instruction it replaces. If anything does not look as expected it stops with
exit status 2 and leaves the file untouched. An already patched file is left alone (exit 0).

Usage: patch_dvb_recpump.py [--check] [-o OUT] <path/to/dvb-bcmXXXX.ko>
Exit status: 0 patched / nothing to do, 2 unrecognised build (file untouched), 1 usage.
"""
import hashlib
import struct
import sys

R_ARM_NONE = 0
R_ARM_CALL = 28
BL = 0xebfffffe                 # bl to an import, the relocation fills in the target
READY, READY_AT = "bcm7335_recpump_dataready", 0x18
STOP, STOP_AT = "bcm7335_recpump_stop", 0x17c
GET_AT, RELEASE_AT = 0x8c, 0x214        # where bcm7335_recpump_stop takes and releases the mutex
ANY = None

READY_OLD = [
    0xe3a03f6d,                 # mov r3, #436
    0xe0030293,                 # mul r3, r3, r2
    0xe59f2160,                 # ldr r2, =recpumps
    0xe7928003,                 # ldr r8, [r2, r3]
    0xe3580000,                 # cmp r8, #0
    0x1a000002,                 # bne go on
    0xe59f0154,                 # ldr r0, =text
    BL,                         # bl printk
    0xea000050,                 # b out
]
READY_NEW = [
    0xe3520017,                 # cmp r2, #23
    0x2a000057,                 # bcs out
    0xe3a03f6d,                 # mov r3, #436
    0xe0030293,                 # mul r3, r3, r2
    0xe59f2158,                 # ldr r2, =recpumps
    0xe7928003,                 # ldr r8, [r2, r3]
    0xe3580000,                 # cmp r8, #0
    0x0a000051,                 # beq out
    0xe1a00000,                 # nop
]
# ANY: ldr/str of one of the two counters, the offset differs between the drivers
STOP_OLD = [
    0xe3a08f6d,                 # mov r8, #436: r8 is number * 436 already
    0xe0080598,                 # mul r8, r8, r5
    0xe7940008,                 # ldr r0, [r4, r8]
    BL,                         # bl NEXUS_Recpump_Stop
    0xe7940008,                 # ldr r0, [r4, r8]
    BL,                         # bl NEXUS_Recpump_Close
    0xe1a08106,                 # lsl r8, r6, #2
    ANY,                        # ldr r3, [r7, #all]
    0xe0872008,                 # add r2, r7, r8
    0xe3a00f6d,                 # mov r0, #436
    0xe0878008,                 # add r8, r7, r8
    0xe3530000,                 # cmp r3, #0
    0xe0050590,                 # mul r5, r0, r5
    0xc2433001,                 # subgt r3, r3, #1
    ANY,                        # strgt r3, [r7, #all]
    ANY,                        # ldr r3, [r2, #mine]
    0xe3530000,                 # cmp r3, #0
    0xc2433001,                 # subgt r3, r3, #1
    ANY,                        # strgt r3, [r2, #mine]
    0xe0842005,                 # add r2, r4, r5
]


class Refuse(Exception):
    pass


def u32(b, o):
    return struct.unpack_from("<I", b, o)[0]


class Elf:
    def __init__(self, d):
        if d[:4] != b"\x7fELF" or d[4] != 1 or d[5] != 1:
            raise Refuse("not a 32-bit little endian ELF")
        if struct.unpack_from("<H", d, 18)[0] != 40:
            raise Refuse("not an ARM object")
        self.d = d
        shoff = u32(d, 32)
        shentsize, shnum, shstrndx = struct.unpack_from("<HHH", d, 46)
        sec = [struct.unpack_from("<IIIIIIIIII", d, shoff + x * shentsize) for x in range(shnum)]
        names = {}
        for i, r in enumerate(sec):
            s = sec[shstrndx][4] + r[0]
            names[d[s:d.index(b"\0", s)].decode()] = i
        for need in (".text", ".symtab", ".strtab", ".rel.text"):
            if need not in names:
                raise Refuse("no " + need)
        self.text_idx = names[".text"]
        self.text_off = sec[self.text_idx][4]
        sym, strtab = sec[names[".symtab"]], sec[names[".strtab"]]
        self.syms = []                                  # (name, value, size, type, shndx)
        for o in range(sym[4], sym[4] + sym[5], 16):
            nm, val, sz, info, _o, shn = struct.unpack_from("<IIIBBH", d, o)
            s = strtab[4] + nm
            self.syms.append((d[s:d.index(b"\0", s)].decode(), val, sz, info & 0xf, shn))
        rel = sec[names[".rel.text"]]
        self.rel_at = {}                                # offset in .text -> [file offset of the entry]
        for o in range(rel[4], rel[4] + rel[5], 8):
            self.rel_at.setdefault(u32(d, o), []).append(o)

    def func(self, name, size):
        found = [x for x in self.syms if x[0] == name and x[3] == 2 and x[4] == self.text_idx]
        if len(found) != 1 or found[0][2] != size:
            raise Refuse("%s: not found, or not of %d bytes" % (name, size))
        return found[0][1]

    def words(self, addr, count):
        return [u32(self.d, self.text_off + addr + 4 * x) for x in range(count)]

    def call(self, addr):
        """Name of the import that the instruction at addr calls, None if there is no relocation."""
        entries = self.rel_at.get(addr)
        if not entries:
            return None
        info = u32(self.d, entries[0] + 4)
        if len(entries) != 1 or info & 0xff != R_ARM_CALL:
            raise Refuse("unexpected relocation at 0x%x" % addr)
        return self.syms[info >> 8][0]


def target(addr, bl):
    if bl >> 24 != 0xeb:
        raise Refuse("no call at 0x%x" % addr)
    return addr + 8 + ((((bl & 0xffffff) ^ 0x800000) - 0x800000) << 2)


def branch(addr, to):
    return 0xeb000000 | (((to - addr - 8) >> 2) & 0xffffff)


def based_on_r8(w):
    return w & ~0xf0000 | 0x80000


def new_stop(e, at, old):
    """The new code of bcm7335_recpump_stop, for the counters and the mutex of this driver."""
    load, store, mine, mine_store = old[7], old[14], old[15], old[18]
    updown = 0x00800fff                                 # add or subtract, and the offset
    for w, want in ((load, 0xe5173000), (store, 0xc5073000), (mine, 0xe5123000), (mine_store, 0xc5023000)):
        if w & ~updown != want:
            raise Refuse("%s: unexpected access to a counter (%08x)" % (STOP, w))
    if (load ^ store) & updown or (mine ^ mine_store) & updown:
        raise Refuse("%s: a counter is not written back where it was read" % STOP)
    start = at - STOP_AT
    for x in (GET_AT, RELEASE_AT):
        if e.call(start + x):
            raise Refuse("%s: the mutex is not where it is expected" % STOP)
    get = target(start + GET_AT, e.words(start + GET_AT, 1)[0])
    release = target(start + RELEASE_AT, e.words(start + RELEASE_AT, 1)[0])
    for x, name in ((get, "AcquireMutex"), (release, "ReleaseMutex")):
        tail = e.rel_at.get(x + 8)                      # ldr r3, =mutexes ; ldr r0, [r3, #] ; b NEXUS_BKNI_...
        if not tail or not e.syms[u32(e.d, tail[0] + 4) >> 8][0].endswith(name):
            raise Refuse("%s: no %s behind its mutex call" % (STOP, name))
    return [
        0xe7940008,             # ldr r0, [r4, r8]
        0xe1a0b000,             # mov fp, r0
        0xe1a05008,             # mov r5, r8
        BL,                     # bl NEXUS_Recpump_Stop
        0xe3a03000,             # mov r3, #0
        0xe7843008,             # str r3, [r4, r8]: nobody finds it any more
        branch(at + 6 * 4, release),
        0xe1a0000b,             # mov r0, fp
        BL,                     # bl NEXUS_Recpump_Close
        branch(at + 9 * 4, get),
        load,                   # ldr r3, [r7, #all]
        0xe3530000,             # cmp r3, #0
        0xe0878106,             # add r8, r7, r6, lsl #2
        0xc2433001,             # subgt r3, r3, #1
        store,                  # strgt r3, [r7, #all]
        based_on_r8(mine),      # ldr r3, [r8, #mine]
        0xe3530000,             # cmp r3, #0
        0xc2433001,             # subgt r3, r3, #1
        based_on_r8(mine_store),        # strgt r3, [r8, #mine]
        0xe0842005,             # add r2, r4, r5
    ]


def same(have, want):
    return all(y is ANY or x == y for x, y in zip(have, want))


def patch(data):
    """The patched file, None if it is patched already."""
    e = Elf(data)
    ready = e.func(READY, 416) + READY_AT
    stop = e.func(STOP, 572) + STOP_AT
    have_ready, have_stop = e.words(ready, len(READY_OLD)), e.words(stop, len(STOP_OLD))
    if have_ready == READY_NEW and have_stop[:6] == [0xe7940008, 0xe1a0b000, 0xe1a05008, BL, 0xe3a03000, 0xe7843008]:
        if e.call(stop + 8 * 4) != "NEXUS_Recpump_Close":
            raise Refuse("%s: patched, but without its relocation" % STOP)
        return None
    if not same(have_ready, READY_OLD):
        raise Refuse("%s: unexpected code" % READY)
    if not same(have_stop, STOP_OLD):
        raise Refuse("%s: unexpected code" % STOP)
    if e.words(ready - 4, 1)[0] != 0xe593200c:          # ldr r2, [r3, #12]
        raise Refuse("%s: the number is not where it is expected" % READY)
    for addr, name in ((ready + 7 * 4, "printk"), (stop + 3 * 4, "NEXUS_Recpump_Stop"), (stop + 5 * 4, "NEXUS_Recpump_Close")):
        if e.call(addr) != name:
            raise Refuse("no call of %s at 0x%x" % (name, addr))
    inside = [x for x in range(ready, ready + 4 * len(READY_OLD), 4) if x in e.rel_at]
    inside += [x for x in range(stop, stop + 4 * len(STOP_OLD), 4) if x in e.rel_at]
    if len(inside) != 3:
        raise Refuse("more relocations than expected")
    out = bytearray(data)
    for at, words in ((ready, READY_NEW), (stop, new_stop(e, stop, have_stop))):
        struct.pack_into("<%dI" % len(words), out, e.text_off + at, *words)
    printk = e.rel_at[ready + 7 * 4][0]
    struct.pack_into("<I", out, printk + 4, u32(data, printk + 4) & ~0xff | R_ARM_NONE)
    struct.pack_into("<I", out, e.rel_at[stop + 5 * 4][0], stop + 8 * 4)
    return bytes(out)


def main():
    args = sys.argv[1:]
    check, outpath = False, None
    while args and args[0].startswith("-"):
        if args[0] == "--check":
            check, args = True, args[1:]
        elif args[0] == "-o" and len(args) > 1:
            outpath, args = args[1], args[2:]
        else:
            print(__doc__)
            return 1
    if len(args) != 1:
        print(__doc__)
        return 1
    path = args[0]
    with open(path, "rb") as f:
        data = f.read()
    try:
        out = patch(data)
    except Refuse as ex:
        print("patch_dvb_recpump: %s - NOT patching %s" % (ex, path))
        return 2
    if out is None:
        print("patch_dvb_recpump: %s is patched already, nothing to do" % path)
        return 0
    if check:
        print("patch_dvb_recpump: %s can be patched; not writing (--check)" % path)
        return 0
    assert len(out) == len(data)
    with open(outpath or path, "wb") as f:
        f.write(out)
    print("patch_dvb_recpump: patched %s -> %s, sha256 %s" % (path, outpath or path, hashlib.sha256(out).hexdigest()))
    return 0


if __name__ == "__main__":
    sys.exit(main())
