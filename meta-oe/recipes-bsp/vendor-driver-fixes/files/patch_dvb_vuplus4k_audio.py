#!/usr/bin/env python3
"""
patch_dvb_vuplus4k_audio.py - audio fixes for the dvb-bcm*.ko of the Vu+ 4K
receivers with the DVB proxy driver.

  Solo 4K, Uno 4K, Uno 4K SE, Zero 4K, Duo 4K:  DTS-HD passthrough
  Ultimo 4K, Duo 4K SE:                         DTS-HD passthrough, DD+ reconnect,
                                                audio output timebase

DTS-HD passthrough
  The drivers have a DTS-HD mode (AUDIO_SET_BYPASS_MODE 16, codec 13) next to
  plain DTS (mode 2, codec 9).  This makes that mode usable from the media
  player, which has to ask for it for streams that carry DTS-HD; plain DTS
  stays plain DTS:
    * bcm7335_hdmi_audio_change gives DTS-HD the 16x compressed HDMI
      connector when the receiver supports DTS-HD (or EDID checking is
      bypassed) and the plain compressed one when it does not, so that such
      a receiver still gets the DTS core.  The drivers chose by a byte of the
      basic EDID data that says nothing about DTS-HD,
    * brcm_can_hdmi_passthrough allows DTS-HD passthrough when the receiver
      supports DTS or DTS-HD, as it always did for plain DTS.  Without this a
      DTS-only receiver would get no sound from a DTS-HD stream: these
      drivers have no DTS decoder to fall back on.
  The code is placed in two ways.  In the first five drivers it takes the
  place of the old choice and of the debug message before it.  In the r2
  drivers of the Ultimo 4K and Duo 4K SE DD+ comes through the same place, for
  its 4x connector, and the DD+ reconnect below starts from there: the code is
  in unused space behind the HDR fix.

DD+ reconnect (Ultimo 4K, Duo 4K SE)
  DD+ passthrough on the 4x connector stays silent when a channel starts
  before its audio can be decoded: at boot, and on encrypted channels, whose
  audio is still scrambled when the decoders start.  When DD+ is routed to
  HDMI the driver forgets the last reported picture width; when
  VIDEO_GET_EVENT then reports the new channel's first picture while DD+
  passthrough is playing, the normal routing is done again once, exactly as
  a zap or an audio track change does it (bcm7335_hdmi_audio_change).  The
  "armed" mark is the width itself (1, which no picture has), so nothing is
  redone during playback.  The code replaces the unused
  BDBG_P_RegisterInstance.

Audio output timebase (Ultimo 4K, Duo 4K SE)
  The driver leaves the HDMI and S/PDIF audio outputs on their default
  timebase 0, which follows the live stream's PCR, while the decoders' STC
  runs on timebase 1, which is free-running.  The two clocks differ by some
  25 to 30 ppm; for DD+ passthrough on the 4x connector that adds up to one
  32 ms frame every 18 to 21 minutes, which the decoder has to drop or repeat:
  the DD+ dropouts on live TV and IPTV.  At the start of every audio routing
  (bcm7335_hdmi_audio_change: zap, audio track change, downmix setting) the
  driver now puts the HDMI and S/PDIF outputs on timebase 1 for DD+
  passthrough, so decoder and outputs share one clock, and back on timebase 0
  for everything else, as before (word 2 of NEXUS_AudioOutputSettings; it is
  only written when it changes).  PCM (MPEG, downmix) must stay on timebase 0:
  with timebase 1 it is silent.  The code goes into unused space just before
  BDBG_P_RegisterInstance.

Ultimo 4K and Duo 4K SE: only known driver files are touched.  The input must
be the 20250706.r2 driver with the gamma fix (patch_dvb_bcm7444_gamma.py) and
nothing else, matching the md5 in MACHINES byte for byte, every site is
checked before it is changed, and the result must match the expected md5
before anything is written.  Wrong-machine and verification failures stop the
build.
The others: a newer driver is patched too, as long as all of the code around
the changes is as expected.
An unknown driver build is left unchanged.

usage: patch_dvb_vuplus4k_audio.py [--machine MACHINE] [--check] INPUT [OUTPUT]

  INPUT      the dvb-bcm*.ko to patch
  OUTPUT     write the result here; without it INPUT is patched in place
  --machine  the MACHINE of the image: an Ultimo 4K or Duo 4K SE driver is refused
             for any other
  --check    say what would happen, change nothing

exit codes: 0 success, 1 verification failure, 2 usage or I/O error, 3 unknown build
"""
import argparse
import hashlib
import os
import shutil
import struct
import sys
import tempfile

