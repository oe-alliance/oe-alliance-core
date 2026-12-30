# SPDX-License-Identifier: GPL-3.0-only
"""The slots of the SD card and of the eMMC, "card" and "emmc". Both have a FAT partition with the start files and an
ext4 partition with linuxrootfs1..4.

STARTUP on a medium selects its slot. When both have one that starts, the file sdfirst beside the STARTUP of the eMMC
says that the last choice was the SD card. The boot menu follows the same rules, see init of hisi-initramfs.
"""

from os import remove
from os.path import exists, join

import emmc
from disks import SLOTS, RecoveryError, freeBytes, lock, mounted, readText, sdDisk, sdPartitions, selectedSlot, slotInfo, startupLine, writeFile

SD_FIRST = "sdfirst"
NOT_READY = {"card": "The SD card is not set up yet.", "emmc": "The internal memory is not set up yet."}


def partitions(medium):
	"""Names of the partitions with STARTUP and with the slots, None for a missing one."""
	if medium == "emmc":
		return emmc.partitions()
	disk = sdDisk()
	return sdPartitions(disk) if disk else (None, None)


def ready(medium, slot):
	"""The partitions, if the medium and the slot exist."""
	if medium not in NOT_READY or slot not in SLOTS:
		raise RecoveryError("There is no such slot.")
	boot, root = partitions(medium)
	if not boot or not root:
		raise RecoveryError(NOT_READY[medium])
	return boot, root


def slotName(medium, slot):
	return f"{'eMMC' if medium == 'emmc' else 'SD'} slot {slot}"


def slotText(slot):
	if slot["bootable"]:
		return slot["name"] + (f", image of {slot['date']}" if slot["date"] else "")
	return "no system that starts" if slot["used"] else "empty"


def look(medium):
	"""Slots of a medium, its free bytes and whether it has a STARTUP."""
	boot, root = partitions(medium)
	if not boot or not root:
		return [], 0, False
	with mounted(root) as slots:
		found, free = [dict(slotInfo(slots, slot), medium=medium, selected=False) for slot in SLOTS], freeBytes(slots)
	with mounted(boot) as start:
		selected, started = selectedSlot(start), exists(join(start, "STARTUP"))
	# the one that starts from this medium
	starts = [x for x in found if x["bootable"]]
	for x in [x for x in starts if x["slot"] == selected] or starts[:1]:
		x["selected"] = True
	return found, free, started


def sdFirst():
	boot = emmc.partitions()[0]
	if not boot:
		return True
	with mounted(boot) as start:
		return exists(join(start, SD_FIRST))


def selectOne(slots, card):
	"""The slot that starts by itself is that of one medium."""
	starts = [x for x in slots if x["selected"]]
	first = next((x for x in starts if x["medium"] == ("card" if card else "emmc")), starts[0] if starts else None)
	for x in starts:
		x["selected"] = x is first


def selectSlot(medium, slot):
	with lock:
		boot, root = ready(medium, slot)
		with mounted(root) as slots:
			if not slotInfo(slots, slot)["bootable"]:
				raise RecoveryError(f"The {slotName(medium, slot)} is empty.")
		with mounted(boot, writable=True) as target:
			own = readText(join(target, f"STARTUP_{slot}"))
			writeFile(join(target, "STARTUP"), own + "\n" if f"linuxrootfs{slot} " in own + " " else startupLine(medium, slot))
		first = emmc.partitions()[0]
		if first and sdFirst() != (medium == "card"):
			with mounted(first, writable=True) as target:
				if medium == "card":
					writeFile(join(target, SD_FIRST), "The SD card was chosen last.\n")
				else:
					remove(join(target, SD_FIRST))
