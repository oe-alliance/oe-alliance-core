#!/usr/bin/python3
# SPDX-License-Identifier: GPL-3.0-only
#
# Recovery of the WeTek Play2 (meta-wetek): runs from RAM (recovery.img),
# drawn by the OpenRecoveryManager interface (libwetek-recovery-ui.so),
# operated with the remote. Layout and boot flow: docs/RECOVERY.md
#
#   Back up eMMC     user area, boot0 and boot1 in 1 GiB parts with SHA-256,
#                    every part read back
#   Restore backup   verify, whole eMMC or only the boot areas
#   Install Enigma2  eMMC or multiboot ZIP (download or USB/SD) into the eMMC (first
#                    installation replaces Android) or into a slot
#   Multiboot        slots 2..8, default slot
#   Remote control   teach another infrared remote (rcteach.py)
#
# Structure follows oe-alliance/gtx-recovery (GT Combo C20).

from contextlib import contextmanager
from ctypes import CDLL, POINTER, c_char_p, c_int
from datetime import datetime, timezone
from glob import glob
from hashlib import sha256
from json import dump, load
from os import O_NONBLOCK, O_RDONLY, close, fsync, listdir, makedirs, open as osOpen, read, remove, rename, statvfs, uname
from os.path import basename, exists, getsize, isdir, isfile, join
from queue import Empty, SimpleQueue
from select import select
from shutil import copyfile, rmtree
from struct import Struct, unpack_from
from subprocess import PIPE, CalledProcessError, Popen, run
from tempfile import TemporaryDirectory
from threading import Thread
from time import monotonic, sleep
from urllib.request import Request, urlopen
from zipfile import BadZipFile, ZipFile
from zlib import crc32

from rcteach import KEYMAP, RCU_REQUIRED, keymapText, loadKeymap, menuKeys, menuKeysSaved, readText, saveKeymap, saveMenuKeys, teach

MODEL = "wetekplay2"
DATA = "/usr/share/wetek-recovery"
# The link file names the eMMC ZIP (<image>_emmc.zip) to download (one URL); its place in
# oe-alliance/bootmenu follows the GT (gtcombo/rescue)
RESCUE_LINK = "https://raw.githubusercontent.com/oe-alliance/bootmenu/master/wetekplay2/rescue"

EMMC = "mmcblk0"
SD = "mmcblk1"
MIB = 2048  # sectors
CHUNK = 1 << 30
# Multiboot slots per medium (4 on the SD card for now, the eMMC follows)
SLOTS = 4
KERNEL_MAGIC = 0x27051956

# eMMC: no partition table. Sector 0 belongs to the loader (see below), the
# Amlogic table (MPT at 36 MiB) stays. Linux gets the partitions from
# blkdevparts on the kernel command line (wetek_emmcparts in the U-Boot
# environment), the recovery adds them with addpart before that is set.
# U-Boot reads everything raw: the boot area at 620 MiB (boot.scr,
# bootmenu.bin, splash.bmp, wetek-bootsync), p1 whole into memory (the boot
# menu reads STARTUP and the other boot files from its FAT), kernel.bin in
# p2 and recovery.img in p4. Bootloader, reserved (MPT, keys),
# env, logo, the factory recovery, rsv, tee, crypt and misc keep their
# places. Start and size in sectors.
# The boot scripts bring blkdevparts themselves (make-bootscript.py), so a slot
# of the eMMC starts from the menu of the SD card without the environment too.
EMMC_PARTS = {
	1: (4 * MIB, 32 * MIB),      # WETEKBOOT FAT, gap 4..36 MiB
	2: (108 * MIB, 32 * MIB),    # kernel.bin raw, cache
	3: (836 * MIB, None),        # WETEKROOT ext4, instaboot..end
	4: (140 * MIB, 32 * MIB),    # recovery.img raw, cache
}
EMMC_PARTS_VAR = "wetek_emmcparts"
EMMC_BLKDEVPARTS = "blkdevparts=mmcblk0:32M@4M(wetekboot),32M@108M(wetekkernel),-@836M(wetekroot),32M@140M(wetekrecovery)"
# raw boot area (bytes): boot.scr, marker of the installation, bootmenu.bin,
# splash.bmp
BOOT_AREA = (620 << 20, 8 << 20)
BOOT_DATA_MAGIC = (BOOT_AREA[0] + (256 << 10), b"WETEKBD1")
# never written by the installation (bytes): loader, reserved up to the
# cache, logo..misc; checked before and after
PROTECTED = ((0, 4 << 20), (36 << 20, 72 << 20), (636 << 20, 200 << 20))
SD_KERNEL_START = 68 * MIB
EMMC_KERNEL_START = EMMC_PARTS[2][0]
KERNEL_SECTORS = 32 * MIB
# Areas kept on the eMMC and saved before the first installation
FACTORY_AREAS = (("bootloader", 0, 4 << 20), ("reserved", 36 << 20, 64 << 20), ("bootarea", 620 << 20, 8 << 20), ("env", 628 << 20, 8 << 20), ("logo", 644 << 20, 32 << 20))
ENV_OFFSET = 628 << 20
ENV_SIZE = 0x10000
# The SD card starts first from the factory on: cfgload runs its boot.ini. The
# U-Boot of the Hub from 2016 has no cfgload and starts nothing but Android
# ("run storeboot"); there SD_SCRIPT runs boot.scr of the SD card, the same
# script (activateSdStart). Without a card Android still starts.
ANDROID_BOOTCMD = "run storeboot"
SD_RUN = "wetek_sd"
SD_SCRIPT = "if mmcinfo; then if fatload mmc 0:1 0x22100000 boot.scr; then autoscr 0x22100000; fi; fi"
EMMC_RUN = "wetek_emmc"
# boot.scr at 620 MiB (sector 0x136000), 256 KiB; autoscr checks its CRC
EMMC_SCRIPT = "mmc dev 1; if mmc read 0x22100000 0x136000 0x200; then autoscr 0x22100000; fi"
# Android must never start again once Enigma2 is in the eMMC: its cache
# lies over p2/p4 and its system, boot and data partitions inside p3, and
# Android reformats /cache when it finds no file system there. One start of
# the old Android after a failed eMMC script (10.12.2026) overwrote the first
# 2.2 MiB of the kernel in p2 and block bitmaps in p3. Every factory path that
# starts Android is therefore bent to the rescue paths of SD card and USB
# (aml_autoscript, recovery.img); the factory values stay saved in the
# environment and come back with the factory start mode.
RESCUE_RUN = "wetek_rescue"
RESCUE_SCRIPT = "if mmcinfo; then run recovery_from_sdcard; fi; if usb start 0; then run recovery_from_udisk; fi"
ANDROID_VARS = {
	# storeboot: "if imgread kernel boot ...; then bootm; fi; run update"
	"storeboot": f"run {RESCUE_RUN}",
	# recovery_from_flash starts the Android recovery (update, reset key,
	# reboot mode factory_reset)
	"recovery_from_flash": "echo Android was replaced by Enigma2",
}
SAVED_PREFIX = "wetek_factory_"
# {sd}: sdCommand()
BOOTCMDS = {
	"emmc": "run " + EMMC_RUN + "; {sd}; run " + RESCUE_RUN,
	"sd": "{sd}; run " + EMMC_RUN + "; run " + RESCUE_RUN,
	"factory": "{sd}; " + ANDROID_BOOTCMD,
}
# start commands of earlier installations, still recognised
OLD_BOOTCMDS = {
	f"run {EMMC_RUN}; cfgload; run storeboot": "emmc",
	f"cfgload; run {EMMC_RUN}; run storeboot": "sd",
}

SECTIONS = (
	("Back up eMMC", "Save the whole internal eMMC to a USB drive or SD card, make this SD card a rescue card that starts the receiver without the eMMC, repair the eMMC loader or the boot partition of an Enigma2 eMMC."),
	("Restore backup", "Verify a saved backup or write it back to this receiver: the whole eMMC or only the boot areas."),
	("Install Enigma2", "Install an Enigma2 multiboot image into the internal eMMC or into a slot. The first installation into the eMMC replaces Android."),
	("Multiboot", f"Set up the slots 1 to {SLOTS} and choose the slot that starts by default."),
	("Remote control", "Teach another infrared remote control. The boot menu, this recovery and Enigma2 in all slots use its keys besides those of the remote of the box."),
	("System information", "Board, kernel, eMMC, media, start settings and network."),
	("Power", "Restart the receiver or power it off."),
)


def textFile(path, default=""):
	try:
		with open(path) as source:
			return source.read().strip()
	except OSError:
		return default


