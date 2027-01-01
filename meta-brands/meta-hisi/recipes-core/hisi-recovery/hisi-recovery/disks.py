# SPDX-License-Identifier: GPL-3.0-only
"""Media of the receiver: the SD card, USB disks and the boot image in the eMMC.

The SD card has the layout of hisi-sdimage.bbclass:
  p1  FAT32 HISIBOOT     STARTUP (selected slot), STARTUP_1..4
  p2  ext4  linuxrootfs  linuxrootfs1..4

For the slots in the eMMC see emmc.py, for what is the same on both slots.py.
"""

from contextlib import contextmanager
from errno import EBUSY
from glob import glob
from os import O_DIRECT, O_RDONLY, close, fsync, listdir, makedirs, open as osOpen, preadv, rename, statvfs, uname
from os.path import basename, exists, isdir, isfile, islink, join
from mmap import mmap
from re import search
from struct import unpack_from
from subprocess import run
from threading import RLock
from time import sleep
from zlib import crc32

from config import BOOT_LIMIT, BOOT_PARTITION, CARD_TYPE, EMMC_ROOT, KERNEL_DEVICE, MODEL, SD_ROOT

SLOTS = (1, 2, 3, 4)
ROOTS = {"card": SD_ROOT, "emmc": EMMC_ROOT}  # the media with slots
MIB = 2048  # sectors
BOOT_START, BOOT_SIZE = 4 * MIB, 64 * MIB
SMALLEST_CARD = 2 << 30
UIMAGE = 0x6000  # in the boot image, see mkbootimage.py
EMMC = "/run/hisi/emmc"  # of the boot menu, the switch for Android
INCOMPLETE = b"not complete".ljust(512, b"\0")
READABLE = ("vfat", "ext4", "ext3", "ext2", "ntfs")
WRITABLE = ("vfat", "ext4", "ext3", "ext2")

# Whoever mounts or writes holds it.
lock = RLock()
mounts = {}


class RecoveryError(Exception):
	"""Its text is for the user."""


def readText(path, default=""):
	try:
		with open(path, encoding="utf-8", errors="replace") as source:
			return source.read().strip()
	except OSError:
		return default


def command(*args, **kwargs):
	result = run(args, capture_output=True, text=True, errors="replace", **kwargs)
	if result.returncode:
		lines = (result.stderr or result.stdout).strip().splitlines()
		raise RecoveryError(f"{args[0]}: {lines[-1] if lines else f'error {result.returncode}'}")
	return result.stdout


def size(name):
	return int(readText(f"/sys/class/block/{name}/size", "0")) * 512


def sizeText(size):
	return f"{size / 1e9:.1f} GB" if size >= 1e9 else f"{size / 1e6:.0f} MB"


def blkid(name):
	# from the device each time, a card may have been changed
	result = run(["blkid", "-c", "/dev/null", "-p", "-o", "export", f"/dev/{name}"], capture_output=True, text=True, errors="replace")
	return dict(line.split("=", 1) for line in result.stdout.splitlines() if "=" in line)


def partitions(disk):
	names = [basename(path) for path in glob(f"/sys/class/block/{disk}/{disk}*") if exists(join(path, "partition"))]
	return sorted(names, key=lambda name: int(readText(f"/sys/class/block/{name}/partition", "0")))


def emmcPartition(name, start):
	"""The partition with this name, if it is one of the eMMC and at this place."""
	for path in glob("/sys/class/block/mmcblk*p*/uevent"):
		if f"PARTNAME={name}" in readText(path).splitlines():
			path = path.removesuffix("/uevent")
			disk = basename(path).rsplit("p", 1)[0]
			if readText(f"/sys/class/block/{disk}/device/type") == "MMC" and readText(join(path, "start")) == str(start):
				return basename(path)
	return None


@contextmanager
def mounted(name, writable=False):
	with lock:
		target = f"/run/media/{name}"
		if name in mounts:
			if writable and not mounts[name]:
				raise RecoveryError(f"{name} is in use.")
			yield target
			return
		kind = blkid(name).get("TYPE", "")
		if kind not in READABLE:
			raise RecoveryError(f"{name} has no file system that can be read here ({kind or 'unknown'}). Use FAT32 for USB sticks.")
		makedirs(target, exist_ok=True)
		options = "rw,noatime" if writable else "ro"
		if kind == "ntfs":
			command("ntfs-3g", "-o", "ro", f"/dev/{name}", target)
		else:
			command("mount", "-t", kind, "-o", options + (",utf8" if kind == "vfat" else ""), f"/dev/{name}", target)
		mounts[name] = writable
		try:
			yield target
		finally:
			del mounts[name]
			for _ in range(20):
				if run(["umount", target], capture_output=True).returncode == 0:
					break
				sleep(0.25)
			else:
				raise RecoveryError(f"{name} is still in use.")


# --- the SD card -------------------------------------------------------------

def sdDisk():
	# The eMMC has another type, MMC. Nothing else decides which disk may be erased.
	for path in sorted(glob("/sys/class/block/mmcblk*")):
		name = basename(path)
		if search(r"^mmcblk\d+$", name) and readText(join(path, "device/type")) == CARD_TYPE and size(name):
			return name
	return None


