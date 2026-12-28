#!/usr/bin/env python3
"""Patch the platform-util dvb.ko (gbquad4kpro, vuduo4klite) so multistream (MIS)
transponders lock on the BCM45308X tuner.

dev_fe_73xx_set_frontend picks a FIXED Nexus acquisition mode from the DVB
modulation (QPSK/8PSK/APSK) even when a stream id (ISI) is requested, so a
multistream/ACM transponder never locks.  The working VU+ Duo 4K SE driver forces
NEXUS_FrontendSatelliteMode_eDvbs2Acm (0x12) whenever stream_id != -1.  This patch
does the same: the 14 instructions that decode DTV_STREAM_ID into the Nexus
misMode / streamId / plsMode / plsCode fields are rewritten in place so that they
also store mode = 0x12.  Tunes without a stream id (stream_id == -1) are untouched.
The file size does not change.

The script does not depend on a particular driver build: it parses the ELF, finds
dev_fe_73xx_set_frontend, locates the stream id block by its instruction pattern and
derives the stack offsets (they differ between builds) from the block itself.  If
anything does not look as expected it stops with exit status 2 and leaves the file
untouched. Already patched drivers and drivers with native ACM are left alone (exit 0).

Usage: patch_dvb_acm.py [--check] <path/to/dvb.ko>
  --check   only report what would be done, do not write
Exit status: 0 patched / already patched / native ACM, 2 unrecognised build, 1 usage.

Tested with gbquad4kpro 20200723, 20250326, 20260824 and 20261020,
and with vuduo4klite 20260911, 20261026 and 20261218.
The vuduo4klite 20261218 driver already sets ACM in the stream ID block.
"""
from hashlib import sha256
from struct import pack_into, unpack_from
from sys import argv, exit

FUNC = "dev_fe_73xx_set_frontend"
ACM_MODE = 0x12                                 # NEXUS_FrontendSatelliteMode_eDvbs2Acm

# fixed instruction words of the stream id block (ARM, little endian)
LSR_R1_R3_26 = 0xe1a01d23                       # lsr   r1, r3, #26        (pls_mode)
MOV_R2_1 = 0xe3a02001                           # mov   r2, #1
CMP_R1_R2 = 0xe1510002                          # cmp   r1, r2
UBFX_R0_R3 = 0xe7f10453                         # ubfx  r0, r3, #8, #18    (pls_code)
STRB_R3_SP = 0xe5cd3000                         # strb  r3, [sp, #x]       (streamId)
STRB_R2_SP = 0xe5cd2000                         # strb  r2, [sp, #x]       (misMode)
MOVEQ_R3_2 = 0x03a03002
BEQ_P3 = 0x0a000003
CMP_R1_2 = 0xe3510002
STRNE_R2_SP = 0x158d2000                        # strne r2, [sp, #x]
BNE_P1 = 0x1a000001
MOV_R3_0 = 0xe3a03000
STR_R2_SP = 0xe58d2000                          # str   r2, [sp, #x]
STR_R3_SP = 0xe58d3000                          # str   r3, [sp, #x]
STR_R0_SP = 0xe58d0000                          # str   r0, [sp, #x]
ADD_R0_SP = 0xe28d0000                          # add   r0, sp, #x
TST_R3_FLAG = 0xe3130301                        # tst   r3, #0x4000000     (FE_CAN_MULTISTREAM)
CMN_R3_1 = 0xe3730001                           # cmn   r3, #1             (stream_id == -1 ?)
BLOCK_WORDS = 14


class Refuse(Exception):
    pass


def u32(b, o):
	return unpack_from("<I", b, o)[0]


def parse_elf(d):
    """Return (text_file_offset, func_start, func_size) for FUNC in .text."""
    if d[:4] != b"\x7fELF" or d[4] != 1 or d[5] != 1:
        raise Refuse("not a 32-bit little endian ELF")
    if unpack_from("<H", d, 18)[0] != 40:
        raise Refuse("not an ARM object")
    shoff = u32(d, 32)
    shentsize, shnum, shstrndx = unpack_from("<HHH", d, 46)
    raw = [unpack_from("<IIIIIIIIII", d, shoff + x * shentsize) for x in range(shnum)]
    stro = raw[shstrndx][4]
    secs = {}
    for i, r in enumerate(raw):
        s = stro + r[0]
        secs[d[s:d.index(b"\0", s)].decode()] = (i, r)
    for need in (".text", ".symtab", ".strtab"):
        if need not in secs:
            raise Refuse("no " + need)
    text_idx, text = secs[".text"]
    sym, strtab = secs[".symtab"][1], secs[".strtab"][1]
    found = []
    for o in range(sym[4], sym[4] + sym[5], 16):
        st_name, st_value, st_size, st_info, _other, st_shndx = unpack_from("<IIIBBH", d, o)
        if st_shndx != text_idx or (st_info & 0xf) != 2:
            continue
        s = strtab[4] + st_name
        if d[s:d.index(b"\0", s)].decode() == FUNC:
            found.append((st_value, st_size))
    if len(found) != 1:
        raise Refuse("%s not found (%d symbols)" % (FUNC, len(found)))
    return text[4], found[0][0], found[0][1]


