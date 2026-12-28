# Fills in the boot script templates of meta-wetek (boot.cmd.in for the SD
# card, boot-emmc.cmd.in for the eMMC). The eMMC layout is described in
# docs/RECOVERY.md; wetek-recovery.py and wetek-bootsync use the same
# numbers.
#   make-bootscript.py [--sd-kernel-start-mib N] <template> <bootmenu.bin> <output>
from argparse import ArgumentParser
from re import findall, search
from struct import unpack_from

MIB = 2048  # sectors
SD_DEV = 0
SD_KERNEL_START = 68 * MIB
EMMC_KERNEL_START = 108 * MIB
KERNEL_SECTORS = 32 * MIB
EMMC_RECOVERY_START = 140 * MIB
RECOVERY_SECTORS = 32 * MIB
RAW_START = 620 * MIB
SCRIPT_SECTOR = RAW_START
BD_SECTOR = RAW_START + 512        # +256 KiB, marker of the installation
MENU_SECTOR = RAW_START + MIB      # +1 MiB, read as 0x7f8 sectors
MENU_LIMIT = 0x7f8 * 512           # the menu keeps its data at 0x3100000
SPLASH_SECTOR = RAW_START + 2 * MIB  # +2 MiB, read as 4 MiB
# Memory of the boot scripts. Never 0x5000000..0x7300000: BL31 (3 MiB) and
# the secure OS BL32 (32 MiB at 0x5300000, meson-gx.dtsi) own it, a read
# there ends in a synchronous abort and a reset (measured 10.12.2026 at
# 0x6040000). Also clear of the menu (0x3000000..0x3300000), text files
# (0x7800000), the kernel (0x8000000, 32 MiB), BL31 at 0x10000000 and the
# logo framebuffer (0x3d800000, 0x3f800000 with the U-Boot of 2016):
#   0x20000000  p1 FAT of the eMMC, read whole for the menu (go --fat)
#   0x22000000  boot data built by the menu (0xc000 bytes)
#   0x22010000  first sector of the eMMC recovery (uImage magic)
#   0x22100000  boot.scr of the eMMC (wetek_emmc in the U-Boot environment)
P1_SECTOR = 4 * MIB
P1_SECTORS = 32 * MIB
P1_ADDR = 0x20000000
# The partitions of the eMMC for Linux, EMMC_BLKDEVPARTS of wetek-recovery.py.
# The recovery puts them into the U-Boot environment too (wetek_emmcparts), but
# U-Boot sets that back to the factory values in some cases, and without them
# the kernel starts and finds no root.
EMMC_BLKDEVPARTS = "blkdevparts=mmcblk0:32M@4M(wetekboot),32M@108M(wetekkernel),-@836M(wetekroot),32M@140M(wetekrecovery)"
BD_ADDR = 0x22000000
# boot data built by the boot menu (fat.h): STARTUP 0x400, STARTUP_ONCE
# 0x800, settings.txt 0x1000, bootconfig.txt 0x2000, STARTUP_1..32 from
# 0x4000, 0x400 each
SLOTS = 32


def record(slot):
	return BD_ADDR + 0x4000 + 0x400 * (slot - 1)


def emmcMenuSlots():
	return "\n".join(
		f'if test "x${{wetekmenu}}" != "x" && test "x${{wetekbd}}" != "x"; then if itest.b *0x{record(n):x} != 0; then cp.b 0x{record(n):x} 0x3202000 0x3e8; go 0x3000000 --add {n} 3e8 1; fi; fi'
		for n in range(1, SLOTS + 1))


def emmcSelectSlot():
	return "\n".join(
		f'if test "${{wetekkdev}}" = "1" && test "${{wetekselected}}" = "{n}" && test "x${{wetekbd}}" != "x"; then if itest.b *0x{record(n):x} != 0; then env import -t 0x{record(n):x} 0x3e8; fi; fi'
		for n in range(1, SLOTS + 1))