def sdIdentity(disk):
	return readText(f"/sys/class/block/{disk}/device/cid")


def sdPartitions(disk):
	"""Names of the partitions with STARTUP and with the slots, None for a missing one."""
	boot = root = None
	for name in partitions(disk):
		kind = blkid(name).get("TYPE")
		if kind == "vfat" and not boot:
			boot = name
		elif kind in ("ext4", "ext3") and not root:
			root = name
	return boot, root


def slotInfo(root, slot):
	path = join(root, f"linuxrootfs{slot}")
	info = {"slot": slot, "name": "", "date": "", "used": isdir(path) and bool(listdir(path))}
	# init may be a link with an absolute target
	info["bootable"] = islink(join(path, "sbin/init")) or isfile(join(path, "sbin/init"))
	values = enigmaInfo(path)
	if info["bootable"]:
		info["name"] = " ".join(x for x in (values.get("displaydistro"), values.get("imageversion")) if x) or "Linux"
		date = values.get("compiledate", "")
		info["date"] = f"{date[:4]}-{date[4:6]}-{date[6:]}" if len(date) == 8 else date
		releases = join(path, "lib/modules")
		info["kernel"] = not isdir(releases) or uname().release in listdir(releases)
	return info


def enigmaInfo(root):
	lines = readText(join(root, "usr/lib/enigma.info")).splitlines()
	return {key: value.strip("'\"") for key, value in (line.split("=", 1) for line in lines if "=" in line)}


def startupLine(medium, slot):
	return f"root={ROOTS[medium]} rootsubdir=linuxrootfs{slot} rootfstype=ext4 kernel={KERNEL_DEVICE} extra=true\n"


def selectedSlot(boot):
	match = search(r"rootsubdir=linuxrootfs([1-4])(?!\d)", readText(join(boot, "STARTUP")))
	return int(match[1]) if match else 0


def writeFile(path, text):
	with open(path + ".new", "w", encoding="ascii") as sink:
		sink.write(text)
		sink.flush()
		fsync(sink.fileno())
	rename(path + ".new", path)


def dropCaches():
	run(["sync"], check=False)
	with open("/proc/sys/vm/drop_caches", "w") as sink:
		sink.write("3")


def makeExt4(name, *options):
	# features that the 4.4 kernel can mount
	command("mkfs.ext4", "-q", "-F", *options, "-E", "nodiscard", "-O", "^metadata_csum,^64bit,^orphan_file,^metadata_csum_seed", f"/dev/{name}")


def fillSlots(medium, bootName, rootName, progress):
	"""Empty slots and the start files in new file systems."""
	progress("Writing the start files", 80)
	with mounted(rootName, writable=True) as root:
		for slot in SLOTS:
			makedirs(join(root, f"linuxrootfs{slot}"))
	with mounted(bootName, writable=True) as boot:
		for slot in SLOTS:
			writeFile(join(boot, f"STARTUP_{slot}"), startupLine(medium, slot))
		writeFile(join(boot, "STARTUP"), startupLine(medium, 1))
	progress("Checking what was written", 90)
	dropCaches()
	command("e2fsck", "-fn", f"/dev/{rootName}")
	with mounted(bootName) as boot, mounted(rootName) as root:
		if readText(join(boot, "STARTUP_4")) + "\n" != startupLine(medium, 4) or selectedSlot(boot) != 1 or not isdir(join(root, "linuxrootfs4")):
			raise RecoveryError("It reads back something else than what was written.")


def cardContents(disk):
	"""What would be lost, for the question before erasing."""
	found = []
	for name in partitions(disk):
		values = blkid(name)
		text = " ".join(x for x in (values.get("LABEL"), values.get("TYPE", "unknown")) if x)
		found.append(f"Partition {readText(f'/sys/class/block/{name}/partition')}: {text}, {sizeText(size(name))}")
	return found


def setUpCard(identity, progress):
	"""Erases the SD card and makes the partitions, the file systems and the start files."""
	with lock:
		disk = sdDisk()
		if not disk:
			raise RecoveryError("There is no SD card.")
		if not identity or sdIdentity(disk) != identity:
			raise RecoveryError("The SD card was changed. Nothing was erased.")
		if size(disk) < SMALLEST_CARD:
			raise RecoveryError(f"The card is too small, {sizeText(SMALLEST_CARD)} are needed.")
		if readText(f"/sys/class/block/{disk}/ro", "0") != "0":
			raise RecoveryError("The SD card is write-protected.")
		if any(line.split()[0].startswith(f"/dev/{disk}") for line in readText("/proc/mounts").splitlines()):
			raise RecoveryError("The SD card is in use.")
		progress("Creating the partitions", 5)
		# MBR: with GPT Windows changes the header on a copied card and the kernel rejects the table then
		table = f"label: dos\nstart={BOOT_START}, size={BOOT_SIZE}, type=c\nstart={BOOT_START + BOOT_SIZE}, type=83\n"
		command("sfdisk", "-q", "--wipe", "always", "--wipe-partitions", "always", f"/dev/{disk}", input=table)
		for _ in range(50):
			names = partitions(disk)
			if len(names) == 2 and all(exists(f"/dev/{name}") for name in names) and size(names[0]) == BOOT_SIZE * 512:
				break
			sleep(0.2)
		else:
			raise RecoveryError("The new partitions do not appear. Take the card out, insert it again and repeat.")
		progress("Creating the file systems", 20)
		command("mkfs.vfat", "-F", "32", "-n", "HISIBOOT", f"/dev/{names[0]}")
		makeExt4(names[1], "-L", "linuxrootfs", "-m", "1", "-i", "32768")
		fillSlots("card", *names, progress)
		return f"The SD card is ready ({sizeText(size(disk))}).\nIts four slots are empty, install an image next."


