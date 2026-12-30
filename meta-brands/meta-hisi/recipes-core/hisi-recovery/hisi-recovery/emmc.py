# SPDX-License-Identifier: GPL-3.0-only
"""Enigma2 in the eMMC, beside Android.

  exloader  FAT16 HISIBOOT     STARTUP (selected slot), STARTUP_1..4, see also slots.py
  userdata  ext4               of Android, 1 GB instead of all the rest
  enigma2   ext4  linuxrootfs  linuxrootfs1..4, a new partition behind it

setUp() makes them. The loader, both kernels and the recovery of Android know the partitions from one line in the
environment of the loader, that is changed at the very end and with one sector, see emmctable.py. Until then the
receiver has its old partitions, and with a power cut nobody misses the new ones:
  - userdata gets a small file system at first. It is also valid in the old, larger partition.
  - Everything else lies behind it or in exloader, which nobody uses.
A partition of its own and not userdata, because the recovery of Android formats that without a question.
"""

from ctypes import addressof, c_char
from fcntl import ioctl
from mmap import mmap
from os import O_DIRECT, O_RDONLY, O_RDWR, close, fsync, open as osOpen, pwritev
from os.path import exists
from struct import pack
from time import sleep
from zlib import crc32

import emmctable
from config import EMMC_BOOT, EMMC_DATA, EMMC_ENV, EMMC_SLOTS
from disks import RecoveryError, blkid, command, dropCaches, emmcPartition, fillSlots, lock, makeExt4, readDirect, readText, size

SECTOR = 512
SMALLEST = 4 << 30
# in the first sector of exloader until it has its file system, so an interrupted setUp() can go on
CLAIM = b"ABCOM: start files of Enigma2\n"
LABEL = b"HISIBOOT   "
BLKPG, BLKPG_ADD, BLKPG_RESIZE = 0x1269, 1, 3


def environment():
	name = emmcPartition(*EMMC_ENV)
	return readDirect(name, emmctable.ENV_SIZE) if name else b""


def slotsPartition(disk):
	"""Its name, if it is there. The kernel does not know its label before the next start."""
	name = f"{disk}p{EMMC_SLOTS[2]}"
	path = f"/sys/class/block/{name}"
	if readText(f"{path}/start") != str(EMMC_SLOTS[1]) or size(name) != size(disk) - EMMC_SLOTS[1] * SECTOR:
		return None
	label = next((x[9:] for x in readText(f"{path}/uevent").splitlines() if x.startswith("PARTNAME=")), "")
	return name if label in ("", EMMC_SLOTS[0]) else None


def emmcDisk():
	name = emmcPartition(*EMMC_BOOT)
	return name.rsplit("p", 1)[0] if name else None


def partitions():
	"""Names of the partitions with STARTUP and with the slots, None if the eMMC is not set up."""
	boot, disk = emmcPartition(*EMMC_BOOT), emmcDisk()
	root = slotsPartition(disk) if disk else None
	if not root or emmctable.table(environment()) != emmctable.ENIGMA2:
		return None, None
	return (boot, root) if blkid(boot).get("TYPE") == "vfat" and blkid(root).get("TYPE") == "ext4" else (None, None)


def problem():
	"""Why the eMMC cannot be set up, "" if it can."""
	disk, data = emmcDisk(), emmcPartition(*EMMC_DATA[:2])
	if not disk or not data or emmctable.table(environment()) is None:
		return "The internal memory has another layout than expected."
	if size(disk) < EMMC_SLOTS[1] * SECTOR + SMALLEST:
		return "The internal memory is too small."
	return ""


def unusedBoot(name):
	"""exloader is empty, or it is ours."""
	first = readDirect(name, SECTOR)
	if first.startswith(CLAIM) or first[43:54] == LABEL:
		return True
	data = readDirect(name, size(name))
	return data[0] in (0, 0xFF) and data == data[:1] * len(data)