def sdSlotLoops(guard, dev):
	# STARTUP_1..32 of the SD card; cfgload reads line by line, so the
	# numbers are split up like "1 2 3 4 5 6 7 8" (lines of 230 characters
	# were tested on the box)
	groups, group = [], []
	for n in range(1, SLOTS + 1):
		if group and len(" ".join(map(str, group + [n]))) > 15:
			groups.append(group)
			group = []
		group.append(n)
	groups.append(group)
	return "\n".join(
		f'if {guard}; then for n in {" ".join(map(str, g))}; do if fatsize mmc {dev}:1 STARTUP_${{n}} && itest.l ${{filesize}} -le 0x3e8 && fatload mmc {dev}:1 0x3202000 STARTUP_${{n}}; then go 0x3000000 --add ${{n}} ${{filesize}} {dev}; fi; done; fi'
		for g in groups)


def fill(template, menuWord, sdKernelStart=SD_KERNEL_START):
	values = {
		"DEV": str(SD_DEV),
		"SD_KERNEL_START": f"0x{sdKernelStart:x}",
		"EMMC_KERNEL_START": f"0x{EMMC_KERNEL_START:x}",
		"KERNEL_SECTORS": f"0x{KERNEL_SECTORS:x}",
		"REC_SECTOR": f"0x{EMMC_RECOVERY_START:x}",
		"REC_SECTORS": f"0x{RECOVERY_SECTORS:x}",
		"SCRIPT_SECTOR": f"0x{SCRIPT_SECTOR:x}",
		"BD_SECTOR": f"0x{BD_SECTOR:x}",
		"MENU_SECTOR": f"0x{MENU_SECTOR:x}",
		"SPLASH_SECTOR": f"0x{SPLASH_SECTOR:x}",
		"MENU_LO": f"0x{menuWord & 0xffff:04x}",
		"MENU_HI": f"0x{menuWord >> 16:04x}",
		"EMMC_MENU_SLOTS": emmcMenuSlots(),
		"EMMC_SELECT_SLOT": emmcSelectSlot(),
		"EMMC_BLKDEVPARTS": EMMC_BLKDEVPARTS,
		"P1_SECTOR": f"0x{P1_SECTOR:x}",
		"P1_SECTORS": f"0x{P1_SECTORS:x}",
		"P1_ADDR": f"0x{P1_ADDR:x}",
		"SD_MENU_SLOTS": sdSlotLoops('test "x${wetekmenu}" != "x"', SD_DEV),
		"SD_MENU_SLOTS_EMMC": sdSlotLoops('test "x${wetekmsd}" != "x"', SD_DEV),
	}
	for name in set(findall(r"@([A-Z][A-Z0-9_]*)@", template)):
		if name not in values:
			raise ValueError(f"unknown placeholder @{name}@")
		template = template.replace(f"@{name}@", values[name])
	if "@" in "".join(findall(r"@[A-Za-z0-9_]+@", template)):
		raise ValueError("placeholder left over")
	if any(search(r"itest\.l\s+\*", line) for line in template.splitlines() if not line.lstrip().startswith("#")):
		# reads 8 bytes on the 64-bit WeTek U-Boot, never equal to a 32-bit value
		raise ValueError("itest.l on memory never matches on this U-Boot, use itest.w")
	for line in template.splitlines():
		# cfgload reads boot.ini line by line; the longest line tested on the
		# box had 230 characters
		if len(line) > 230:
			raise ValueError(f"line too long ({len(line)}): {line[:60]}")
	return template


if __name__ == "__main__":
	parser = ArgumentParser(description="Fill in a meta-wetek boot script template.")
	parser.add_argument("--sd-kernel-start-mib", type=int, default=SD_KERNEL_START // MIB)
	parser.add_argument("template")
	parser.add_argument("bootmenu")
	parser.add_argument("output")
	args = parser.parse_args()
	with open(args.bootmenu, "rb") as source:
		menu = source.read()
	if len(menu) > MENU_LIMIT:
		raise ValueError("bootmenu.bin is larger than its place in the eMMC boot area")
	with open(args.template) as source:
		text = fill(source.read(), unpack_from("<I", menu)[0], args.sd_kernel_start_mib * MIB)
	with open(args.output, "w") as sink:
		sink.write(text)