# --- USB ---------------------------------------------------------------------

def usbPartitions():
	names = []
	for path in sorted(glob("/sys/class/block/sd*")):
		name = basename(path)
		if exists(join(path, "partition")):
			names.append(name)
		elif size(name) and not partitions(name):
			names.append(name)  # a stick without a partition table
	return names


def freeBytes(path):
	info = statvfs(path)
	return info.f_bavail * info.f_frsize


# --- the boot image in the eMMC ----------------------------------------------

def bootVersion(data):
	"""Version of a boot image from its first 32 KiB, "" for something else. See BOOT_VERSION of abcomtwo-bootimage."""
	if data[:15] != b"Hisilicon_ADVCA" or data[0x2000:0x2008] != b"ANDROID!" or data[UIMAGE:UIMAGE + 4] != b"\x27\x05\x19\x56":
		return ""
	name = data[UIMAGE + 32:UIMAGE + 64].split(b"\0")[0].decode("ascii", "replace")
	if name.startswith(f"{MODEL} boot "):
		return name.removeprefix(f"{MODEL} boot ")
	return "" if " boot " in name else "old"  # that of another receiver, one from before the menu


def versionKey(version):
	return tuple(int(x) for x in version.split(".")) if search(r"^\d+(\.\d+)*$", version) else ()


def bootPartition():
	return emmcPartition(*BOOT_PARTITION)


def installedBootVersion():
	name = bootPartition()
	try:
		return bootVersion(readDirect(name, 32768)) if name else ""
	except OSError:
		return ""


def readDirect(name, length):
	# past the page cache, for the comparison after writing
	buffer = mmap(-1, 1 << 20)
	data = bytearray()
	fd = osOpen(f"/dev/{name}", O_RDONLY | O_DIRECT)
	try:
		while len(data) < length:
			count = preadv(fd, [buffer], len(data))
			if count <= 0:
				raise OSError(EBUSY, f"{name} ended early")
			data += buffer[:count]
	finally:
		close(fd)
	return bytes(data[:length])


def trimBootImage(data):
	"""Without the empty rest of the partition, in full sectors."""
	if len(data) < UIMAGE + 64:
		return data
	end = UIMAGE + 64 + unpack_from(">I", data, UIMAGE + 12)[0]
	data = data[:max(len(data.rstrip(b"\0")), end)]
	return data + bytes(-len(data) % 512)


def checkBootImage(data):
	header = data[UIMAGE:UIMAGE + 64]
	if not bootVersion(data[:32768]) or len(data) > BOOT_LIMIT:
		raise RecoveryError("The boot image of the package is not one of this receiver.")
	length, wanted = unpack_from(">I", header, 12)[0], unpack_from(">I", header, 24)[0]
	if crc32(header[:4] + bytes(4) + header[8:]) != unpack_from(">I", header, 4)[0] or \
			crc32(data[UIMAGE + 64:UIMAGE + 64 + length]) != wanted:
		raise RecoveryError("The boot image of the package is damaged.")


def bootSwitch(action):
	"""The switch for Android, see the file emmc of hisi-initramfs. 2: the boot image that runs does not know this yet."""
	if exists(EMMC) and run(["sh", EMMC, action], capture_output=True).returncode not in (0, 2):
		raise RecoveryError("The switch for the next start cannot be written.")


def writeBootImage(data, progress):
	"""When the power goes away in between, Android starts: the first sector, without which the loader does not start
	our kernel, comes last."""
	checkBootImage(data)
	name = bootPartition()
	if not name:
		raise RecoveryError("The eMMC has another layout, the boot image was not written.")
	bootSwitch("kernel-off")
	with open(f"/dev/{name}", "r+b", buffering=0) as sink:
		def write(place, part):
			sink.seek(place)
			view = memoryview(part)
			while view:
				view = view[sink.write(view[:1 << 20]):]
			fsync(sink.fileno())

		for _ in range(3):
			progress("Writing the boot image, do not switch off", None)
			write(0, INCOMPLETE)
			write(512, data[512:])
			if readDirect(name, len(data))[512:] == data[512:]:
				write(0, data[:512])
				if readDirect(name, len(data)) == data:
					bootSwitch("kernel-on")
					return
	raise RecoveryError("The boot image reads back something else. Do not switch off, repeat it.")