def old_block(sid):
    """The 14 words of the original code for a streamId store at [sp,#sid]."""
    mis, pls, code = sid - 1, sid + 3, sid + 7
    return [LSR_R1_R3_26, MOV_R2_1, CMP_R1_R2, UBFX_R0_R3,
            STRB_R3_SP | sid, STRB_R2_SP | mis, MOVEQ_R3_2, BEQ_P3,
            CMP_R1_2, STRNE_R2_SP | pls, BNE_P1, MOV_R3_0,
            STR_R3_SP | pls, STR_R0_SP | code]


def new_block(sid):
    """Same stores as before, plus mode = ACM.  mode is the first member of the settings
    struct (at [sp,#mode]); misMode is 0x70 bytes after it in every Nexus build seen."""
    mis, pls, code = sid - 1, sid + 3, sid + 7
    mode = mis - 0x70
    return [LSR_R1_R3_26,
            UBFX_R0_R3,
            STRB_R3_SP | sid,                   # streamId = ISI
            MOV_R2_1,
            STRB_R2_SP | mis,                   # misMode  = 1
            0xe3a03000 | ACM_MODE,              # mov r3, #0x12
            STR_R3_SP | mode,                   # mode     = eDvbs2Acm
            0xe3a03001,                         # mov r3, #1   (Root)
            0xe3510001,                         # cmp r1, #1
            0x03a03002,                         # moveq r3, #2 (Gold)
            0xe3510002,                         # cmp r1, #2
            0x03a03000,                         # moveq r3, #0 (Combo -> auto)
            STR_R3_SP | pls,                    # plsMode
            STR_R0_SP | code]                   # plsCode


def vendorBlock(sid):
	"""Vu+ inserts mov r2, #0x12 and str r2, [sp, #mode] after the shift."""
	mode = sid - 1 - 0x70
	return [LSR_R1_R3_26, 0xe3a02000 | ACM_MODE, STR_R2_SP | mode, *old_block(sid)[1:]]


def find_sites(words, builder, sid_pos):
	"""Match the complete block using the streamId store to derive its stack offsets."""
	hits = []
	for i in range(len(words) - sid_pos):
		if words[i] != LSR_R1_R3_26:
			continue
		sid = words[i + sid_pos] & 0xfff
		if 0x71 <= sid < 0xf00:
			block = builder(sid)
			if words[i:i + len(block)] == block:
				hits.append((i, sid))
	return hits


def patch(data):
	textOffset, start, size = parse_elf(data)
	if size % 4 or size < 4 * BLOCK_WORDS:
		raise Refuse(f"unexpected function size {size}")
	base = textOffset + start
	words = [u32(data, base + 4 * x) for x in range(size // 4)]

	# The streamId store is at a different index in each instruction sequence.
	patched = find_sites(words, new_block, 2)
	native = find_sites(words, vendorBlock, 6)
	hits = patched + native + find_sites(words, old_block, 4)
	if len(hits) != 1:
		raise Refuse(f"stream id block not recognised ({len(hits)} candidates)")
	index, sid = hits[0]
	mode = sid - 1 - 0x70
	at = start + 4 * index

	# All three layouts must use the same satellite settings and stream ID guards.
	if ADD_R0_SP | mode not in words:
		raise Refuse(f"settings struct base [sp,#{mode:#x}] not passed to GetDefaultSatelliteSettings")
	if words.count(STR_R3_SP | mode) < 2:
		raise Refuse(f"mode stores not found at [sp,#{mode:#x}]")
	if TST_R3_FLAG not in words[:index] or CMN_R3_1 not in words[:index]:
		raise Refuse("FE_CAN_MULTISTREAM / stream_id == -1 checks not found before the block")
	if patched or native:
		return None, dict(already=True, native=bool(native), at=at)

	out = bytearray(data)
	for offset, word in enumerate(new_block(sid)):
		pack_into("<I", out, textOffset + at + 4 * offset, word)
	return bytes(out), dict(already=False, at=at, sid=sid, mode=mode)


def main():
	args = argv[1:]
	check = args[:1] == ["--check"]
	if check:
		args = args[1:]
	if len(args) != 1:
		print(__doc__)
		return 1
	path = args[0]
	with open(path, "rb") as source:
		data = source.read()
	try:
		out, info = patch(data)
	except Refuse as error:
		print(f"patch_dvb_acm: {error} - NOT patching {path}")
		return 2
	location = f"block at .text+{info['at']:#x}"
	if info["already"]:
		state = "has native ACM support" if info["native"] else "is already patched"
		print(f"patch_dvb_acm: {path} {state} ({location}), nothing to do")
		return 0
	location += f", mode slot [sp,#{info['mode']:#x}]"
	if check:
		print(f"patch_dvb_acm: {path} can be patched ({location}), not writing (--check)")
		return 0
	assert len(out) == len(data)
	with open(path, "wb") as destination:
		destination.write(out)
	print(f"patch_dvb_acm: patched {path} ({location}, sha256 {sha256(out).hexdigest()})")
	return 0


if __name__ == "__main__":
	exit(main())