# Ultimo 4K, Duo 4K SE: the md5 of the r2 driver after patch_dvb_bcm7444_gamma.py, the
# md5 of the result, and where things are.
MACHINES = (
    dict(
        name="vuultimo4k",
        input="ecfee704c1aad2189f7e72a727a7702d",
        result="b27bda0cf905fd098b850810cc647c4c",
        dts=dict(canpass=0x8f34, hook=0x9040, hook_was=0xe5dd3011, back=0x9054, cave=0x4e510,
                 codec=2908, decoder=2888, bypass_edid=0x2129c),
        dpr=dict(dts_cave=0x4e510, vev=0xd360, nochange=0xd3f8, vev_was=(0xd320, 0xe5940aac), bss_lit=0x4e500,
                 base=0x4c2f0, cave=0x4e5f8, dead=("BDBG_P_RegisterInstance", 0x4e5f4, 0x4e734),
                 change=0x8f64, started=0xb4c, codec=0xb5c, passthrough=0xb50, hdmi=0x888),
        otb=dict(span=(0x4e548, 0x4e5f4), spdif=0xb80)),
    dict(
        name="vuduo4kse",
        input="36134b969df13890c6a3082c1ebf444c",
        result="6167a3366c4544634dfe2828a6df22f8",
        dts=dict(canpass=0x854c, hook=0x8658, hook_was=0xe5940650, back=0x866c, cave=0x4478c,
                 codec=1636, decoder=1616, bypass_edid=0x1fb5c),
        dpr=dict(dts_cave=0x4478c, vev=0xc9b0, nochange=0xca48, vev_was=(0xc970, 0xe59405b4), bss_lit=0x44780,
                 base=0x4bd50, cave=0x44878, dead=("BDBG_P_RegisterInstance", 0x44874, 0x449b4),
                 change=0x857c, started=0x654, codec=0x664, passthrough=0x658, hdmi=0x390),
        otb=dict(span=(0x447c4, 0x44870), spdif=0x688)),
)

R_ARM_NONE, R_ARM_ABS32, R_ARM_CALL = 0, 2, 28


class Refused(Exception):
    pass


def need(cond, text):
    if not cond:
        raise Refused(text)