def sectors(name):
	return int(textFile(f"/sys/class/block/{name}/size", "0"))


def part(disk, number):
	return f"{disk}p{number}"


def runCmd(*args, **kwargs):
	return run(list(args), check=True, capture_output=True, text=True, **kwargs).stdout


def blkid(device, tag):
	try:
		return runCmd("blkid", "-o", "value", "-s", tag, f"/dev/{device}").strip()
	except CalledProcessError:
		return ""


@contextmanager
def mounted(device, writable=False, fstype=None):
	target = f"/run/media/{device}"
	makedirs(target, exist_ok=True)
	args = ["mount", "-o", "rw" if writable else "ro"]
	if fstype:
		args += ["-t", fstype]
	run(args + [f"/dev/{device}", target], check=True, capture_output=True)
	try:
		yield target
	finally:
		run(["sync"], check=False)
		run(["umount", target], check=False, capture_output=True)


def dropCaches():
	run(["sync"], check=False)
	with open("/proc/sys/vm/drop_caches", "w") as sink:
		sink.write("3")


def hasLayout(disk):
	return exists(f"/sys/class/block/{part(disk, 3)}") and blkid(part(disk, 1), "LABEL") == "WETEKBOOT" and blkid(part(disk, 3), "LABEL") == "WETEKROOT"


def storagePartitions(minimum=0):
	# USB drives and the SD card, not the eMMC and not the kernel partitions
	names = []
	for path in sorted(glob("/sys/class/block/sd*[0-9]") + glob(f"/sys/class/block/{SD}p[0-9]*")):
		name = basename(path)
		if blkid(name, "TYPE") in ("vfat", "exfat", "ext4", "ext3", "ext2", "ntfs") and sectors(name) * 512 >= minimum:
			names.append(name)
	return names


def describe(name):
	size = sectors(name) * 512 / 1e9
	label = blkid(name, "LABEL")
	kind = "SD card" if name.startswith("mmcblk1") else "USB"
	return f"{name}   {kind}   {label or blkid(name, 'TYPE')}   {size:.1f} GB"


def freeBytes(path):
	info = statvfs(path)
	return info.f_bavail * info.f_frsize


def percent(done, total):
	return f"{done * 100 // max(total, 1)}%"


# --- block copies -----------------------------------------------------------

def readArea(device, offset, size):
	with open(f"/dev/{device}", "rb") as source:
		source.seek(offset)
		return source.read(size)


def copyToFile(device, offset, size, path, progress, label, done, total):
	digest = sha256()
	with open(f"/dev/{device}", "rb") as source, open(path, "wb") as sink:
		source.seek(offset)
		left = size
		while left:
			block = source.read(min(left, 8 << 20))
			if not block:
				raise OSError(f"{device} ended early")
			digest.update(block)
			sink.write(block)
			left -= len(block)
			done += len(block)
			progress(f"{label} {percent(done, total)}")
		sink.flush()
		fsync(sink.fileno())
	return digest.hexdigest(), done


def fileDigest(path, progress=None, label="", done=0, total=1):
	digest = sha256()
	with open(path, "rb") as source:
		while block := source.read(8 << 20):
			digest.update(block)
			done += len(block)
			if progress:
				progress(f"{label} {percent(done, total)}")
	return digest.hexdigest(), done


def deviceDigest(device, offset, size):
	digest = sha256()
	with open(f"/dev/{device}", "rb") as source:
		source.seek(offset)
		left = size
		while left:
			block = source.read(min(left, 8 << 20))
			digest.update(block)
			left -= len(block)
	return digest.hexdigest()


def setForceRo(area, value):
	path = f"/sys/block/{area}/force_ro"
	if exists(path):
		with open(path, "w") as sink:
			sink.write("1" if value else "0")


# --- backup -----------------------------------------------------------------

def emmcId():
	return textFile(f"/sys/class/block/{EMMC}/device/cid", "unknown")


