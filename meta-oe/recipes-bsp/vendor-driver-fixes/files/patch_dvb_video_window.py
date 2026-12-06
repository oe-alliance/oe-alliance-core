#!/usr/bin/env python3
"""Patch a VU+ dvb-bcm*.ko so the main video window keeps its full size at 3840x2160p25.

change_video_windows_setting scales /proc/stb/vmpeg/0/dst_* (720x576 scale) to the display.
It takes the display size from a table indexed by the Nexus video format; a format outside the
table gets 1280x720. In the table of the main window the entry of 3840x2160p25 is 1280x720,
while the entries of the other 3840x2160 formats, and the same entry in the table of the second
window (brcm_change_video2_windows_setting), are 3840x2160. So every time the window is set at
2160p25 (enigma2 does so at start and after a PiP or a scaled picture), the picture shrinks to
1280x720 in the top left corner and stays there until the window is set at another format.

The patch copies the display size from the second window's table into each entry of the main
window's table where the second table has 3840x2160 and the main one has 1280x720. Nothing else
changes, the file size stays the same.

The script does not depend on a particular build: it finds both functions through the symbol
table, the tables through the instruction pattern and their relocations. If anything does not
look as expected it stops with exit status 2 and leaves the file untouched. An already patched
or unaffected file is reported and left alone (exit 0).

Usage: patch_dvb_video_window.py [--check] [-o OUT] <path/to/dvb-bcmXXXX.ko>
Exit status: 0 patched / nothing to do, 2 unrecognised build (file untouched), 1 usage.
"""
import hashlib
import struct
import sys

