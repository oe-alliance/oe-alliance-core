# SPDX-License-Identifier: GPL-3.0-only
"""Backup of Android: its partitions as files on a USB stick, with their SHA-256.

The files are those of a backup made by the recovery of Android (update-backup.c): pNN-name.img and SHA256SUMS.
Only reads the eMMC. Not saved are cache, the partitions of Enigma2, and userdata: it has the apps, accounts and
settings, is larger than a file on FAT32 can be, and Android makes a new one if it is empty.
"""

from hashlib import sha256
from os import POSIX_FADV_DONTNEED, fsync, makedirs, posix_fadvise, rename
from os.path import basename, join
from re import sub
from shutil import rmtree
from time import localtime, strftime

from config import BOOT_PARTITION, EMMC_BOOT, EMMC_DATA, EMMC_SLOTS, MODEL
from disks import RecoveryError, freeBytes, mounted, partitions, readText, size, sizeText
from emmc import emmcDisk

FOLDER = "androidbackups"
SKIPPED = ("cache", BOOT_PARTITION[0], EMMC_BOOT[0], EMMC_DATA[0], EMMC_SLOTS[0])
CHUNK = 4 << 20
SPARE = 16 << 20


def parts():
	"""(partition, file) of all that is saved, empty without an Android."""
	disk = emmcDisk()
	found = []
	for name in partitions(disk) if disk else ():
		values = readText(f"/sys/class/block/{name}/uevent").splitlines()
		label = next((x[9:] for x in values if x.startswith("PARTNAME=")), "")
		# the partition of the slots has no name before the next start, but nothing behind userdata is Android's
		if label not in SKIPPED and int(readText(f"/sys/class/block/{name}/start", "0")) < EMMC_DATA[1]:
			number = int(readText(f"/sys/class/block/{name}/partition"))
			found.append((name, f"p{number:02}-{sub(r'[^A-Za-z0-9_.-]', '_', label) or 'partition'}.img"))
	return found if any(file.endswith("-system.img") for _, file in found) else []


def needed():
	"""Bytes on the stick, 0 without an Android."""
	return sum(size(name) for name, _ in parts())


def copy(source, target, length, advance):
	digest, left = sha256(), length
	with open(source, "rb", buffering=0) as reader, open(target, "wb", buffering=0) as writer:
		while left:
			data = reader.read(min(CHUNK, left))
			if not data:
				raise RecoveryError(f"{basename(source)} ended early.")
			view = memoryview(data)
			while view:
				view = view[writer.write(view):]
			digest.update(data)
			left -= len(data)
			advance(len(data))
		fsync(writer.fileno())
	return digest.hexdigest()


def readBack(path, advance):
	digest = sha256()
	with open(path, "rb", buffering=0) as reader:
		posix_fadvise(reader.fileno(), 0, 0, POSIX_FADV_DONTNEED)  # from the stick, not from the memory
		while data := reader.read(CHUNK):
			digest.update(data)
			advance(len(data))
	return digest.hexdigest()


def backup(device, progress):
	with mounted(device, writable=True) as stick:
		found, total, done = parts(), needed(), 0
		if not found:
			raise RecoveryError("There is no Android in the internal memory.")
		if freeBytes(stick) < total + SPARE:
			raise RecoveryError(f"{sizeText(total + SPARE)} free are needed on {device}.")
		name = f"{MODEL}-{strftime('%Y%m%d-%H%M%S', localtime())}"
		target = join(stick, FOLDER, name)
		text = ""

		def advance(count):
			nonlocal done
			done += count
			progress(text, done * 99 // (2 * total))

		try:
			makedirs(target + ".part")
			sums = []
			for partition, file in found:
				text = f"Saving {file}"
				sums.append((copy(f"/dev/{partition}", join(target + ".part", file), size(partition), advance), file))
			with open(join(target + ".part", "SHA256SUMS"), "w", encoding="ascii") as sink:
				sink.writelines(f"{digest}  {file}\n" for digest, file in sums)
				sink.flush()
				fsync(sink.fileno())
			for digest, file in sums:
				text = f"Reading back {file}"
				if readBack(join(target + ".part", file), advance) != digest:
					raise RecoveryError("The backup reads back something else. Use another USB stick.")
			rename(target + ".part", target)
		except BaseException as error:
			rmtree(target + ".part", ignore_errors=True)
			if isinstance(error, OSError):
				raise RecoveryError(f"The backup cannot be written: {error.strerror or error}.") from error
			raise
	return f"The backup of Android is on {device}, {sizeText(total)}:\n{FOLDER}/{name}\nIts apps, accounts and settings are not in it."