def backupParts():
	userSize = sectors(EMMC) * 512
	parts = [(f"user.{index:03d}", EMMC, index * CHUNK, min(CHUNK, userSize - index * CHUNK)) for index in range((userSize + CHUNK - 1) // CHUNK)]
	for area in ("boot0", "boot1"):
		name = f"{EMMC}{area}"
		parts.append((f"{area}.bin", name, 0, sectors(name) * 512))
	return parts


def saveBackup(medium, progress):
	parts = backupParts()
	total = sum(x[3] for x in parts)
	if freeBytes(medium) < total + (64 << 20):
		raise ValueError(f"The backup needs {total / 1e9:.2f} GB free.")
	stamp = datetime.now(timezone.utc).strftime("%Y%m%d-%H%M%S")
	target = join(medium, "wetek-backups", f"{MODEL}-{stamp}")
	partial = target + ".partial"
	makedirs(partial)
	manifest = {"board": MODEL, "cid": emmcId(), "created": stamp, "files": {}}
	done = 0
	for name, device, offset, size in parts:
		digest, done = copyToFile(device, offset, size, join(partial, name), progress, "Saving", done, total)
		manifest["files"][name] = {"device": device, "offset": offset, "size": size, "sha256": digest}
	dropCaches()
	checked = 0
	for name, entry in manifest["files"].items():
		digest, checked = fileDigest(join(partial, name), progress, "Reading back", checked, total)
		if digest != entry["sha256"]:
			raise OSError(f"{name} reads back differently from the eMMC. Use another drive.")
	with open(join(partial, "backup.json"), "w") as sink:
		dump(manifest, sink, indent=1)
		sink.flush()
		fsync(sink.fileno())
	rename(partial, target)
	return f"Backup saved and checked:\n{basename(target)}\n{total / 1e9:.2f} GB"


def loadBackup(directory):
	with open(join(directory, "backup.json")) as source:
		manifest = load(source)
	if manifest.get("board") != MODEL:
		raise ValueError("This backup is not from a WeTek Play2.")
	return manifest


def verifyBackup(directory, progress):
	manifest = loadBackup(directory)
	total = sum(x["size"] for x in manifest["files"].values())
	done = 0
	for name, entry in manifest["files"].items():
		path = join(directory, name)
		if not isfile(path) or getsize(path) != entry["size"]:
			raise ValueError(f"{name} is missing or incomplete.")
		digest, done = fileDigest(path, progress, "Checking", done, total)
		if digest != entry["sha256"]:
			raise ValueError(f"{name} is damaged.")
	return manifest


def restoreBackup(directory, progress, onlyBoot=False):
	manifest = verifyBackup(directory, progress)
	if manifest.get("cid") not in (emmcId(), None):
		progress("The backup comes from another receiver")
	files = {k: v for k, v in manifest["files"].items() if not onlyBoot or k.startswith("boot")}
	if "user.000" in files:
		# The boot ROM checks the whole loader including sector 0: a backup
		# whose first 4 MiB differ from boot0 would leave the eMMC unbootable
		with open(join(directory, "user.000"), "rb") as source:
			if source.read(LOADER_SIZE) != loaderCopy():
				raise ValueError("The loader in this backup differs from boot0. It is not restored.")
	total = sum(x["size"] for x in files.values())
	done = 0
	for name, entry in files.items():
		device = entry["device"]
		if device.endswith(("boot0", "boot1")):
			setForceRo(device, False)
		try:
			with open(join(directory, name), "rb") as source, open(f"/dev/{device}", "r+b", buffering=0) as sink:
				sink.seek(entry["offset"])
				while block := source.read(8 << 20):
					sink.write(block)
					done += len(block)
					progress(f"Writing {percent(done, total)}")
				fsync(sink.fileno())
		finally:
			if device.endswith(("boot0", "boot1")):
				setForceRo(device, True)
	dropCaches()
	for name, entry in files.items():
		progress(f"Reading back {name}")
		if deviceDigest(entry["device"], entry["offset"], entry["size"]) != entry["sha256"]:
			raise OSError(f"{entry['device']} reads back differently from {name}.")
	return "The eMMC matches the backup." if not onlyBoot else "boot0 and boot1 match the backup."


def findBackups():
	result = []
	for name in storagePartitions():
		try:
			with mounted(name) as medium:
				for path in sorted(glob(join(medium, "wetek-backups", "*"))):
					if isdir(path) and not path.endswith(".partial") and exists(join(path, "backup.json")):
						result.append((name, basename(path)))
		except CalledProcessError:
			continue
	return result


# --- U-Boot environment -----------------------------------------------------

def readEnv():
	raw = readArea(EMMC, ENV_OFFSET, ENV_SIZE)
	if unpack_from("<I", raw)[0] != crc32(raw[4:]):
		raise ValueError("The U-Boot environment has a wrong checksum.")
	values = {}
	for entry in raw[4:].split(b"\0\0", 1)[0].split(b"\0"):
		if b"=" in entry:
			key, value = entry.split(b"=", 1)
			values[key.decode()] = value.decode(errors="surrogateescape")
	return raw, values


def writeEnv(values):
	data = b"".join(f"{k}={v}".encode(errors="surrogateescape") + b"\0" for k, v in values.items()) + b"\0"
	if len(data) > ENV_SIZE - 4:
		raise ValueError("The U-Boot environment is full.")
	data = data.ljust(ENV_SIZE - 4, b"\0")
	raw = crc32(data).to_bytes(4, "little") + data
	with open(f"/dev/{EMMC}", "r+b", buffering=0) as sink:
		sink.seek(ENV_OFFSET)
		sink.write(raw)
		fsync(sink.fileno())
	dropCaches()
	if readArea(EMMC, ENV_OFFSET, ENV_SIZE) != raw:
		raise OSError("The U-Boot environment reads back differently.")


def sdCommand():
	# What starts the SD card in this U-Boot
	return "cfgload" if b"cfgload" in readArea(EMMC, 0, 4 << 20) else f"run {SD_RUN}"


def startMode(values):
	bootcmd = values.get("bootcmd", "")
	for mode, command in BOOTCMDS.items():
		if bootcmd == command.format(sd=sdCommand()):
			return mode
	return "factory" if bootcmd == ANDROID_BOOTCMD else OLD_BOOTCMDS.get(bootcmd)


def setSdStart(values):
	if sdCommand() != "cfgload":
		values[SD_RUN] = SD_SCRIPT


def sdStartMissing():
	# U-Boot skips the SD card this recovery came from: it was started with
	# the reset button
	return bootDisk() == SD and hasLayout(SD) and readEnv()[1].get("bootcmd") == ANDROID_BOOTCMD


def activateSdStart(progress):
	# Only the start command changes. The environment as it was is kept on the
	# boot partition of the SD card.
	raw, values = readEnv()
	progress("Saving the start settings")
	with mounted(part(SD, 1), writable=True) as boot:
		if not exists(join(boot, "boot.scr" if sdCommand() != "cfgload" else "boot.ini")):
			raise ValueError("This SD card has no boot script. Write the card again.")
		target = join(boot, "factory", "env-first.bin")
		if not exists(target):
			makedirs(join(boot, "factory"), exist_ok=True)
			with open(target, "wb") as sink:
				sink.write(raw)
				fsync(sink.fileno())
	setSdStart(values)
	values["bootcmd"] = BOOTCMDS["factory"].format(sd=sdCommand())
	writeEnv(values)
	return "The receiver starts from the SD card now.\nWithout a card it starts Android as before."


def setStartMode(mode, progress):
	raw, values = readEnv()
	if startMode(values) == "factory":
		saveFactoryEnv(raw)
	if mode != "factory" and not hasLayout(EMMC):
		raise ValueError("Install Enigma2 into the eMMC first.")
	setSdStart(values)
	values["bootcmd"] = BOOTCMDS[mode].format(sd=sdCommand())
	if mode == "factory":
		values.pop(EMMC_RUN, None)
		values.pop(EMMC_PARTS_VAR, None)
		values.pop(RESCUE_RUN, None)
		for name in ANDROID_VARS:
			if SAVED_PREFIX + name in values:
				values[name] = values.pop(SAVED_PREFIX + name)
	else:
		values[EMMC_RUN] = EMMC_SCRIPT
		values[EMMC_PARTS_VAR] = EMMC_BLKDEVPARTS
		values[RESCUE_RUN] = RESCUE_SCRIPT
		for name, value in ANDROID_VARS.items():
			if SAVED_PREFIX + name not in values and name in values:
				values[SAVED_PREFIX + name] = values[name]
			values[name] = value
	progress("Saving the start settings")
	writeEnv(values)


def saveFactoryEnv(raw):
	# The first environment seen is kept on the boot partition of the eMMC
	if not hasLayout(EMMC):
		return
	with mounted(part(EMMC, 1), writable=True) as medium:
		target = join(medium, "factory", "env-first.bin")
		if not exists(target):
			makedirs(join(medium, "factory"), exist_ok=True)
			with open(target, "wb") as sink:
				sink.write(raw)


# --- images and slots -------------------------------------------------------

def checkImage(path):
	with ZipFile(path) as archive:
		names = archive.namelist()
		kernel = next((x for x in names if x.endswith(f"{MODEL}/kernel.bin")), None)
		rootfs = next((x for x in names if x.endswith(f"{MODEL}/rootfs.tar.bz2")), None)
		if not kernel or not rootfs:
			raise ValueError(f"This is no {MODEL} multiboot ZIP (kernel.bin and rootfs.tar.bz2 in {MODEL}/).")
		with archive.open(kernel) as source:
			header = source.read(64)
		magic, _, _, size = unpack_from(">IIII", header)
		# legacy uImage header: byte 29 architecture (22 arm64), byte 30 type (4 multi)
		if magic != KERNEL_MAGIC or header[29] != 22 or header[30] != 4 or size + 64 > KERNEL_SECTORS * 512:
			raise ValueError("kernel.bin is no multiboot kernel of the WeTek Play2.")
	return kernel, rootfs


def slotInfo(root, slot):
	info = join(root, f"linuxrootfs{slot}", "usr/lib/enigma.info")
	if not exists(info):
		return "empty"
	values = dict(line.split("=", 1) for line in textFile(info).splitlines() if "=" in line)
	name = " ".join(values.get(k, "").strip("'\"") for k in ("displaydistro", "imgversion", "imagebuild"))
	return name.strip() or "Enigma2"


def startupLine(uuid, disk, slot):
	return f"root=UUID={uuid} rootsubdir=linuxrootfs{slot} kernel=/dev/{part(disk, 2)} kernelpolicy=slot1 rootfstype=ext4 rw rootwait"


def writeStartup(disk, slots, default=None):
	uuid = blkid(part(disk, 3), "UUID")
	with mounted(part(disk, 1), writable=True) as boot:
		for slot in slots:
			path = join(boot, f"STARTUP_{slot}")
			if not exists(path):
				with open(path, "w") as sink:
					sink.write(startupLine(uuid, disk, slot) + "\n")
		if not exists(join(boot, "STARTUP_RECOVERY")):
			with open(join(boot, "STARTUP_RECOVERY"), "w") as sink:
				sink.write("wetekboot=orm recovery\n")
		if default is not None:
			copyfile(join(boot, f"STARTUP_{default}"), join(boot, "STARTUP"))


def writeNames(disk):
	# bootconfig.txt with the image names for the boot menu, as written by
	# wetek-multiboot in the running system
	records = []
	with mounted(part(disk, 1), writable=True) as boot, mounted(part(disk, 3)) as root:
		for slot in range(1, 33):
			path = join(boot, f"STARTUP_{slot}")
			if not exists(path):
				continue
			args = dict(x.split("=", 1) for x in textFile(path).split() if "=" in x)
			subdir = args.get("rootsubdir", "")
			info = join(root, subdir, "usr/lib/enigma.info")
			if not subdir or "root" not in args or not exists(info):
				continue
			values = dict(line.split("=", 1) for line in textFile(info).splitlines() if "=" in line)
			name = " ".join(values.get(k, "").strip("'\"") for k in ("displaydistro", "imgversion")).strip()
			name = "".join(c for c in name if c not in "[]" and c >= " ") or "Enigma2"
			records.append(f"[{name}]\ncmd=root={args['root']} rootsubdir={subdir}\n")
		text = "\n".join(records)
		target = join(boot, "bootconfig.txt")
		if textFile(target) != text.strip():
			with open(target, "w") as sink:
				sink.write(text)


def installSlot(zipPath, disk, slot, progress):
	kernel, rootfs = checkImage(zipPath)
	with TemporaryDirectory(dir="/tmp") as work:
		with mounted(part(disk, 3), writable=True) as root:
			target = join(root, f"linuxrootfs{slot}")
			if isdir(target):
				progress(f"Clearing slot {slot}")
				rmtree(target)
			makedirs(target)
			progress(f"Unpacking into slot {slot}")
			with ZipFile(zipPath) as archive, archive.open(rootfs) as source:
				streamTar(source, target, progress)
			info = textFile(join(target, "usr/lib/enigma.info"))
			if f"machinebuild={MODEL}" not in info.replace("'", "").replace('"', ""):
				rmtree(target)
				raise ValueError(f"The image is not built for the {MODEL}.")
		if slot == 1:
			progress("Writing the kernel")
			with ZipFile(zipPath) as archive:
				data = archive.read(kernel)
			writeKernel(disk, data)
	writeStartup(disk, [slot], default=None)
	writeNames(disk)
	return f"Slot {slot} installed."


def streamTar(source, target, progress):
	# GNU tar keeps owners, modes and the file capabilities (xattrs)
	process = Popen(["tar", "--numeric-owner", "--xattrs", "--xattrs-include=*", "-xjpf", "-", "-C", target], stdin=PIPE, stderr=PIPE)
	copied = 0
	try:
		while block := source.read(1 << 20):
			process.stdin.write(block)
			copied += len(block)
			if copied % (16 << 20) < (1 << 20):
				progress(f"Unpacking {copied >> 20} MiB")
		process.stdin.close()
	except BrokenPipeError:
		pass
	error = process.stderr.read().decode(errors="replace")
	if process.wait():
		raise OSError(f"tar failed: {error.strip()[-300:]}")


def writeKernel(disk, data):
	start = (EMMC_KERNEL_START if disk == EMMC else SD_KERNEL_START) * 512
	if len(data) > KERNEL_SECTORS * 512:
		raise ValueError("kernel.bin is larger than the kernel partition.")
	device = part(disk, 2)
	with open(f"/dev/{device}", "r+b", buffering=0) as sink:
		sink.write(data)
		fsync(sink.fileno())
	dropCaches()
	if readArea(device, 0, len(data)) != data:
		raise OSError("The kernel reads back differently.")
	if readArea(disk, start, 64) != data[:64]:
		raise OSError("The kernel partition is not where U-Boot reads it.")


# --- rescue card and loader ---------------------------------------------------

# The WeTek U-Boot with its Amlogic header in the first 4 MiB. The GXBB boot
# ROM reads it only from the eMMC user area, from byte 0, and checks the
# whole of sector 0: an MBR (or the GPT header in sector 1) makes the eMMC
# unbootable (measured 09.12.2026, "EMMC:0;READ:0;CHK:17A"). The eMMC
# therefore never gets a partition table in front of the MPT;
# boot0 and boot1 hold the same copy but are not used for starting. With the
# eMMC loader broken it tries the SD card, where it reads the loader from
# sector 1 (Amlogic u-boot.bin.sd.bin: 512 bytes in front of u-boot.bin, the
# copy ends at 2 MiB), in front of p1 at 4 MiB.
LOADER_SIZE = 4 << 20
LOADER_HEAD = 442


def loaderCopy():
	boot0 = readArea(f"{EMMC}boot0", 0, LOADER_SIZE)
	boot1 = readArea(f"{EMMC}boot1", 0, LOADER_SIZE)
	if len(boot0) != LOADER_SIZE or boot0 != boot1 or boot0[16:20] != b"@AML" or b"U-Boot 2015" not in boot0:
		raise ValueError("boot0 and boot1 hold no matching WeTek U-Boot.")
	return boot0


def hasLoader(disk, loader):
	return readArea(disk, 0, LOADER_SIZE) == loader


def writeLoader(disk, loader):
	# the whole 4 MiB including sector 0, as in boot0
	with open(f"/dev/{disk}", "r+b", buffering=0) as sink:
		sink.write(loader)
		fsync(sink.fileno())
	dropCaches()
	if not hasLoader(disk, loader):
		raise OSError(f"The loader on {disk} reads back differently.")


def hasSdLoader(loader):
	return readArea(SD, 0, LOADER_HEAD) == bytes(LOADER_HEAD) and readArea(SD, 512, LOADER_SIZE - 512) == loader[:LOADER_SIZE - 512]


def writeSdLoader(loader):
	if loader[LOADER_SIZE - 512:].strip(b"\0"):
		raise ValueError("The loader does not fit in front of the first partition.")
	with open(f"/dev/{SD}", "r+b", buffering=0) as sink:
		sink.write(bytes(LOADER_HEAD))
		sink.seek(512)
		sink.write(loader[:LOADER_SIZE - 512])
		fsync(sink.fileno())
	dropCaches()
	if not hasSdLoader(loader):
		raise OSError("The loader on the SD card reads back differently.")


def makeRescueCard(progress):
	if not exists(f"/sys/class/block/{SD}"):
		raise ValueError("No SD card found.")
	for entry in listdir(f"/sys/class/block/{SD}"):
		if entry.startswith(f"{SD}p") and int(textFile(f"/sys/class/block/{SD}/{entry}/start", "0")) < LOADER_SIZE // 512:
			raise ValueError("A partition of the SD card starts inside the first 4 MiB.")
	loader = loaderCopy()
	if hasSdLoader(loader):
		return "The SD card is already a rescue card."
	progress("Writing the loader to the SD card")
	writeSdLoader(loader)
	return "The SD card is a rescue card now.\nIf the receiver no longer starts from the eMMC,\nit starts the WeTek U-Boot from this card."


def repairLoader(progress):
	loader = loaderCopy()
	if hasLoader(EMMC, loader):
		return "The eMMC loader is intact."
	progress("Writing the loader from boot0")
	writeLoader(EMMC, loader)
	return "The eMMC loader is repaired from boot0."


def saveFactoryAreas(target, progress):
	makedirs(target, exist_ok=True)
	manifest = {}
	for name, offset, size in FACTORY_AREAS:
		progress(f"Saving {name}")
		data = readArea(EMMC, offset, size)
		with open(join(target, f"{name}.bin"), "wb") as sink:
			sink.write(data)
		manifest[name] = {"offset": offset, "size": size, "sha256": sha256(data).hexdigest()}
	for area in ("boot0", "boot1"):
		data = readArea(f"{EMMC}{area}", 0, sectors(f"{EMMC}{area}") * 512)
		with open(join(target, f"{area}.bin"), "wb") as sink:
			sink.write(data)
		manifest[area] = {"offset": 0, "size": len(data), "sha256": sha256(data).hexdigest()}
	with open(join(target, "factory.json"), "w") as sink:
		dump({"board": MODEL, "cid": emmcId(), "areas": manifest}, sink, indent=1)
	dropCaches()
	for name, entry in manifest.items():
		digest, _ = fileDigest(join(target, f"{name}.bin"))
		if digest != entry["sha256"]:
			raise OSError(f"The factory copy of {name} reads back differently.")


def checkEmmcFactory():
	# Android layout with the WeTek U-Boot: the MPT at 36 MiB and the env
	if readArea(EMMC, 36 << 20, 4) != b"MPT\0":
		raise ValueError("The eMMC has no Amlogic partition table at 36 MiB. Restore a backup first.")
	readEnv()
	if b"U-Boot 2015" not in readArea(EMMC, 0, 4 << 20):
		raise ValueError("No WeTek U-Boot found in the eMMC.")
	checkFactoryTable(readArea(EMMC, 36 << 20, 24 + 40 * 32))


# Android partitions the installation replaces
REPLACED = ("cache", "instaboot", "boot", "system", "data")


def checkFactoryTable(table):
	# The layout of EMMC_PARTS comes from the Play2. Another model or factory
	# firmware may have its partitions elsewhere: only those of Android are
	# written, reserved (keys) and env are where this recovery expects them.
	# Header: magic, version, count, checksum; entries: name, size, offset, mask
	count, checksum = unpack_from("<iI", table, 16)
	if not 0 < count <= 32 or checksum != sum(unpack_from("<10I", table, 24)) * count & 0xffffffff:
		raise ValueError("The Amlogic partition table of the eMMC is damaged. Nothing was written.")
	entries = {}
	for number in range(count):
		name, size, offset, _ = unpack_from("<16sQQI", table, 24 + 40 * number)
		entries[name.split(b"\0")[0].decode(errors="replace")] = (offset, size)
	total = sectors(EMMC) * 512
	used = [(start * 512, size * 512 if size else total - start * 512) for start, size in EMMC_PARTS.values()] + [BOOT_AREA]
	hit = [name for name, (start, length) in entries.items() if name not in REPLACED and any(offset < start + length and start < offset + size for offset, size in used)]
	if hit or entries.get("reserved", (0, 0))[0] != 36 << 20 or entries.get("env", (0, 0))[0] != ENV_OFFSET:
		raise ValueError("The eMMC of this receiver is laid out differently" + (f" ({', '.join(hit)})" if hit else "") + ". Enigma2 can only run from the SD card. Nothing was written.")


def bootDisk():
	# U-Boot device of the medium the recovery came from: 0 SD card, 1 eMMC
	for arg in textFile("/proc/cmdline").split():
		if arg.startswith("wetek.recovery="):
			return EMMC if arg.endswith("=1") else SD
	return SD


def readRecoveryImage():
	disk = bootDisk()
	if disk == EMMC:
		# raw in p4 of the eMMC: uImage header and data
		header = readArea(part(EMMC, 4), 0, 64)
		size = unpack_from(">I", header, 12)[0] + 64
		data = readArea(part(EMMC, 4), 0, size) if size <= EMMC_PARTS[4][1] * 512 else b""
	else:
		with mounted(part(disk, 4)) as orm:
			with open(join(orm, "recovery.img"), "rb") as source:
				data = source.read()
	if len(data) < 64 or unpack_from(">I", data)[0] != KERNEL_MAGIC:
		raise ValueError("recovery.img on the start medium is damaged.")
	return data


EMMC_FILES = ("boot.scr", "settings.txt", "bootmenu.bin", "splash.bmp")


def emmcFiles(zipPath):
	# Boot files of the eMMC: from wetekplay2/emmc/ of an eMMC ZIP
	# (<image>_emmc.zip of the build), so they match the image, else the
	# copies of this recovery. recovery.img likewise from the ZIP, else from
	# the start medium.
	files = {}
	with ZipFile(zipPath) as archive:
		names = set(archive.namelist())
		for name in EMMC_FILES + ("recovery.img",):
			member = f"{MODEL}/emmc/{name}"
			if member in names:
				files[name] = archive.read(member)
	if files:
		missing = [name for name in EMMC_FILES + ("recovery.img",) if name not in files]
		if missing:
			raise ValueError("The eMMC ZIP is incomplete: " + ", ".join(missing))
	else:
		for name in EMMC_FILES:
			path = join(DATA, "emmc", name)
			if exists(path):
				with open(path, "rb") as source:
					files[name] = source.read()
		files["recovery.img"] = readRecoveryImage()
	for name in ("boot.scr", "recovery.img"):
		if unpack_from(">I", files[name])[0] != KERNEL_MAGIC:
			raise ValueError(f"{name} is damaged.")
	if not files.get("bootmenu.bin") or not files.get("settings.txt"):
		raise ValueError("The boot menu files are missing.")
	return files


def emmcRanges():
	total = sectors(EMMC)
	return {n: (start, size or total - start) for n, (start, size) in EMMC_PARTS.items()}


def checkEmmcRanges():
	# the partitions and the boot area never reach the protected areas or the
	# U-Boot environment (628 MiB)
	kept = list(PROTECTED) + [(628 << 20, 8 << 20)]
	used = [(start * 512, size * 512) for start, size in emmcRanges().values()] + [BOOT_AREA]
	for offset, size in used:
		for keepOffset, keepSize in kept:
			if offset < keepOffset + keepSize and keepOffset < offset + size:
				raise ValueError("The eMMC layout overlaps a kept area.")


def bootAreaReady():
	return readArea(EMMC, BOOT_DATA_MAGIC[0], 8) == BOOT_DATA_MAGIC[1]


def syncBootArea(disk, init=False):
	# boot.scr, bootmenu.bin and splash.bmp of FAT p1 into the raw boot area
	# that U-Boot reads
	if disk != EMMC or not (init or bootAreaReady()):
		return
	result = run(["wetek-bootsync"] + (["--init"] if init else []), capture_output=True, text=True)
	if result.returncode:
		raise OSError((result.stderr or result.stdout).strip() or "wetek-bootsync failed")


def ensureEmmcParts():
	# the partitions of the layout in the kernel (addpart, BLKPG), the disk
	# itself is not written
	checkEmmcRanges()
	ranges = emmcRanges()
	for path in glob(f"/sys/class/block/{EMMC}p*"):
		number = basename(path)[len(EMMC) + 1:]
		if not number.isdigit() or int(number) not in ranges:
			raise ValueError(f"The eMMC has an unknown partition {basename(path)}. Restart the recovery.")
	for number, (start, size) in sorted(ranges.items()):
		name = part(EMMC, number)
		if exists(f"/sys/class/block/{name}"):
			if (int(textFile(f"/sys/class/block/{name}/start", "0")), sectors(name)) != (start, size):
				raise ValueError(f"The eMMC partition {number} differs from the Enigma2 layout.")
			continue
		run(["addpart", f"/dev/{EMMC}", str(number), str(start), str(size)], check=True, capture_output=True)
	for _ in range(50):
		if all(exists(f"/dev/{part(EMMC, n)}") for n in ranges):
			return
		sleep(0.1)
	raise OSError("The eMMC partitions do not appear.")


def attachEmmcParts():
	# an installed eMMC started without blkdevparts (old SD card). The marker
	# in the boot area tells, not the environment: U-Boot may have set that
	# back to its factory values.
	if exists(f"/sys/class/block/{part(EMMC, 1)}") or not bootAreaReady():
		return
	ensureEmmcParts()


def startSettingsLost():
	# Enigma2 is in the eMMC, but U-Boot has its factory start command: the
	# eMMC does not start, and storeboot looks for the old Android
	return bootAreaReady() and hasLayout(EMMC) and startMode(readEnv()[1]) == "factory"


def restoreStartSettings(progress):
	if not startSettingsLost():
		return False
	setStartMode("emmc", progress)
	return True


def protectedDigest():
	dropCaches()
	digest = sha256()
	for offset, size in PROTECTED:
		with open(f"/dev/{EMMC}", "rb") as source:
			source.seek(offset)
			left = size
			while left:
				block = source.read(min(left, 4 << 20))
				if not block:
					raise OSError("The eMMC cannot be read.")
				digest.update(block)
				left -= len(block)
	for area in ("boot0", "boot1"):
		digest.update(readArea(f"{EMMC}{area}", 0, LOADER_SIZE))
	return digest.hexdigest()


def writeRaw(device, data):
	with open(f"/dev/{device}", "r+b", buffering=0) as sink:
		sink.write(data)
		fsync(sink.fileno())
	dropCaches()
	if readArea(device, 0, len(data)) != data:
		raise OSError(f"{device} reads back differently.")


def installEmmc(zipPath, factoryMedium, progress):
	# No partition table is written: the GXBB boot ROM checks the whole of
	# sector 0 of the eMMC as part of the loader. Every write stays in the
	# partitions of EMMC_PARTS, the boot area at 620 MiB and the U-Boot
	# environment; the loader, boot0/boot1 and the kept areas are compared
	# before and after.
	checkImage(zipPath)
	checkEmmcFactory()
	checkEmmcRanges()
	if bootDisk() == EMMC:
		raise ValueError("Start the recovery from the SD card to install into the eMMC.")
	files = emmcFiles(zipPath)
	if len(files["recovery.img"]) > EMMC_PARTS[4][1] * 512:
		raise ValueError("recovery.img is larger than its eMMC partition.")
	loader = loaderCopy()
	if not hasLoader(EMMC, loader):
		raise ValueError("The eMMC loader differs from boot0. Repair it under Back up eMMC first.")
	area = readArea(EMMC, *BOOT_AREA)
	if area != bytes(len(area)) and not bootAreaReady():
		raise ValueError("The eMMC area at 620 MiB is not empty. Nothing was written.")
	progress("Reading the kept eMMC areas")
	before = protectedDigest()
	progress("Making the SD card a rescue card")
	makeRescueCard(progress)
	raw, values = readEnv()
	if startMode(values) in ("emmc", "sd"):
		# Installing again over Enigma2: the boot area and the environment
		# are no factory state any more, the save of the first installation
		# stays the valid one. env-first.bin of p1 survives the new p1.
		# without it no env-first.bin is written: none is better than a wrong one
		raw = firstEnvOnBoot()
		factoryDir = None
	else:
		stamp = datetime.now(timezone.utc).strftime("%Y%m%d-%H%M%S")
		factoryDir = join(factoryMedium, "wetek-backups", f"{MODEL}-factory-{stamp}")
		saveFactoryAreas(factoryDir, progress)
		with open(join(factoryDir, "env-first.bin"), "wb") as sink:
			sink.write(raw)

	progress("Adding the partitions")
	ensureEmmcParts()
	progress("Creating the filesystems")
	run(["mkfs.vfat", "-F", "16", "-n", "WETEKBOOT", f"/dev/{part(EMMC, 1)}"], check=True, capture_output=True)
	run(["mkfs.ext4", "-q", "-F", "-b", "4096", "-m", "0", "-L", "WETEKROOT", "-O", "^orphan_file", "-E", "nodiscard", f"/dev/{part(EMMC, 3)}"], check=True, capture_output=True)
	progress("Writing the recovery")
	writeRaw(part(EMMC, 4), files["recovery.img"])
	with mounted(part(EMMC, 1), writable=True) as boot:
		for name in EMMC_FILES:
			if name in files:
				with open(join(boot, name), "wb") as sink:
					sink.write(files[name])
		if raw is not None:
			makedirs(join(boot, "factory"), exist_ok=True)
			with open(join(boot, "factory", "env-first.bin"), "wb") as sink:
				sink.write(raw)

	installSlot(zipPath, EMMC, 1, progress)
	# slots 1..SLOTS like on the SD card image, so Enigma2 offers them
	writeStartup(EMMC, range(1, SLOTS + 1), default=1)
	progress("Writing the boot area")
	syncBootArea(EMMC, init=True)
	if not bootAreaReady():
		raise OSError("The eMMC boot area was not written.")
	progress("Checking the kept eMMC areas")
	if protectedDigest() != before or not hasLoader(EMMC, loader):
		raise OSError("A kept eMMC area changed. Do not restart, restore the backup.")
	setStartMode("emmc", progress)
	if not hasLoader(EMMC, loader):
		raise OSError("The eMMC loader changed. Do not restart, restore the backup.")
	if factoryDir is None:
		return "Enigma2 is installed in the eMMC again.\nThe factory save of the first installation stays valid."
	return "Enigma2 is installed in the eMMC.\nThe factory areas are saved under\n" + basename(factoryDir)


def firstEnvOnBoot():
	# env-first.bin of an earlier installation on p1, if it is a valid
	# environment
	try:
		if not bootFsUsable(EMMC):
			return None
		with mounted(part(EMMC, 1)) as boot:
			path = join(boot, "factory", "env-first.bin")
			if not exists(path):
				return None
			with open(path, "rb") as source:
				data = source.read()
	except (OSError, CalledProcessError):
		return None
	if len(data) != ENV_SIZE or unpack_from("<I", data)[0] != crc32(data[4:]):
		return None
	return data


def hasUimage(sector):
	return readArea(EMMC, sector * 512, 4) == KERNEL_MAGIC.to_bytes(4, "big")


def bootPartitionReady(disk):
	# p1 is FAT WETEKBOOT, can be mounted and holds the boot script and the menu
	if blkid(part(disk, 1), "TYPE") != "vfat" or blkid(part(disk, 1), "LABEL") != "WETEKBOOT":
		return False
	try:
		with mounted(part(disk, 1)) as boot:
			script = join(boot, "boot.scr")
			if not exists(script) or not exists(join(boot, "bootmenu.bin")):
				return False
			with open(script, "rb") as source:
				return source.read(4) == KERNEL_MAGIC.to_bytes(4, "big")
	except (CalledProcessError, OSError):
		return False


def bootFsUsable(disk):
	if blkid(part(disk, 1), "TYPE") != "vfat" or blkid(part(disk, 1), "LABEL") != "WETEKBOOT":
		return False
	try:
		with mounted(part(disk, 1), writable=True):
			return True
	except CalledProcessError:
		return False


def repairBootPartition(progress):
	# p1 (WETEKBOOT) of an eMMC installation: fsck.vfat first, a new FAT16
	# only if p1 still cannot be mounted. Missing boot files come from this
	# recovery, missing STARTUP_N and bootconfig.txt from the slots in p3;
	# what is still on p1 stays. Only p1 and the boot area at 620 MiB are
	# written, the kept areas are compared before and after.
	if not bootAreaReady():
		raise ValueError("The eMMC holds no Enigma2 installation.")
	ensureEmmcParts()
	device = f"/dev/{part(EMMC, 1)}"
	if any(line.split()[0] == device for line in textFile("/proc/mounts").splitlines() if line.strip()):
		raise ValueError(f"{device} is in use. Restart the recovery and try again.")
	loader = loaderCopy()
	progress("Reading the kept eMMC areas")
	before = protectedDigest()
	done, formatted = [], False
	progress("Checking the boot partition")
	if run(["fsck.vfat", "-a", "-w", device], capture_output=True).returncode == 1:
		done.append("File system checked, errors corrected.")
	if not bootFsUsable(EMMC):
		progress("Formatting the boot partition")
		run(["mkfs.vfat", "-F", "16", "-n", "WETEKBOOT", device], check=True, capture_output=True)
		formatted = True
		done.append("Boot partition formatted again (FAT16 WETEKBOOT). The copy of the factory U-Boot environment on it is gone, it is in the full backup.")

	progress("Writing the boot files")
	restored = []
	with mounted(part(EMMC, 1), writable=True) as boot:
		for name in EMMC_FILES:
			target = join(boot, name)
			if exists(target):
				with open(target, "rb") as source:
					if name != "boot.scr" or source.read(4) == KERNEL_MAGIC.to_bytes(4, "big"):
						continue
			copy = join(DATA, "emmc", name)
			if not exists(copy):
				raise ValueError(f"This recovery has no copy of {name}.")
			copyfile(copy, target)
			restored.append(name)
		hasDefault = exists(join(boot, "STARTUP"))
	if restored:
		done.append("Restored from the recovery: " + ", ".join(restored) + ".")

	# STARTUP_N for every slot in p3; after formatting also the slots 1 to
	# SLOTS, as "Set up slots" writes them
	progress("Reading the slots")
	slots, filled = set(range(1, SLOTS + 1)) if formatted else set(), []
	try:
		with mounted(part(EMMC, 3)) as root:
			for slot in range(1, 33):
				if exists(join(root, f"linuxrootfs{slot}")):
					slots.add(slot)
				if exists(join(root, f"linuxrootfs{slot}", "usr/lib/enigma.info")):
					filled.append(slot)
	except CalledProcessError:
		slots = set(range(1, SLOTS + 1))
		done.append(f"The Enigma2 partition p3 cannot be read, slots 1 to {SLOTS} are set up without a check.")
	default = None
	if not hasDefault:
		default = filled[0] if filled else 1
		done.append(f"Default slot: {default}.")
	writeStartup(EMMC, sorted(slots), default=default)
	if filled:
		writeNames(EMMC)
	progress("Writing the boot area")
	syncBootArea(EMMC)
	progress("Checking the kept eMMC areas")
	if protectedDigest() != before or not hasLoader(EMMC, loader):
		raise OSError("A kept eMMC area changed. Do not restart, restore the backup.")
	if not bootPartitionReady(EMMC):
		raise OSError("The boot partition is still not usable.")
	if restoreStartSettings(progress):
		done.append("U-Boot had its factory start settings. They are set again, the eMMC starts first.")
	if not hasUimage(EMMC_PARTS[2][0]):
		done.append("There is no kernel in the eMMC: install an image into eMMC slot 1.")
	if not hasUimage(EMMC_PARTS[4][0]):
		done.append("There is no recovery in the eMMC any more, use that of the SD card.")
	return "The eMMC boot partition is repaired.\n" + "\n".join(done or ["No errors found."])


def localImages():
	images = []
	for name in storagePartitions():
		try:
			with mounted(name) as medium:
				for entry in sorted(listdir(medium)):
					if entry.lower().endswith(".zip") and isfile(join(medium, entry)):
						images.append((name, entry))
		except CalledProcessError:
			continue
	return images


def download(url, directory, progress):
	request = Request(url, headers={"User-Agent": "wetek-recovery"})
	with urlopen(request, timeout=30) as response:
		total = int(response.headers.get("Content-Length") or 0)
		path = join(directory, basename(url.split("?", 1)[0]) or "image.zip")
		done = 0
		with open(path, "wb") as sink:
			while block := response.read(1 << 20):
				sink.write(block)
				done += len(block)
				progress(f"Downloading {percent(done, total)}" if total else f"Downloading {done >> 20} MiB")
	return path


def rescueUrl(progress):
	progress("Reading the image link")
	request = Request(RESCUE_LINK, headers={"User-Agent": "wetek-recovery"})
	with urlopen(request, timeout=30) as response:
		lines = [x.strip() for x in response.read(4096).decode().splitlines() if x.strip() and not x.startswith("#")]
	urls = [x for x in lines if x.startswith(("http://", "https://", "ftp://"))]
	if len(urls) != 1:
		raise ValueError("The image link names no download.")
	return urls[0]


# --- information ------------------------------------------------------------

def systemInfo():
	# Recovery: the first SHA-256 digits of this script identify the build
	with open(__file__, "rb") as source:
		version = sha256(source.read()).hexdigest()[:8]
	lines = [textFile("/proc/device-tree/model").rstrip("\0"), f"Linux {uname().release}   {uname().machine}   Recovery {version}"]
	lines.append(f"eMMC {sectors(EMMC) * 512 / 1e9:.1f} GB: {'Enigma2 layout' if hasLayout(EMMC) else 'factory (Android)'}")
	if exists(f"/sys/class/block/{SD}"):
		lines.append(f"SD card {sectors(SD) * 512 / 1e9:.1f} GB: {'Enigma2 layout' if hasLayout(SD) else 'other'}")
	try:
		_, values = readEnv()
		mode = startMode(values)
		lines.append(f"Start: {dict(emmc='eMMC first', sd='SD card first', factory='factory').get(mode, 'changed: ' + values.get('bootcmd', '?'))}")
		if sdStartMissing():
			lines.append("The SD card does not start by itself, only with the reset button")
		if startSettingsLost():
			lines.append("The eMMC does not start: use Back up eMMC, Repair the eMMC boot partition")
	except (OSError, ValueError) as error:
		lines.append(f"Start settings unreadable: {error}")
	lease = textFile("/run/wetek-network/address")
	lines.append(f"Ethernet: {lease or 'no address'}")
	lines.append("Time: synchronised" if exists("/run/wetek-network/synchronised") else "Time: not synchronised")
	lines += [describe(x) for x in storagePartitions()]
	return "\n".join(lines)


# --- menu -------------------------------------------------------------------

class Recovery:
	event = Struct("@llHHi")

	def __init__(self):
		self.ui = CDLL("/usr/lib/libwetek-recovery-ui.so")
		self.ui.wetekMenu.argtypes = [c_int, c_char_p, c_char_p, POINTER(c_char_p), c_int, c_int]
		self.ui.wetekHome.argtypes = [c_int, c_char_p, c_char_p]
		self.ui.wetekProgress.argtypes = [c_int, c_char_p, c_int]
		if not self.ui.wetekOpen():
			raise OSError("Could not open the framebuffer.")
		open("/run/wetek-frame-ready", "w").close()
		self.section = 0
		self.devices = {}

	def key(self):
		while True:
			self.ui.wetekTick()
			for path in glob("/dev/input/event*"):
				if path not in self.devices:
					try:
						self.devices[path] = osOpen(path, O_RDONLY | O_NONBLOCK)
					except OSError:
						continue
			ready, _, _ = select(list(self.devices.values()), [], [], 0.25)
			for fd in ready:
				try:
					data = read(fd, self.event.size)
					if len(data) != self.event.size:
						raise OSError
				except OSError:
					path = next(x for x in self.devices if self.devices[x] == fd)
					close(self.devices.pop(path))
					continue
				_, _, kind, code, value = self.event.unpack(data)
				if kind == 1 and (value == 1 or (value == 2 and code in (103, 108))):
					return code

	def choose(self, title, labels, body="", home=False, initial=0):
		index = self.section if home else initial
		options = (c_char_p * len(labels))(*(x.encode() for x in labels)) if labels else None
		count = len(SECTIONS) if home else len(labels)
		while True:
			if home:
				self.ui.wetekHome(index, SECTIONS[index][0].encode(), SECTIONS[index][1].encode())
			else:
				self.ui.wetekMenu(self.section, title.encode(), body.encode(), options, len(labels), index)
			code = self.key()
			if code in (103, 108):  # up, down
				index = (index + (1 if code == 108 else -1)) % count
			elif code in (28, 96, 352, 106):  # enter, OK, right
				return index
			elif code in (1, 158, 174) and not home:  # back, exit
				return None

	def confirm(self, title, action, body):
		return self.choose(title, ["Cancel", action], body) == 1

	def show(self, title, body):
		self.choose(title, ["Back"], body)

	def runTask(self, operation, *args, **kwargs):
		updates = SimpleQueue()

		def work():
			try:
				result = operation(*args, progress=lambda message: updates.put(("progress", message)), **kwargs)
			except Exception as error:  # noqa: BLE001 - shown on the screen
				updates.put(("error", error))
			else:
				updates.put(("done", result))

		worker = Thread(target=work, daemon=True)
		worker.start()
		last = 0.0
		while True:
			self.ui.wetekTick()
			try:
				kind, value = updates.get(timeout=0.08)
			except Empty:
				continue
			if kind == "done":
				return value
			if kind == "error":
				raise value
			now = monotonic()
			if now - last > 0.2:
				last = now
				print(value, flush=True)
				word = value.split()[-1]
				number = int(word[:-1]) if word.endswith("%") and word[:-1].isdigit() else -1
				self.ui.wetekProgress(self.section, value.encode(), number)

	def pickStorage(self, title, minimum=0):
		parts = storagePartitions(minimum)
		if not parts:
			raise ValueError("Connect a USB drive or insert an SD card with enough space.")
		index = self.choose(title, [describe(x) for x in parts])
		return None if index is None else parts[index]

	def backup(self):
		action = self.choose("Back up eMMC", ["Back", "Back up the whole eMMC", "Make this SD card a rescue card", "Repair the eMMC loader from boot0", "Repair the eMMC boot partition"],
			"A rescue card holds the WeTek U-Boot in front of its partitions. The receiver starts from it when the eMMC loader fails.")
		if action == 2:
			if self.confirm("Make a rescue card?", "Write loader", "The U-Boot from boot0 is written to the first 4 MiB of the SD card. Its partitions stay."):
				self.show("Rescue card", self.runTask(makeRescueCard))
			return
		if action == 3:
			if self.confirm("Repair the eMMC loader?", "Repair", "The first 4 MiB of the eMMC are compared with boot0 and written from it if they differ, sector 0 included."):
				self.show("eMMC loader", self.runTask(repairLoader))
			return
		if action == 4:
			if self.confirm("Repair the eMMC boot partition?", "Repair", "p1 of an Enigma2 eMMC (STARTUP files, boot menu) is checked and, only if it cannot be used, formatted again. Missing boot files come from this recovery, the slots from the Enigma2 partition. Lost start settings of U-Boot are set again."):
				self.show("eMMC boot partition", self.runTask(repairBootPartition))
			return
		if action != 1:
			return
		total = sum(x[3] for x in backupParts())
		name = self.pickStorage("Backup destination", total)
		if name is None:
			return
		if not self.confirm("Back up the eMMC?", "Start backup", f"{describe(name)}\nThe backup needs {total / 1e9:.2f} GB."):
			return
		with mounted(name, writable=True) as medium:
			self.show("Backup complete", self.runTask(saveBackup, medium))

	def restore(self):
		backups = self.runTask(lambda progress: (progress("Searching backups"), findBackups())[1])
		if not backups:
			raise ValueError("No WeTek backup found (wetek-backups on a USB drive or SD card).")
		index = self.choose("Select backup", [f"{b}   {p}" for p, b in backups])
		if index is None:
			return
		name, folder = backups[index]
		action = self.choose("Backup actions", ["Back", "Verify only", "Restore the whole eMMC", "Restore boot0 and boot1"], folder)
		if action not in (1, 2, 3):
			return
		if action == 2 and not self.confirm("Replace the whole eMMC?", "Restore", "Everything on the eMMC is replaced by the backup, Enigma2 included."):
			return
		if action == 3 and not self.confirm("Replace both boot areas?", "Restore", "boot0 and boot1 are written from the backup and read back."):
			return
		with mounted(name) as medium:
			directory = join(medium, "wetek-backups", folder)
			if action == 1:
				self.runTask(verifyBackup, directory)
				self.show("Backup verified", "All parts match their checksums.")
			else:
				self.show("Restore complete", self.runTask(restoreBackup, directory, onlyBoot=action == 3))

	def chooseImage(self):
		choice = self.choose("Enigma2 image", ["Back", "Download the current image", "Image ZIP on USB or SD card"], "The eMMC ZIP (_emmc.zip) or multiboot ZIP (_multiboot.zip) of the WeTek Play2.")
		if choice == 1:
			if not exists("/run/wetek-network/address"):
				raise ValueError("No network: connect Ethernet with DHCP.")
			url = self.runTask(rescueUrl)
			if not self.confirm("Download image?", "Download", url):
				return None
			directory = TemporaryDirectory(dir="/tmp", prefix="wetek-image-")
			path = self.runTask(download, url, directory.name)
			return path, directory, None
		if choice == 2:
			images = self.runTask(lambda progress: (progress("Searching images"), localImages())[1])
			if not images:
				raise ValueError("Put the eMMC or multiboot ZIP in the top folder of a USB drive or the SD card.")
			index = self.choose("Select image", [f"{entry}   {name}" for name, entry in images])
			if index is None:
				return None
			name, entry = images[index]
			directory = TemporaryDirectory(dir="/tmp", prefix="wetek-image-")
			with mounted(name) as medium:
				path = join(directory.name, entry)
				self.runTask(lambda progress: (progress("Reading the image"), copyfile(join(medium, entry), path)))
			return path, directory, name
		return None

	def install(self):
		picked = self.chooseImage()
		if not picked:
			return
		path, directory, _ = picked
		with directory:
			self.runTask(lambda progress: (progress("Checking the image"), checkImage(path)))
			targets = []
			if hasLayout(EMMC):
				targets += [("eMMC", EMMC, slot) for slot in range(1, SLOTS + 1)]
			else:
				targets.append(("eMMC (first installation)", EMMC, 0))
			if hasLayout(SD):
				targets += [("SD card", SD, slot) for slot in range(1, SLOTS + 1)]
			labels = [f"{name} slot {slot}" if slot else name for name, _, slot in targets]
			index = self.choose("Install into", labels, basename(path))
			if index is None:
				return
			_, disk, slot = targets[index]
			if slot == 0:
				name = self.pickStorage("Where to save the factory areas", 256 << 20)
				if name is None:
					return
				if not self.confirm("Replace Android?", "Erase Android and install", "Android with its apps and data is deleted. U-Boot, the keys and the factory areas stay and are saved first. For a full Android copy, cancel and use Back up eMMC."):
					return
				with mounted(name, writable=True) as medium:
					self.show("Installation complete", self.runTask(installEmmc, path, medium))
				return
			detail = "Slot 1 also writes the kernel shared by all slots." if slot == 1 else "The kernel of slot 1 is used."
			if not self.confirm(f"Replace slot {slot}?", "Install", f"{basename(path)}\n{detail}"):
				return
			text = self.runTask(installSlot, path, disk, slot)
			if disk == EMMC and self.runTask(restoreStartSettings):
				text += "\nU-Boot had its factory start settings. They are set again, the eMMC starts first."
			self.show("Slot installed", text)

	def multiboot(self):
		disks = [(n, d) for n, d in (("eMMC", EMMC), ("SD card", SD)) if hasLayout(d)]
		if not disks:
			raise ValueError("No medium with the Enigma2 layout. Install Enigma2 first.")
		index = self.choose("Medium", [n for n, _ in disks])
		if index is None:
			return
		label, disk = disks[index]
		with mounted(part(disk, 3)) as root:
			infos = [slotInfo(root, slot) for slot in range(1, SLOTS + 1)]
		with mounted(part(disk, 1)) as boot:
			present = [slot for slot in range(1, SLOTS + 1) if exists(join(boot, f"STARTUP_{slot}"))]
		action = self.choose(f"Multiboot on the {label}", ["Back", f"Set up slots 1 to {SLOTS}", "Default slot"], "\n".join(f"Slot {s}: {infos[s - 1]}" for s in present))
		if action == 1:
			writeStartup(disk, range(1, SLOTS + 1))
			self.show("Slots set up", f"Enigma2 shows the slots 1 to {SLOTS} in its MultiBoot menu and flashes images into them.")
		elif action == 2:
			slot = self.choose("Default slot", [f"Slot {s}: {infos[s - 1]}" for s in present])
			if slot is not None:
				writeStartup(disk, [], default=present[slot])
				self.show("Default slot saved", f"The {label} starts slot {present[slot]}.")

	def loadRemote(self):
		# the remote taught before
		for disk in (bootDisk(), SD, EMMC):
			if not hasLayout(disk):
				continue
			with mounted(part(disk, 1)) as boot:
				if not isfile(join(boot, KEYMAP)):
					continue
				copyfile(join(boot, KEYMAP), f"/run/{KEYMAP}")
				keys = menuKeys(readText(f"/run/{KEYMAP}"))
				saved = menuKeysSaved(boot, keys)
			if not saved:
				with mounted(part(disk, 1), writable=True) as boot:
					saveMenuKeys(boot, keys)
			loadKeymap(f"/run/{KEYMAP}")
			return True
		return False

	def remote(self):
		disks = [x for x in (SD, EMMC) if hasLayout(x)]
		if not disks:
			raise ValueError("No medium with the Enigma2 layout to save the keys on.")
		taught = exists(f"/run/{KEYMAP}")
		labels = ["Back", "Teach a remote control"] + (["Forget the taught remote control"] if taught else [])
		action = self.choose("Remote control", labels, "The remote of the box keeps working. " + ("Another one is taught, teaching again replaces it." if taught else "No other one is taught."))
		if action == 1:
			self.teachRemote(disks)
		elif action == 2 and self.confirm("Forget the remote control?", "Forget", "The boot menu, the recovery and Enigma2 no longer use the taught keys, after a restart."):
			for disk in disks:
				with mounted(part(disk, 1), writable=True) as boot:
					if exists(join(boot, KEYMAP)):
						remove(join(boot, KEYMAP))
					saveMenuKeys(boot, "")
			remove(f"/run/{KEYMAP}")
			self.show("Remote control", "The taught remote control is forgotten.")

	def teachRemote(self, disks):
		def draw(line, body):
			self.ui.wetekMenu(self.section, b"Teach the remote control", body.encode(), (c_char_p * 1)(line.encode()), 1, 0)

		try:
			learned, skipped = teach(draw, self.ui.wetekTick)
			if learned:
				text = keymapText(learned)
				saveKeymap("/run", text)
				for disk in disks:
					with mounted(part(disk, 1), writable=True) as boot:
						saveKeymap(boot, text)
						saveMenuKeys(boot, menuKeys(text))
		finally:
			# back to the protocols and keys in use, without the presses so far
			if exists(f"/run/{KEYMAP}"):
				loadKeymap(f"/run/{KEYMAP}")
			for fd in self.devices.values():
				close(fd)
			self.devices = {}
		if not learned:
			self.show("Nothing taught", "No key was received. The remote control setting is as before.")
			return
		keys = {key for key, _ in learned.values()}
		missing = [x[4:] for x in RCU_REQUIRED if x not in keys]
		body = f"{len(learned)} keys saved. This recovery uses them now, the boot menu and Enigma2 in all slots from their next start."
		if not menuKeys(text):
			body += "\nThe boot menu knows only NEC remotes, use that of the box there."
		if skipped:
			body += f"\nSkipped: {', '.join(skipped[:12])}{' ...' if len(skipped) > 12 else ''}"
		if missing:
			body += f"\nMissing for the menus: {', '.join(missing)}."
		self.show("Remote control saved", body)

	def operation(self):
		index = self.section
		if index == 0:
			self.backup()
		elif index == 1:
			self.restore()
		elif index == 2:
			self.install()
		elif index == 3:
			self.multiboot()
		elif index == 4:
			self.remote()
		elif index == 5:
			self.show("System information", systemInfo())
		elif index == 6:
			option = self.choose("Power", ["Back", "Restart", "Power off"])
			if option in (1, 2):
				run(["sync"], check=False)
				run(["busybox", "reboot" if option == 1 else "poweroff", "-f"], check=False)

	def sdStart(self):
		# Offered at every start until it is done, the first line is selected
		try:
			if sdStartMissing() and self.choose("Start from the SD card?", ["Activate", "Not now"], "This receiver starts only Android by itself. Activate the SD card start once, then Enigma2 starts from this card. Without a card Android still starts.") == 0:
				self.show("Start from the SD card", self.runTask(activateSdStart) + "\nRestart under Power.")
		except (OSError, ValueError, CalledProcessError) as error:
			print(f"sd start: {error}", flush=True)
			self.show("Operation stopped", str(error))

	def loop(self):
		try:
			self.loadRemote()
		except (OSError, CalledProcessError) as error:
			print(f"remote control: {error}", flush=True)
		self.sdStart()
		while True:
			self.section = self.choose("", (), home=True)
			try:
				self.operation()
			except (OSError, ValueError, KeyError, BadZipFile, CalledProcessError) as error:
				print(f"error: {error}", flush=True)
				self.show("Operation stopped", str(error))


def consumeOnce():
	# The one-time recovery start of Enigma2 (STARTUP_ONCE) ends here
	try:
		with mounted(part(bootDisk(), 1), writable=True) as boot:
			if exists(join(boot, "STARTUP_ONCE")):
				remove(join(boot, "STARTUP_ONCE"))
	except (CalledProcessError, OSError, ValueError) as error:
		print(f"STARTUP_ONCE: {error}", flush=True)


if __name__ == "__main__":
	try:
		attachEmmcParts()
	except (CalledProcessError, OSError, ValueError) as error:
		print(f"eMMC partitions: {error}", flush=True)
	consumeOnce()
	Recovery().loop()