R_ARM_ABS32 = 2
MAIN = "change_video_windows_setting"
SECOND = "brcm_change_video2_windows_setting"
UHD = (3840, 2160)
FALLBACK = (1280, 720)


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
        self.sec = [struct.unpack_from("<IIIIIIIIII", d, shoff + i * shentsize) for i in range(shnum)]
        stro = self.sec[shstrndx][4]
        self.byname = {}
        for i, r in enumerate(self.sec):
            s = stro + r[0]
            self.byname[d[s:d.index(b"\0", s)].decode()] = i
        for need in (".text", ".symtab", ".strtab", ".rel.text", ".rodata"):
            if need not in self.byname:
                raise Refuse("no " + need)
        self.text_idx = self.byname[".text"]
        self.text_off = self.sec[self.text_idx][4]
        self.ro_idx = self.byname[".rodata"]
        self.ro_off, self.ro_size = self.sec[self.ro_idx][4], self.sec[self.ro_idx][5]
        sym, strtab = self.sec[self.byname[".symtab"]], self.sec[self.byname[".strtab"]]
        self.syms = []                                  # (name, value, size, type, shndx)
        for o in range(sym[4], sym[4] + sym[5], 16):
            nm, val, sz, info, _o, shn = struct.unpack_from("<IIIBBH", d, o)
            s = strtab[4] + nm
            self.syms.append((d[s:d.index(b"\0", s)].decode(), val, sz, info & 0xf, shn))
        rel = self.sec[self.byname[".rel.text"]]
        self.rel_at = {}
        for o in range(rel[4], rel[4] + rel[5], 8):
            r_off, r_info = struct.unpack_from("<II", d, o)
            self.rel_at.setdefault(r_off, []).append((r_info >> 8, r_info & 0xff))

    def funcs(self, name):
        """The function and its gcc split parts (name.part.N, name.isra.N ...). Some builds lack
        the symbol of the split part, so a local tail branch out of the function is followed up
        to the next function symbol."""
        own = [(v, sz) for n, v, sz, typ, shn in self.syms
            if shn == self.text_idx and typ == 2 and (n == name or n.startswith(name + "."))]
        starts = sorted(v for _n, v, _s, typ, shn in self.syms if shn == self.text_idx and typ == 2)
        text_end = self.sec[self.text_idx][5]
        out = list(own)
        for fa, fsz in own:
            for k, x in enumerate(self.words(fa, fsz)):
                a = fa + 4 * k
                if x >> 24 != 0xea or a in self.rel_at:             # b <local>, not an import
                    continue
                t = a + 8 + ((((x & 0xffffff) ^ 0x800000) - 0x800000) << 2)
                if fa <= t < fa + fsz or any(v <= t < v + s for v, s in out):
                    continue
                nxt = [v for v in starts if v > t]
                end = nxt[0] if nxt else text_end
                if 0 <= t < end:
                    out.append((t, end - t))
        return out

    def words(self, addr, size):
        return [u32(self.d, self.text_off + addr + 4 * i) for i in range(size // 4)]


def imm12(w):
    rot, v = (w >> 8) & 0xf, w & 0xff
    return ((v >> (2 * rot)) | (v << (32 - 2 * rot))) & 0xffffffff if rot else v


def is_dp_imm(w, cond, op, s=None):
    """Data processing with an immediate operand: returns (rn, rd, imm) or None."""
    if w >> 28 != cond or (w >> 25) & 7 != 1 or (w >> 21) & 0xf != op:
        return None
    if s is not None and (w >> 20) & 1 != s:
        return None
    return (w >> 16) & 0xf, (w >> 12) & 0xf, imm12(w)


def ldrsh_imm(w, cond):
    """ldrsh rd, [rn, #imm] (pre-indexed, positive, no writeback): returns (rn, rd, imm) or None."""
    if w >> 28 != cond or w & 0x0ff000f0 != 0x01d000f0:
        return None
    return (w >> 16) & 0xf, (w >> 12) & 0xf, ((w >> 4) & 0xf0) | (w & 0xf)


LS, HI, AL = 0x9, 0x8, 0xe
SUB, ADD, CMP, MOV = 2, 4, 10, 13


def find_table(e, name):
    """Locate the format -> width/height table that `name` reads.

    gcc turns the switch into:  sub ix,fmt,#1 ; cmp ix,#N ; ldrls t,[pc,#pool] ; movhi h,#720 ;
    movhi w,#1280 ; addls p,t,ix,lsl #1 ; ldrsh(ls) w,[p,#W] ; ldrsh(ls) h,[p,#H]
    in varying order, with the pool word relocated against .rodata. Returns (entries, width
    offsets, height offsets) with file offsets of the halfwords."""
    found = []
    for fa, fsz in e.funcs(name):
        w = e.words(fa, fsz)
        for i in range(1, len(w) - 8):
            c = is_dp_imm(w[i], AL, CMP, 1)
            s = is_dp_imm(w[i - 1], AL, SUB)
            if not c or not s or s[1] != c[0] or s[2] != 1:
                continue
            ix, count = c[0], c[2] + 1
            pool = table = ptr = None
            regs = {}
            loads = {}
            for k in range(i + 1, min(i + 12, len(w))):
                x = w[k]
                if x >> 28 == LS and x & 0x0fff0000 == 0x059f0000:      # ldrls t,[pc,#imm]
                    table = (x >> 12) & 0xf
                    pool = fa + 4 * k + 8 + (x & 0xfff)
                if table is not None and x & 0xffff0fff == (LS << 28) | (ADD << 21) | (table << 16) | (1 << 7) | ix:
                    ptr = (x >> 12) & 0xf                               # addls p,t,ix,lsl #1
                m = is_dp_imm(x, HI, MOV)
                if m:
                    regs[m[1]] = m[2]
                a = ldrsh_imm(x, LS)
                if a and ptr is not None and a[0] == ptr:
                    loads[a[1]] = a[2]
            if pool is None or len(loads) != 2:
                continue
            wreg = [r for r, v in regs.items() if v == FALLBACK[0] and r in loads]
            hreg = [r for r, v in regs.items() if v == FALLBACK[1] and r in loads]
            if len(wreg) != 1 or len(hreg) != 1:
                continue
            rel = e.rel_at.get(pool)
            if not rel or len(rel) != 1 or rel[0][1] != R_ARM_ABS32:
                raise Refuse("%s: table address without a .rodata relocation" % name)
            sym = e.syms[rel[0][0]]
            if sym[3] != 3 or sym[4] != e.ro_idx:
                raise Refuse("%s: table is not in .rodata" % name)
            base = u32(e.d, e.text_off + pool)
            wo = [e.ro_off + base + loads[wreg[0]] + 2 * k for k in range(count)]
            ho = [e.ro_off + base + loads[hreg[0]] + 2 * k for k in range(count)]
            if max(wo + ho) + 2 > e.ro_off + e.ro_size:
                raise Refuse("%s: table runs past .rodata" % name)
            found.append((count, wo, ho))
    if len(found) != 1:
        raise Refuse("%s: format table found %d times" % (name, len(found)))
    return found[0]


def sizes(d, table):
    count, wo, ho = table
    return [(struct.unpack_from("<h", d, wo[k])[0], struct.unpack_from("<h", d, ho[k])[0]) for k in range(count)]


def patch(data):
    e = Elf(data)
    main, second = find_table(e, MAIN), find_table(e, SECOND)
    if main[0] != second[0]:
        raise Refuse("the two tables differ in length (%d/%d)" % (main[0], second[0]))
    ms, ss = sizes(data, main), sizes(data, second)
    uhd = [k for k in range(len(ss)) if ss[k] == UHD]
    if not uhd:
        raise Refuse("no 3840x2160 format in the table of the second window")
    fix = [k for k in uhd if ms[k] == FALLBACK]
    odd = [k for k in uhd if ms[k] not in (UHD, FALLBACK)]
    if odd:
        raise Refuse("unexpected main window sizes for formats %s" % ", ".join("%d" % (k + 1) for k in odd))
    info = dict(formats=[k + 1 for k in fix], uhd=[k + 1 for k in uhd])
    if not fix:
        return None, info
    out = bytearray(data)
    for k in fix:
        struct.pack_into("<h", out, main[1][k], UHD[0])
        struct.pack_into("<h", out, main[2][k], UHD[1])
    return bytes(out), info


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
        out, info = patch(data)
    except Refuse as ex:
        print("patch_dvb_video_window: %s - NOT patching %s" % (ex, path))
        return 2
    uhd = ",".join("%d" % x for x in info["uhd"])
    if out is None:
        print("patch_dvb_video_window: %s has full size for all 3840x2160 formats (%s), nothing to do" % (path, uhd))
        return 0
    desc = "formats %s of 3840x2160 formats %s" % (",".join("%d" % x for x in info["formats"]), uhd)
    if check:
        print("patch_dvb_video_window: %s can be patched, %s; not writing (--check)" % (path, desc))
        return 0
    assert len(out) == len(data)
    with open(outpath or path, "wb") as f:
        f.write(out)
    print("patch_dvb_video_window: patched %s -> %s, %s, sha256 %s"
        % (path, outpath or path, desc, hashlib.sha256(out).hexdigest()))
    return 0


if __name__ == "__main__":
    sys.exit(main())