class Elf:
    """Just enough of an ELF32 little-endian relocatable object."""

    def __init__(self, data):
        self.d = data
        need(data[:6] == b"\x7fELF\x01\x01", "not a 32-bit little-endian ELF file")
        shoff, = struct.unpack_from("<I", data, 0x20)
        shentsize, shnum, shstrndx = struct.unpack_from("<HHH", data, 0x2e)
        raw = [struct.unpack_from("<10I", data, shoff + i * shentsize) for i in range(shnum)]
        stroff = raw[shstrndx][4]
        self.sec = {}
        self.secidx = {}
        for i, s in enumerate(raw):
            end = data.index(b"\0", stroff + s[0])
            name = data[stroff + s[0]:end].decode()
            self.sec[name] = dict(index=i, type=s[1], offset=s[4], size=s[5], link=s[6], info=s[7])
            self.secidx[i] = name
        sym = self.sec[".symtab"]
        strtab = raw[sym["link"]][4]
        self.syms = []
        for i in range(sym["size"] // 16):
            st_name, st_value, st_size, st_info, st_other, st_shndx = struct.unpack_from(
                "<IIIBBH", data, sym["offset"] + i * 16)
            end = data.index(b"\0", strtab + st_name)
            self.syms.append(dict(name=data[strtab + st_name:end].decode(), value=st_value, size=st_size,
                                  type=st_info & 15, shndx=st_shndx))

    def u32(self, sec, addr):
        return struct.unpack_from("<I", self.d, self.sec[sec]["offset"] + addr)[0]

    def p32(self, sec, addr, value):
        struct.pack_into("<I", self.d, self.sec[sec]["offset"] + addr, value & 0xffffffff)

    def rels(self, relsec):
        s = self.sec[relsec]
        return [struct.unpack_from("<II", self.d, s["offset"] + i * 8) + (i,)
                for i in range(s["size"] // 8)]

    def set_rel(self, relsec, index, offset, sym, rtype):
        struct.pack_into("<II", self.d, self.sec[relsec]["offset"] + index * 8,
                         offset, (sym << 8) | rtype)

    def section_sym(self, name):
        want = self.sec[name]["index"]
        hits = [i for i, s in enumerate(self.syms) if s["type"] == 3 and s["shndx"] == want]
        need(len(hits) == 1, "no unique section symbol for " + name)
        return hits[0]

    def sym_named(self, name, shndx=None):
        return [i for i, s in enumerate(self.syms)
                if s["name"] == name and (shndx is None or s["shndx"] == shndx)]

    def func(self, name, size=None):
        """(symbol index, address) of a function in .text."""
        hits = [i for i in self.sym_named(name, self.sec[".text"]["index"]) if self.syms[i]["type"] == 2]
        need(len(hits) == 1, name + " not found")
        need(size is None or self.syms[hits[0]]["size"] == size, "%s is not of %s bytes" % (name, size))
        return hits[0], self.syms[hits[0]]["value"]


def branch(cond, src, dst):
    return (cond << 28) | (0xa << 24) | (((dst - src - 8) >> 2) & 0xffffff)


# DTS-HD on the Solo 4K, Uno 4K, Uno 4K SE, Zero 4K and Duo 4K.
# bcm7335_hdmi_audio_change, from the passthrough test to the call that gets the connector:
# (offset, word, mask, call).  sp + 60 is NEXUS_HdmiOutputStatus.
DTS_CHANGE_SIZE = 692
DTS_SITE = (
    (0x98, 0xe28d103c, 0xffffffff, None),                           # add   r1, sp, #60
    (0x9c, 0xebfffffe, 0xffffffff, "brcm_can_hdmi_passthrough"),
    (0xa0, 0xe2505000, 0xffffffff, None),                           # subs  r5, r0, #0
    (0xa4, 0x0a000020, 0xffffffff, None),                           # beq   decoded audio
    (0xa8, 0xe5945000, 0xfffff000, None),                           # ldr   r5, [r4, #codec]
    (0xac, 0xe355000d, 0xffffffff, None),                           # cmp   r5, #13
    (0xb0, 0x13550023, 0xffffffff, None),                           # cmpne r5, #35
    (0xb4, 0x03a05001, 0xffffffff, None),
    (0xb8, 0x13a05000, 0xffffffff, None),
    (0xbc, 0x1a000016, 0xffffffff, None),                           # bne   plain connector
    (0xc0, 0xe28d1004, 0xffffffff, None),
    (0xc4, 0xe1a00008, 0xffffffff, None),
    (0xc8, 0xebfffffe, 0xffffffff, "NEXUS_HdmiOutput_GetBasicEdidData"),
)
DTS_NEXT = (
    (0xf0, 0xebfffffe, 0xffffffff, "NEXUS_AudioDecoder_GetConnector"),
    (0xf4, 0xe2509000, 0xffffffff, None),                           # subs  r9, r0, #0
    (0xf8, 0x1a000005, 0xffffffff, None),                           # bne   done
)
# 0xcc .. 0xec as the compilers of the vendor ordered them; None: ldr r0, [r4, #decoder]
DTS_OLD_ADDR = 0xcc
DTS_OLD = (
    # (codec), byte, message, printk, byte, decoder, choice
    (None, 0xe5dd2011, 0xe59f01cc, 0xebfffffe, 0xe5dd3011, None, 0xe3530002, 0x83a01004, 0x93a01003),
    (None, 0xe59f01d0, 0xe5dd2011, 0xebfffffe, None, 0xe5dd3011, 0xe3530002, 0x83a01004, 0x93a01003),
)
DTS_PRINTK = 0xd8
NOP = 0xe1a00000


def dts_new_code(load_decoder):
    return (0xebfffffe,                                             # bl    proc_get_hdmi_bypass_edid
            0xe3a01004,                                             # mov   r1, #4        16x: DTS-HD
            0xe3500000,                                             # cmp   r0, #0
            0x05dd32c1,                                             # ldrbeq r3, [sp, #705]
            0x03530000,                                             # cmpeq r3, #0
            0x03a01002,                                             # moveq r1, #2        1x: core only
            load_decoder,                                           # ldr   r0, [r4, #decoder]
            NOP, NOP)
# sp + 705: audioCodecSupported[13] of the status, the array is at 632

# brcm_can_hdmi_passthrough: the test is found by its two compares
CAN_SIZE = 160
CAN_OLD, CAN_NEW, CAN_NEXT = 0xe350001a, 0xe350000d, 0x13500009     # cmp r0, #26 / #13; cmpne r0, #9


def dts_expect(elf, rels, base, table):
    for off, word, mask, call in table:
        have = rels.get(base + off)
        name = elf.syms[have[0]]["name"] if have and have[1] == R_ARM_CALL else have
        need(elf.u32(".text", base + off) & mask == word and name == call,
             "bcm7335_hdmi_audio_change+0x%x is not as expected" % off)


def apply_dts_in_place(elf):
    """DTS-HD where only DTS-HD uses the choice between 16x and 4x.  False: it is there already."""
    can = elf.func("brcm_can_hdmi_passthrough", CAN_SIZE)[1]
    base = elf.func("bcm7335_hdmi_audio_change", DTS_CHANGE_SIZE)[1]
    rels = {}
    for off, info, i in elf.rels(".rel.text"):
        if base <= off < base + DTS_CHANGE_SIZE:
            need(off not in rels, "unexpected relocation at .text+0x%x" % off)
            rels[off] = (info >> 8, info & 0xff, i)

    tests = [a for a in range(can, can + CAN_SIZE - 4, 4)
             if elf.u32(".text", a) in (CAN_OLD, CAN_NEW) and elf.u32(".text", a + 4) == CAN_NEXT]
    need(len(tests) == 1, "the test for DTS in brcm_can_hdmi_passthrough is not as expected")
    dts_expect(elf, rels, base, DTS_SITE)
    dts_expect(elf, rels, base, DTS_NEXT)
    # further down the function loads the same decoder for the plain connector
    plain = elf.u32(".text", base + 0x11c)
    need(plain & 0xfffff000 == 0xe5940000 and elf.u32(".text", base + 0x104) == plain,
         "the decoder in bcm7335_hdmi_audio_change is not where it was")

    first = base + DTS_OLD_ADDR
    have = tuple(elf.u32(".text", first + 4 * i) for i in range(9))
    calls = {off - base: (elf.syms[rel[0]]["name"], rel[1]) for off, rel in rels.items()
             if first <= off < first + 36}
    choice = have == dts_new_code(plain) and \
        calls == {DTS_OLD_ADDR: ("proc_get_hdmi_bypass_edid", R_ARM_CALL)}
    test = elf.u32(".text", tests[0]) == CAN_NEW
    if choice and test:
        return False
    need(not choice and not test, "DTS-HD is patched in part")

    load_codec = elf.u32(".text", base + 0xa8) & 0xfff | 0xe5941000    # ldr r1, [r4, #codec]
    known = [tuple(plain if w is None else w for w in (load_codec,) + old[1:]) for old in DTS_OLD]
    need(have in known, "the connector choice in bcm7335_hdmi_audio_change is not as expected")
    need(calls == {DTS_PRINTK: ("printk", R_ARM_CALL)}, "the message in bcm7335_hdmi_audio_change is not as expected")

    elf.p32(".text", tests[0], CAN_NEW)
    for i, word in enumerate(dts_new_code(plain)):
        elf.p32(".text", first + 4 * i, word)
    # the relocation of the message becomes the one of the new call
    elf.set_rel(".rel.text", rels[base + DTS_PRINTK][2], first, elf.func("proc_get_hdmi_bypass_edid")[0], R_ARM_CALL)
    return True


def apply_dts(elf, m):
    """DTS-HD on the Ultimo 4K and Duo 4K SE, where DD+ uses the choice too."""
    t = m["dts"]
    AL, EQ, NE = 0xe, 0x0, 0x1
    cave = t["cave"]

    # brcm_can_hdmi_passthrough: "codec 26 or 9" -> "codec 13 or 9".  Codec 26
    # (DTS legacy) cannot be selected by any bypass mode.
    need(elf.u32(".text", t["canpass"]) == 0xe350001a, "passthrough check is not 'cmp r0, #26'")
    need(elf.u32(".text", t["canpass"] + 4) == 0x13500009, "passthrough check is not 'cmpne r0, #9'")
    elf.p32(".text", t["canpass"], 0xe350000d)                # cmp r0, #13

    # Connector choice, in the dead code behind the HDR fix's cave.  The HDMI
    # status is at sp+60 here and its audioCodecSupported[] at +632, so
    # audioCodecSupported[13 = DTS-HD] is at sp+705.
    need(elf.u32(".text", t["hook"]) == t["hook_was"], "connector site is not as expected")
    need(elf.u32(".text", t["back"]) == 0xebfffffe, "connector site does not end in the GetConnector call")
    done = cave + 44
    code = [0xe5943000 | t["codec"],                          # ldr   r3, [r4, #codec]
            0xe3a01003,                                       # mov   r1, #3       4x: DD+
            0xe3530008,                                       # cmp   r3, #8
            branch(EQ, cave + 12, done),                      # beq   done
            branch(AL, cave + 16, t["bypass_edid"]) | 0x01000000,  # bl proc_get_hdmi_bypass_edid
            0xe3a01004,                                       # mov   r1, #4       16x: DTS-HD
            0xe3500000,                                       # cmp   r0, #0
            branch(NE, cave + 28, done),                      # bne   done
            0xe5dd32c1,                                       # ldrb  r3, [sp, #705]
            0xe3530000,                                       # cmp   r3, #0
            0x03a01002,                                       # moveq r1, #2       1x: core only
            0xe5940000 | t["decoder"],                        # done: ldr r0, [r4, #decoder]
            branch(AL, cave + 48, t["back"])]                 # b     back
    for off, info, i in elf.rels(".rel.text"):
        need(not (cave <= off < cave + 4 * len(code)) or (info & 0xff) == R_ARM_NONE,
             "a relocation still applies to the code cave at .text+0x%x" % off)
    for i, word in enumerate(code):
        elf.p32(".text", cave + 4 * i, word)
    elf.p32(".text", t["hook"], branch(AL, t["hook"], cave))


def apply_dpr(elf, m):
    """DD+ reconnect: once the new channel's first picture is there (and so, on
    an encrypted channel, the stream is descrambled), redo the audio routing."""
    t = m["dpr"]
    AL, EQ, NE = 0xe, 0x0, 0x1
    dts, vev, cave, lit = t["dts_cave"], t["vev"], t["cave"], t["bss_lit"]
    need(elf.u32(".text", dts + 12) == branch(EQ, dts + 12, dts + 44),
         "DD+ branch of the DTS-HD connector code is not as expected")
    need(elf.u32(".text", vev) == 0xe59d2104 and elf.u32(".text", t["vev_was"][0]) == t["vev_was"][1],
         "VIDEO_GET_EVENT size change is not as expected")
    text = elf.sec[".text"]
    for name, addr in (("bcm7335_hdmi_audio_change", t["change"]),
                       ("source_width", t["base"] + 0x364)):
        hit = elf.sym_named(name)
        need(len(hit) == 1 and elf.syms[hit[0]]["value"] == addr, name + " is not where expected")
    hit = [r for r in elf.rels(".rel.text") if r[0] == lit]
    need(len(hit) == 1 and (hit[0][1] >> 8) == elf.section_sym(".bss") and (hit[0][1] & 0xff) == R_ARM_ABS32
         and elf.u32(".text", lit) == t["base"], "the .bss address in the HDR code is not as expected")
    # the code goes into a dead debug function: it must be there and unused
    dname, dlo, dhi = t["dead"]
    hit = elf.sym_named(dname, text["index"])
    need(len(hit) == 1 and elf.syms[hit[0]]["value"] == dlo, dname + " is not where expected")
    for relsec in [n for n, s in elf.sec.items() if s["type"] == 9]:
        for off, info, i in elf.rels(relsec):
            need((info >> 8) != hit[0], dname + " is referenced from " + relsec)

    # arm: the DD+ branch sets the last reported picture width to 1, a width
    # no picture has.  The new channel's first picture is then always reported
    # as a size change, and only that one change triggers the reconnect: a
    # width that drops to 0 and comes back during playback does not.
    arm, vc = cave, cave + 16
    code = [0xe51f2000 | (arm + 8 - lit),                        # ldr r2, =.bss base
            0xe3a03001,                                          # mov r3, #1  (armed)
            0xe5823364,                                          # str r3, [r2, #0x364]  source_width
            branch(AL, arm + 12, dts + 44)]                      # b    (connector choice)
    # VIDEO_GET_EVENT size change: r1 new width, r3 .bss base, r4 device + 0x3000
    need(elf.u32(".text", t["nochange"]) == 0xe59d2108, "VIDEO_GET_EVENT no-change path is not as expected")
    # At the first picture: redo the normal routing, as a zap or a track change
    # does - bcm7335_hdmi_audio_change(device, hdmi, 1) stops the decoders,
    # swaps the HDMI and S/PDIF inputs and starts the decoders again.  HDMI is
    # never left without an input.
    out, skip = vc + 4 * 20, vc + 4 * 23
    body = [0xe92d500f,                                          # push {r0-r3, ip, lr}
            0xe5932364, 0xe3520001, None,                        # armed (last width 1)?  else out
            0xe3510000, None,                                    # no picture yet: skip, stay armed
            0xe5942000 | t["started"], 0xe3520000, None,         # audio running?
            0xe5942000 | t["codec"], 0xe3520008, None,           # DD+?
            0xe5942000 | t["passthrough"], 0xe3520000, None,     # passthrough?
            0xe2440a03,                                          # sub r0, r4, #0x3000   device
            0xe2841a02, 0xe5911000 | t["hdmi"],                  # ldr r1, [r4 + 0x2000 + hdmi]
            0xe3a02001,                                          # mov r2, #1            passthrough
            None,                                                # bl bcm7335_hdmi_audio_change
            0xe8bd500f,                                          # out: pop {r0-r3, ip, lr}
            0xe59d2104,                                          # ldr r2, [sp, #0x104]  (replaced)
            None,                                                # b back (size change event)
            0xe8bd500f,                                          # skip: pop {r0-r3, ip, lr}
            None]                                                # b no-change path (no event)
    for k, (c, dst) in {3: (NE, out), 5: (EQ, skip), 8: (EQ, out), 11: (NE, out),
                        14: (EQ, out)}.items():
        body[k] = branch(c, vc + 4 * k, dst)
    body[19] = branch(AL, vc + 4 * 19, t["change"]) | 0x01000000
    body[22] = branch(AL, vc + 4 * 22, vev + 4)
    body[24] = branch(AL, vc + 4 * 24, t["nochange"])
    need(body[20] == 0xe8bd500f and body[23] == 0xe8bd500f, "internal: layout")
    code += body
    # fill a fixed span of 32 words
    need(len(code) <= 32, "internal: code too long")
    code += [0xe320f000] * (32 - len(code))                      # nop
    end = cave + 4 * len(code)
    need(dlo <= cave and end <= dhi, "internal: code does not fit")
    # nothing may still relocate the new code
    for off, info, i in elf.rels(".rel.text"):
        if cave <= off < end and (info & 0xff) != R_ARM_NONE:
            elf.set_rel(".rel.text", i, off, info >> 8, R_ARM_NONE)
    for k, w in enumerate(code):
        elf.p32(".text", cave + 4 * k, w)
    elf.p32(".text", dts + 12, branch(EQ, dts + 12, arm))
    elf.p32(".text", vev, branch(AL, vev, vc))


def apply_otb(elf, m):
    """Audio output timebase: at the start of every audio routing
    (bcm7335_hdmi_audio_change) put the HDMI and S/PDIF audio outputs on
    timebase 1 for DD+ passthrough and on timebase 0 for everything else."""
    t, o = m["dpr"], m["otb"]
    AL, EQ = 0xe, 0x0
    entry = t["change"]
    need(elf.u32(".text", entry) == 0xe92d43f0, "audio routing does not start with the expected push")
    for off, info, i in elf.rels(".rel.text"):
        need(not (entry <= off < entry + 4) or (info & 0xff) == R_ARM_NONE,
             "a relocation applies to the audio routing entry")
    lo, hi = o["span"]
    T = lo
    SET = T + 4 * 23
    code = [0xe92d401f,                                          # push {r0-r4, lr}
            0xe3a04000,                                          # r4 = 0
            0xe3520000, branch(EQ, T + 12, T + 32),              # passthrough off: timebase 0
            0xe2803a03, 0xe5933000 | t["codec"],                 # codec
            0xe3530008, 0x03a04001,                              # DD+: timebase 1
            0xe1a00001, 0xebfffffe,                              # NEXUS_HdmiOutput_GetAudioConnector(hdmi)
            0xe1a01004, branch(AL, T + 44, SET) | 0x01000000,    # set(connector, r4)
            0xe59d0000, 0xe2800a03, 0xe5900000 | o["spdif"],     # S/PDIF output handle
            0xe3500000, branch(EQ, T + 64, T + 80),
            0xebfffffe,                                          # NEXUS_SpdifOutput_GetConnector
            0xe1a01004, branch(AL, T + 76, SET) | 0x01000000,    # set(connector, r4)
            0xe8bd401f,                                          # pop {r0-r4, lr}
            0xe92d43f0,                                          # the routing's own push
            ]
    code.append(branch(AL, T + 4 * len(code), entry + 4))        # back into the routing
    assert T + 4 * len(code) == SET
    code += [0xe92d4070, 0xe24ddd02,                             # set: push {r4-r6, lr}; sub sp, #0x80
             0xe1a04000, 0xe1a05001,                             # r4 = output, r5 = timebase
             0xe1a0100d, 0xebfffffe,                             # NEXUS_AudioOutput_GetSettings
             0xe59d3008, 0xe1530005,                             # settings word 2 (timebase)
             branch(EQ, SET + 32, SET + 52),                     # already right: leave it
             0xe58d5008,
             0xe1a00004, 0xe1a0100d, 0xebfffffe,                 # NEXUS_AudioOutput_SetSettings
             0xe28ddd02, 0xe8bd8070]                             # add sp, #0x80; pop {r4-r6, pc}
    need(lo + 4 * len(code) <= hi, "audio timebase code does not fit")
    code += [0xe320f000] * ((hi - lo) // 4 - len(code))          # nop: always the whole span
    calls = ((T + 36, "NEXUS_HdmiOutput_GetAudioConnector"), (T + 68, "NEXUS_SpdifOutput_GetConnector"),
             (SET + 20, "NEXUS_AudioOutput_GetSettings"), (SET + 48, "NEXUS_AudioOutput_SetSettings"))
    syms = []
    for at, name in calls:
        hit = elf.sym_named(name, 0)
        need(len(hit) == 1, name + " is not imported")
        syms.append(hit[0])
    # nothing else may relocate the span; the relocations come from the unused
    # rest of the dead debug function after the reconnect code
    for off, info, i in elf.rels(".rel.text"):
        if lo <= off < hi and (info & 0xff) != R_ARM_NONE:
            elf.set_rel(".rel.text", i, off, info >> 8, R_ARM_NONE)
    dname, dlo, dhi = t["dead"]
    spare = sorted((off, i) for off, info, i in elf.rels(".rel.text")
                   if t["cave"] + 0x80 <= off < dhi and (info & 0xff) != R_ARM_NONE)
    need(len(spare) >= len(calls), "not enough spare relocations")
    for (off, i), (at, name), sym in zip(spare, calls, syms):
        elf.set_rel(".rel.text", i, at, sym, R_ARM_CALL)
    for k, w in enumerate(code):
        elf.p32(".text", lo + 4 * k, w)
    elf.p32(".text", entry, branch(AL, entry, T))


def say(text):
    print("patch_dvb_vuplus4k_audio: " + text)
    sys.stdout.flush()


def fail(text, code=1):
    sys.stdout.flush()
    print("patch_dvb_vuplus4k_audio: ERROR: " + text, file=sys.stderr)
    sys.exit(code)


def write_atomic(path, data, mode_from):
    """Write through a temp file in the same directory, then rename."""
    fd, tmp = tempfile.mkstemp(prefix=".fix-", dir=os.path.dirname(os.path.abspath(path)))
    try:
        with os.fdopen(fd, "wb") as f:
            f.write(data)
        shutil.copymode(mode_from, tmp)
        os.replace(tmp, path)
    except BaseException:
        if os.path.exists(tmp):
            os.unlink(tmp)
        raise


STEPS = (("DTS-HD", apply_dts), ("DD+ reconnect", apply_dpr), ("audio output timebase", apply_otb))


def patch_in_place(args, data):
    """A driver that is not in MACHINES: DTS-HD alone, if its code is as expected."""
    if args.machine in [m["name"] for m in MACHINES]:
        say("Unknown driver %s (md5 %s). Expected the %s driver after the gamma fix." % (
            args.input, hashlib.md5(data).hexdigest(), args.machine))
        return 3
    try:
        changed = apply_dts_in_place(Elf(data))
        need(not changed or not apply_dts_in_place(Elf(data)), "the result is not as expected")
    except (Refused, struct.error, ValueError, IndexError, KeyError) as e:
        say("%s: %s - NOT patching" % (args.input, e))
        return 3
    if args.check:
        say("%s: %s" % (args.input, "would get: DTS-HD" if changed else "already has the fix"))
        return 0
    if changed or args.output:
        write_atomic(args.output or args.input, data, args.input)
    say("%s: %s, sha256 %s" % (args.input, "applied: DTS-HD" if changed else "already has the fix",
                               hashlib.sha256(data).hexdigest()))
    return 0


def main():
    ap = argparse.ArgumentParser(
        description="Apply the audio fixes to the dvb-bcm*.ko of a Vu+ 4K receiver "
                    "(Ultimo 4K and Duo 4K SE: after the gamma fix).")
    ap.add_argument("input", help="dvb-bcm*.ko to patch")
    ap.add_argument("output", nargs="?", help="write the result here instead of patching in place")
    ap.add_argument("--machine", help="MACHINE of the image")
    ap.add_argument("--check", action="store_true", help="say what would happen, change nothing")
    args = ap.parse_args()

    try:
        with open(args.input, "rb") as f:
            data = bytearray(f.read())
    except OSError as e:
        fail("cannot read %s: %s" % (args.input, e), 2)

    md5 = hashlib.md5(data).hexdigest()
    for m in MACHINES:
        if md5 in (m["input"], m["result"]):
            break
    else:
        return patch_in_place(args, data)

    what = "%s dvb-bcm7444.ko" % m["name"]
    if args.machine and args.machine != m["name"]:
        fail("%s is the %s, but MACHINE is %s - nothing changed" % (args.input, what, args.machine))

    if md5 == m["result"]:
        say("%s: %s already has the fixes (md5 %s)" % (args.input, what, md5))
        if args.output and not args.check:
            write_atomic(args.output, data, args.input)
            say("copied unchanged to %s" % args.output)
        return 0

    try:
        elf = Elf(data)
        for label, fn in STEPS:
            fn(elf, m)
        out = hashlib.md5(data).hexdigest()
        need(out == m["result"], "result md5 %s is not the expected %s" % (out, m["result"]))
    except Refused as e:
        fail("%s: %s - nothing changed" % (args.input, e))

    fixes = ", ".join(label for label, fn in STEPS)
    if args.check:
        say("%s: %s, would get: %s (md5 %s -> %s)" % (args.input, what, fixes, md5, out))
        return 0
    write_atomic(args.output or args.input, data, args.input)
    say("%s: %s, applied: %s -> %s (md5 %s)" % (args.input, what, fixes, args.output or args.input, out))
    return 0


if __name__ == "__main__":
    sys.exit(main())