def changePartition(disk, operation, number, start, length):
	"""In the running kernel only, nothing is written."""
	partition = mmap(-1, 4096)  # with a fixed address
	partition[:20] = pack("=qqi", start * SECTOR, length * SECTOR, number)
	fd = osOpen(f"/dev/{disk}", O_RDONLY)
	try:
		ioctl(fd, BLKPG, pack("@iiiP", operation, 0, 152, addressof(c_char.from_buffer(partition))))
	finally:
		close(fd)


def showPartitions(disk, data):
	"""The new partitions in the running kernel."""
	name = f"{disk}p{EMMC_SLOTS[2]}"
	if size(data) != EMMC_DATA[2] * SECTOR:
		changePartition(disk, BLKPG_RESIZE, int(readText(f"/sys/class/block/{data}/partition")), EMMC_DATA[1], EMMC_DATA[2])
	if not exists(f"/sys/class/block/{name}"):
		changePartition(disk, BLKPG_ADD, EMMC_SLOTS[2], EMMC_SLOTS[1], size(disk) // SECTOR - EMMC_SLOTS[1])
	for _ in range(50):
		if exists(f"/dev/{name}"):
			break
		sleep(0.1)
	if size(data) != EMMC_DATA[2] * SECTOR or slotsPartition(disk) != name or not exists(f"/dev/{name}"):
		raise RecoveryError("The kernel does not take the new partitions.")
	return name


def writeSector(name, number, data):
	buffer = mmap(-1, 4096)  # aligned for O_DIRECT
	buffer[:SECTOR] = data
	fd = osOpen(f"/dev/{name}", O_RDWR | O_DIRECT)
	try:
		if pwritev(fd, [memoryview(buffer)[:SECTOR]], number * SECTOR) != SECTOR:
			raise RecoveryError(f"{name} cannot be written.")
		fsync(fd)
	finally:
		close(fd)


def writeTable(old, new):
	"""The one sector that makes the new partitions permanent."""
	name = emmcPartition(*EMMC_ENV)
	number, = emmctable.changedSectors(old, new)
	if environment() != old or not emmctable.valid(new):
		raise RecoveryError("The start settings have changed. Nothing was written there.")
	for _ in range(5):
		writeSector(name, number, new[number * SECTOR:(number + 1) * SECTOR])
		if environment() == new:
			return
	raise RecoveryError("The start settings read back something else. Do not switch off the receiver, repeat it.")


def setUp(progress):
	"""Erases the data of Android and the slots in the eMMC."""
	with lock:
		if text := problem():
			raise RecoveryError(text)
		disk, boot, data = emmcDisk(), emmcPartition(*EMMC_BOOT), emmcPartition(*EMMC_DATA[:2])
		if any(line.split()[0].startswith(f"/dev/{disk}p") for line in readText("/proc/mounts").splitlines()):
			raise RecoveryError("The internal memory is in use.")
		if not unusedBoot(boot):
			raise RecoveryError(f"The partition {EMMC_BOOT[0]} is used by something else.")
		old = environment()
		first = emmctable.table(old) == emmctable.FACTORY
		new = emmctable.forEnigma2(old) if first else old
		progress("Creating the partitions", 5)
		root = showPartitions(disk, data)
		if first:
			progress("Creating the file system for Android", 10)
			makeExt4(data)
			dropCaches()
			command("e2fsck", "-fn", f"/dev/{data}")
		progress("Creating the file system for Enigma2", 20)
		makeExt4(root, "-L", "linuxrootfs", "-m", "1", "-i", "32768")
		progress("Creating the start files", 50)
		writeSector(boot, 0, CLAIM.ljust(SECTOR, b"\0"))
		dropCaches()
		command("mkfs.vfat", "-F", "16", "-n", "HISIBOOT", f"/dev/{boot}")
		fillSlots("emmc", boot, root, progress)
		if first:
			progress("Writing the partition table, do not switch off", 98)
			print(f"new partition table, crc {crc32(old[4:]):08x}", flush=True)
			writeTable(old, new)
		if partitions() != (boot, root):
			raise RecoveryError("The internal memory reads back something else.")
		return "The internal memory is ready.\nIts four slots are empty, install an image next."
