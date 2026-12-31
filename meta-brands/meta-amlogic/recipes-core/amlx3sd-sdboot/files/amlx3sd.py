#!/usr/bin/python3
# SPDX-License-Identifier: GPL-3.0-only
"""Boot menu and recovery of the generic Amlogic S905X3 SD image (amlx3sd).

Runs from the initramfs of the SD kernel. The SD card holds:
  p1  FAT32  AMLXnBOOT  U-Boot script, DTBs, STARTUP records, boot menu settings
  p2  raw               shared kernel (Android boot image with this initramfs)
  p3  ext4   AMLXnDATA  linuxrootfs1..4 (Enigma2 slots)
  p4  FAT32  AMLXnBACK  optional backup space, created from the recovery
(AMLXn: AMLX3 on amlx3sd, AMLX4 on amlx4sd)

The internal eMMC (Android) is never written: every eMMC block device is set
read-only before anything else happens. Boards that never had an Android (ODROID-N2) are the
exception: there the recovery can set up the eMMC like the card, and this menu runs from it.
"""
from ctypes import CDLL, POINTER, addressof, c_char_p, c_int, c_long, c_ulong, create_string_buffer, get_errno
from datetime import datetime, timezone
from fcntl import ioctl
from glob import glob
from hashlib import sha1, sha256
from http.client import HTTPException
from csv import reader as csvReader
from json import dump, load, loads
from lzma import LZMADecompressor, LZMAError
from os import O_NONBLOCK, O_RDONLY, chmod, close, environ, fsync, listdir, lstat, makedirs, open as osOpen, read, readlink, remove, rename, scandir, statvfs, symlink, sync, uname, walk
from os.path import basename, dirname, exists, getsize, isdir, isfile, islink, join, realpath, relpath
import re
from select import select
from shutil import copyfile, disk_usage, rmtree
from ssl import create_default_context
from struct import Struct, iter_unpack, pack, unpack
from subprocess import CalledProcessError, Popen, run
from tempfile import TemporaryDirectory
from sys import argv, exit as sysExit
from tarfile import open as openTar
from threading import Thread
from queue import Empty, SimpleQueue
from time import monotonic, sleep, time, tzset
from traceback import format_exc
from urllib.error import HTTPError, URLError
from urllib.parse import parse_qs, urlsplit
from urllib.request import Request, urlopen
from zipfile import BadZipFile, ZipFile
from zlib import compressobj, crc32, decompressobj, MAX_WBITS, Z_DEFAULT_STRATEGY, DEFLATED, error as ZlibError

# Partition labels: AMLSD_LABEL of the machine (AMLX3, AMLX4); amlx3sd-initramfs fills it
# in. New partitions get these labels. Existing ones are recognised by any AMLX<digit>
# label, so cards written before the labels became per machine keep working.
LABEL = "@LABEL@"
BOOT_LABEL = f"{LABEL}BOOT"
DATA_LABEL = f"{LABEL}DATA"
BACKUP_LABEL = f"{LABEL}BACK"
# Folder of the boot menu on the SD boot partition: the card format, the same for every
# SD machine. MACHINE (amlx3sd, amlx4sd) names the flash ZIPs and the image list;
# amlx3sd-initramfs fills it in.
CARD = "amlx3sd"
MACHINE = "@MACHINE@"
# Shown in the menu and the system information, for support: which image runs here.
RECEIVER = "@RECEIVER@"
SLOTS = (1, 2, 3, 4)  # those of the card; an eMMC set up here may have more, see loadSlots()
MAX_SLOTS = 12
RUN = "/run/amlx3sd"
BLOCK = "/sys/class/block"
BACKUP_FOLDER = "amlx3sd-backups"
PART_SIZE = 1024 ** 3  # FAT32 cannot hold files of 4 GiB, split the gzip stream.
CHUNK = 4 * 1024 ** 2
BLKROSET = 0x125d
BLKPG, BLKPG_ADD_PARTITION = 0x1269, 1
# Amlogic partition table (MPT) of the eMMC: start of the reserved partition, 36 MiB in. The
# vendor kernels name the eMMC partitions after it, mainline kernels do not read it.
MPT_OFFSET = 0x2400000
MPT_ENTRY = Struct("<16sQQI4x")  # name, size, offset, mask flags
# Partition names that get no /dev/<name> link: the system uses these paths itself
# (udev of the image puts rtc and vtuner links into the directory /dev/misc).
MPT_NO_LINK = ("misc",)
BLKFLSBUF = 0x1261
# Boards whose eMMC belongs to the user: no Android, their U-Boot reads boot.ini.
OWN_EMMC_BOARDS = ("hardkernel,odroid-n2", "hardkernel,odroid-n2-plus")
# Boards without an Android and without a setup of the eMMC: it is only read.
NO_ANDROID_BOARDS = OWN_EMMC_BOARDS + ("hardkernel,odroid-c2", "hardkernel,odroid-c5")
# Boards whose U-Boot runs the boot.scr of this image: it starts another system by the block NEXT_BLOCK.
SCRIPT_BOARDS = ("hardkernel,odroid-c2",)
SYSTEMS = {"coreelec": "CoreELEC", "libreelec": "LibreELEC", "ubuntu": "Ubuntu"}
COREELEC_KEYMAP = "openatv.toml"  # in .config/rc_keymaps of its storage
BOOT_LOG = "amlx3sd-bootlog.txt"  # kernel log of the last slot start, on the data partition (init.sh)
BLKGETSIZE64 = 0x80081272
KERNEL_PART_BYTES = 64 * 1024 ** 2
RECOVERY_IMAGE = "recovery.img"  # for a U-Boot that does not run aml_autoscript
BOOT_PAGE = 2048
EVENT = Struct("@llHHi")
KEY_UP, KEY_DOWN, KEY_LEFT, KEY_RIGHT = 103, 108, 105, 106
KEYS_OK = (28, 96, 352, 353)
KEYS_BACK = (1, 158, 174)

# Remote control teaching. The keymap on the boot partition is shared by the boot
# menu, the recovery and Enigma2 in every slot (amlx3sd-rc-keymap loads it there).
KEYMAP = "rc_keymap.toml"
LIRC_SET_REC_MODE, LIRC_MODE_MODE2, LIRC_MODE_SCANCODE, LIRC_SCANCODE_FLAG_REPEAT = 0x40046912, 4, 8, 2
LIRC_MODE2_SPACE, LIRC_MODE2_PULSE, LIRC_MODE2_TIMEOUT = 0x00000000, 0x01000000, 0x03000000
LIRC_MODE2_MASK, LIRC_VALUE_MASK = 0xff000000, 0x00ffffff
RAW_MIN_SAMPLES = 12  # shorter bursts are repeat codes or noise
LIRC_SCANCODE = Struct("=QHHIQ")  # struct lirc_scancode
# enum rc_proto (uapi/linux/lirc.h) -> ir-keytable protocol and variant.
RC_PROTOCOLS = {
	2: ("rc5", "rc5"), 3: ("rc5", "rc5x_20"), 4: ("rc5", "rc5_sz"), 5: ("jvc", None),
	6: ("sony", "sony12"), 7: ("sony", "sony15"), 8: ("sony", "sony20"),
	9: ("nec", "nec"), 10: ("nec", "necx"), 11: ("nec", "nec32"), 12: ("sanyo", None),
	15: ("rc6", "rc6_0"), 16: ("rc6", "rc6_6a_20"), 17: ("rc6", "rc6_6a_24"), 18: ("rc6", "rc6_6a_32"),
	19: ("rc6", "rc6_mce"), 20: ("sharp", None), 21: ("xmp", None),
	24: ("rcmm", None), 25: ("rcmm", None), 26: ("rcmm", None),
}
# Taught in this order: navigation first, so a short session already works.
RCU_KEYS = (
	("KEY_POWER", "POWER"), ("KEY_UP", "UP"), ("KEY_DOWN", "DOWN"), ("KEY_LEFT", "LEFT"),
	("KEY_RIGHT", "RIGHT"), ("KEY_OK", "OK"), ("KEY_EXIT", "EXIT"), ("KEY_MENU", "MENU"),
	("KEY_1", "1"), ("KEY_2", "2"), ("KEY_3", "3"), ("KEY_4", "4"), ("KEY_5", "5"),
	("KEY_6", "6"), ("KEY_7", "7"), ("KEY_8", "8"), ("KEY_9", "9"), ("KEY_0", "0"),
	("KEY_RED", "RED"), ("KEY_GREEN", "GREEN"), ("KEY_YELLOW", "YELLOW"), ("KEY_BLUE", "BLUE"),
	("KEY_CHANNELUP", "CHANNEL + / BOUQUET +"), ("KEY_CHANNELDOWN", "CHANNEL - / BOUQUET -"),
	("KEY_VOLUMEUP", "VOLUME +"), ("KEY_VOLUMEDOWN", "VOLUME -"), ("KEY_MUTE", "MUTE"),
	("KEY_INFO", "INFO"), ("KEY_EPG", "EPG"), ("KEY_BACK", "BACK / RECALL"), ("KEY_TEXT", "TEXT"),
	("KEY_AUDIO", "AUDIO"), ("KEY_SUBTITLE", "SUBTITLE"),
	("KEY_TV2", "TV / RADIO (one key)"), ("KEY_TV", "TV (own key)"), ("KEY_RADIO", "RADIO (own key)"),
	("KEY_FAVORITES", "FAVORITES"), ("KEY_PVR", "PVR / RECORDINGS"),
	("KEY_PLAYPAUSE", "PLAY / PAUSE (one key)"), ("KEY_PLAY", "PLAY (own key)"), ("KEY_PAUSE", "PAUSE (own key)"),
	("KEY_STOP", "STOP"), ("KEY_REWIND", "REWIND"), ("KEY_FASTFORWARD", "FAST FORWARD"),
	("KEY_RECORD", "RECORD"), ("KEY_PREVIOUS", "PREVIOUS"), ("KEY_NEXT", "NEXT"), ("KEY_HELP", "HELP"),
	# Further keys of receiver remotes, as Enigma2 names them. Keys without an Enigma2
	# function of their own (MAGIC, F1-F4, ...) get one in Enigma2's hotkey setup.
	("KEY_F10", "MAGIC"), ("KEY_F1", "F1"), ("KEY_F2", "F2"), ("KEY_F3", "F3"), ("KEY_F4", "F4"),
	("KEY_OPTION", "OPTION"), ("KEY_SAT", "SAT"), ("KEY_MODE", "MODE"), ("KEY_SWITCHVIDEOMODE", "VMODE / ASPECT"),
	("KEY_VIDEO", "VIDEO / VOD"), ("KEY_VOD", "WEBTV"), ("KEY_MP3", "YOUTUBE"), ("KEY_PLAYER", "KODI"),
	("KEY_PAGEUP", "PAGE UP"), ("KEY_PAGEDOWN", "PAGE DOWN"),
	("KEY_HOME", "HOME"), ("KEY_LIST", "LIST"), ("KEY_CONTEXT_MENU", "CONTEXT"),
	("KEY_MEDIA", "MEDIA"), ("KEY_FILE", "FILE"), ("KEY_TIME", "TIMESHIFT / TIME"),
	("KEY_PROGRAM", "TIMER"), ("KEY_SLEEP", "SLEEP"), ("KEY_ZOOM", "ZOOM"), ("KEY_SCREEN", "PIP"),
	("KEY_BOOKMARKS", "BOOKMARKS / PORTAL"),
)
RCU_REQUIRED = ("KEY_UP", "KEY_DOWN", "KEY_OK", "KEY_EXIT")
BOOT_KEYS = "UP-DOWN: Navigate   OK: Start   LEFT/BACK: Recovery menu"
RCU_WAIT, RCU_SKIPS_TO_FINISH, RCU_FINISH_WINDOW = 10, 8, 3.0
RCU_SKIPS_UNUSED = 3  # nothing taught yet: teaching was opened by the remote control of the TV
# While no remote control is taught, the boot menu waits this long (seconds): a TV that has
# just been switched on may need the usual 5 s alone to show the picture.
UNTAUGHT_WAIT = 20
UNTAUGHT_HINT = "\nNo remote control taught yet: press any key of your remote control to teach it."
EV_KEY, EV_MSC, MSC_SCAN = 1, 4, 4


class Stop(Exception):
	pass


def log(*args):
	print("amlx3sd:", *args, flush=True)


def textFile(path, default=""):
	try:
		with open(path, encoding="utf-8", errors="replace") as source:
			return source.read().strip()
	except OSError:
		return default


def writeText(path, content):
	temp = path + ".tmp"
	with open(temp, "w", encoding="ascii") as target:
		target.write(content)
		target.flush()
		fsync(target.fileno())
	rename(temp, path)


def isLabel(label, kind):
	return re.fullmatch(f"AMLX[0-9]{kind}", label or "") is not None


def blkid(device, tag):
	result = run(["blkid", "-p", "-s", tag, "-o", "value", device], capture_output=True, text=True)
	return result.stdout.strip() if result.returncode == 0 else ""


def sectors(name):
	path = join(BLOCK, name)
	if not exists(path) and islink(device(name)):  # eMMC partition named after the MPT (mainline)
		path = join(BLOCK, basename(realpath(device(name))))
	return int(textFile(join(path, "size"), "0"))


def partitionOf(disk, number):
	for path in glob(join(BLOCK, "*")):
		if textFile(join(path, "partition")) == str(number) and basename(dirname(realpath(path))) == disk:
			return basename(path)
	return None


def mmcType(disk):
	return textFile(join(BLOCK, disk, "device/type"))


# ---------------------------------------------------------------- storage

def emmcDisk():
	disks = [basename(x) for x in glob(join(BLOCK, "mmcblk*")) if basename(x)[6:].isdigit() and mmcType(basename(x)) == "MMC"]
	return disks[0] if len(disks) == 1 else None


def isBoard(names):
	compatible = textFile("/proc/device-tree/compatible").split("\0")
	return any(x in compatible for x in names)


def ownEmmcBoard():
	"""True on boards that never had an Android: their eMMC may hold this system."""
	return isBoard(OWN_EMMC_BOARDS)


def withoutAndroid():
	return isBoard(NO_ANDROID_BOARDS)


def scriptBoard():
	return isBoard(SCRIPT_BOARDS)


def bootPartitions():
	"""First partitions with the boot label of these images: [(disk, name)]."""
	result = []
	for path in sorted(glob(join(BLOCK, "*"))):
		name = basename(path)
		if textFile(join(path, "partition")) == "1" and isLabel(blkid(join("/dev", name), "LABEL"), "BOOT") and blkid(join("/dev", name), "TYPE") == "vfat":
			result.append((basename(dirname(realpath(path))), name))
	return result


def runsFromEmmc():
	"""The eMMC holds this system and no card with it is there (a card always starts first)."""
	if not ownEmmcBoard():
		return False
	disks = [x[0] for x in bootPartitions()]
	return bool(disks) and all(x == emmcDisk() for x in disks)


def protectEmmc():
	"""Set the eMMC user area, every eMMC partition and both boot areas read-only."""
	if runsFromEmmc():
		log("eMMC: holds this system, stays writable")
		return []
	disk = emmcDisk()
	if not disk:
		log("no internal eMMC found")
		return []
	base = realpath(join(BLOCK, disk))
	names = [basename(x) for x in glob(join(BLOCK, "*")) if realpath(x) == base or realpath(x).startswith(base + "/") or basename(x).startswith(disk + "boot")]
	done = []
	for name in names:
		node = join("/dev", name)
		if not exists(node):
			continue
		try:
			fd = osOpen(node, O_RDONLY)
			try:
				ioctl(fd, BLKROSET, pack("i", 1))
				done.append(name)
			finally:
				close(fd)
		except OSError as error:
			log(f"read-only {name}: {error}")
	log("eMMC read-only:", " ".join(sorted(done)))
	return done


class Layout:
	"""The running amlx3sd SD card (or USB stick), on boards without Android also the eMMC."""

	def __init__(self):
		self.disk = self.boot = self.kernel = self.data = None
		self.internal = False
		for second in range(30):
			for path in sorted(glob(join(BLOCK, "*"))):
				name = basename(path)
				if textFile(join(path, "partition")) != "1":
					continue
				disk = basename(dirname(realpath(path)))
				if disk == emmcDisk():
					continue
				if isLabel(blkid(join("/dev", name), "LABEL"), "BOOT") and blkid(join("/dev", name), "TYPE") == "vfat":
					self.disk, self.boot = disk, name
					self.kernel = partitionOf(disk, 2)
					self.data = partitionOf(disk, 3)
					break
			# No card after 3 s: it is the eMMC. The card is there within the first second.
			if not self.boot and second >= 3 and runsFromEmmc():
				self.disk, self.boot = bootPartitions()[0]
				self.kernel = partitionOf(self.disk, 2)
				self.data = partitionOf(self.disk, 3)
				self.internal = True
			if self.boot:
				break
			sleep(1)
		if not self.boot:
			raise OSError("SD card with partition label AMLXnBOOT not found")
		# The kernel adds the partitions one after the other: on a USB stick partition 1 can
		# be there before 2 and 3.
		for attempt in range(50):
			if self.kernel and self.data:
				break
			sleep(0.1)
			self.kernel = partitionOf(self.disk, 2)
			self.data = partitionOf(self.disk, 3)

	def dev(self, name):
		return join("/dev", name) if name else None

	def backupPart(self):
		name = partitionOf(self.disk, 4)
		return name if name and isLabel(blkid(join("/dev", name), "LABEL"), "BACK") else None


def mount(device, path, kind=None, writable=False, extra=""):
	makedirs(path, exist_ok=True)
	# A menu that was killed (out of memory) leaves its mounts behind: release them.
	if isMounted(path):
		log(f"{path}: still mounted, releasing it")
		sync()
		umount(path)
	options = ("rw" if writable else "ro") + ",nodev,nosuid" + (("," + extra) if extra else "")
	command = ["mount", "-o", options]
	if kind:
		command += ["-t", kind]
	run(command + [device, path], check=True)


def umount(path):
	run(["umount", path], check=False)


def isMounted(path):
	return any(line.split()[1] == path for line in textFile("/proc/mounts").splitlines())


class Mounted:
	def __init__(self, device, path, kind=None, writable=False, extra=""):
		self.args = (device, path, kind, writable, extra)
		self.path = path

	def __enter__(self):
		mount(*self.args)
		return self.path

	def __exit__(self, *exc):
		sync()
		umount(self.path)


# ---------------------------------------------------------------- startup records

def loadSlots(bootRoot):
	"""The slots of this disk are those with a STARTUP record."""
	global SLOTS
	found = tuple(x for x in range(1, MAX_SLOTS + 1) if isfile(join(bootRoot, f"STARTUP_{x}")))
	if found:
		SLOTS = found

def record(text):
	return " ".join(text.split())


class Startup:
	"""STARTUP_* records on the boot partition (OE-Alliance multiboot format)."""

	def __init__(self, root):
		self.root = root

	def read(self, name):
		return record(textFile(join(self.root, name)))

	def slotOf(self, text):
		text = record(text)
		if not text:
			return None
		for slot in SLOTS:
			if text == self.read(f"STARTUP_{slot}"):
				return slot
		if text == self.read("STARTUP_ANDROID"):
			return "android"
		if text == self.read("STARTUP_RECOVERY"):
			return "recovery"
		for word in text.split():
			if word.startswith("rootsubdir=linuxrootfs") and word[22:].isdigit() and int(word[22:]) in SLOTS:
				return int(word[22:])
		return None

	def default(self):
		return self.slotOf(self.read("STARTUP")) or 1

	def consumeOnce(self):
		path = join(self.root, "STARTUP_ONCE")
		if not isfile(path):
			return None
		value = self.slotOf(textFile(path))
		remove(path)
		sync()
		return value

	def fixKernelDevice(self, kernelDevice, uuid):
		"""ofgwrite flashes kernel= of the record: keep it on the running card."""
		changed = False
		for name in ["STARTUP", *[f"STARTUP_{s}" for s in SLOTS], "cmdline.txt"]:
			path = join(self.root, name)
			text = self.read(name)
			if not text or f"root=UUID={uuid}" not in text.split():
				continue
			words = [f"kernel={kernelDevice}" if w.startswith("kernel=") else w for w in text.split()]
			value = " ".join(words)
			if value != text:
				writeText(path, value + "\n")
				changed = True
		return changed

	def settings(self):
		values = {"timeout": "5", "default": ""}
		for line in textFile(join(self.root, "bootconfig.txt")).splitlines():
			if "=" in line and not line.startswith(("#", "[", "cmd=")):
				key, value = line.split("=", 1)
				values[key.strip()] = value.strip()
		return values


# ---------------------------------------------------------------- slots on the data partition

def slotTimezone(root):
	"""POSIX TZ string from the footer of the slot's /etc/localtime (TZif version 2 or later)."""
	path = join(root, "etc/localtime")
	for _ in range(8):  # resolve symbolic links inside the slot, not in the initramfs
		if not islink(path):
			break
		target = readlink(path)
		path = join(root, target.lstrip("/")) if target.startswith("/") else join(dirname(path), target)
	try:
		with open(path, "rb") as source:
			data = source.read(1 << 20)
	except OSError:
		return None
	if not data.startswith(b"TZif") or data[4:5] not in (b"2", b"3", b"4"):
		return None
	footer = data.rstrip(b"\n").rsplit(b"\n", 1)[-1].decode("ascii", "replace")
	return footer if footer and footer.isprintable() and len(footer) < 64 else None


def slotInfo(dataRoot, slot):
	root = join(dataRoot, f"linuxrootfs{slot}")
	if not isfile(join(root, "usr/bin/enigma2")):
		return None
	info = {}
	for line in textFile(join(root, "usr/lib/enigma.info")).splitlines():
		if "=" in line:
			key, value = line.split("=", 1)
			info[key.strip()] = value.strip().strip("'\"")
	name = info.get("displaydistro") or info.get("distro") or "Enigma2"
	version = info.get("imgversion") or info.get("imageversion") or ""
	date = info.get("compiledate") or ""
	return " ".join(x for x in (name, version, f"({date})" if date else "") if x)


# ---------------------------------------------------------------- input and screen

class Screen:
	def __init__(self):
		self.ui = CDLL("/usr/lib/libamlx3sd-ui.so")
		self.ui.amlMenu.argtypes = [c_int, c_char_p, c_char_p, POINTER(c_char_p), c_int, c_int, c_char_p]
		self.ui.amlHome.argtypes = [c_int, c_char_p]
		self.ui.amlProgress.argtypes = [c_int, c_char_p, c_int]
		if not self.ui.amlOpen():
			raise OSError("Could not open the HDMI framebuffer")
		with open(join(RUN, "frame-ready"), "w"):
			pass
		self.devices = {}
		self.section = 0
		self.keymap = False
		self.knownScans = set()  # scancodes of the loaded keymap: they arrive as key events
		self.lastScan = None
		self.repeatScan, self.repeatTime = None, 0.0
		self.lastHeld = 0.0

	def useKeymap(self, loaded, path=None):
		self.keymap = bool(loaded)
		self.knownScans = keymapScans(path) if self.keymap and path else set()
		return self.keymap

	def key(self, timeout=None):
		"""Returns 'up', 'down', 'left', 'right', 'ok', 'back', 'any' (an unknown remote key) or None on timeout."""
		end = None if timeout is None else monotonic() + timeout
		while True:
			self.ui.amlTick()
			for path in glob("/dev/input/event*"):
				if path not in self.devices:
					try:
						self.devices[path] = osOpen(path, O_RDONLY | O_NONBLOCK)
					except OSError:
						pass
			wait = 0.1 if end is None else max(0.0, min(0.1, end - monotonic()))
			ready, _, _ = select(list(self.devices.values()), [], [], wait)
			for fd in ready:
				try:
					data = read(fd, EVENT.size * 16)
				except OSError:
					path = next(x for x in self.devices if self.devices[x] == fd)
					close(self.devices.pop(path))
					continue
				scan, handled = None, False
				for offset in range(0, len(data) - EVENT.size + 1, EVENT.size):
					_, _, kind, code, value = EVENT.unpack_from(data, offset)
					if kind == EV_MSC and code == MSC_SCAN:
						scan = value & 0xffffffff
					elif kind == EV_KEY and value in (1, 2):
						handled = True
						if value == 2:  # held key: at most four steps per second
							if monotonic() - self.lastHeld < 0.25:
								continue
							self.lastHeld = monotonic()
						if code == KEY_UP:
							return "up"
						if code == KEY_DOWN:
							return "down"
						if code == KEY_LEFT and value == 1:
							return "left"
						if code == KEY_RIGHT and value == 1:
							return "right"
						if code in KEYS_OK and value == 1:
							return "ok"
						if code in KEYS_BACK and value == 1:
							return "back"
				if scan is None or handled or scan in self.knownScans:
					continue  # a taught key (or its repeat codes) gives key events
				now = monotonic()
				if scan == self.repeatScan and now - self.repeatTime < 0.3:
					self.repeatTime = now  # repeat frames of an unknown key held down
					continue
				self.repeatScan, self.repeatTime = scan, now
				self.lastScan = scan
				return "any"
			if end is not None and monotonic() >= end:
				return None

	def menu(self, title, labels, body="", index=0, footer=""):
		while True:
			self.draw(title, labels, body, index, footer)
			key = self.key()
			if key == "up":
				index = (index - 1) % len(labels)
			elif key in ("down", "any"):
				index = (index + 1) % len(labels)
			elif key == "ok":
				return index
			elif key in ("back", "left"):
				return None

	def draw(self, title, labels, body="", index=0, footer=""):
		items = (c_char_p * len(labels))(*(x.encode() for x in labels))
		self.ui.amlMenu(self.section, title.encode(), body.encode(), items, len(labels), index, footer.encode())

	def confirm(self, title, body, action):
		return self.menu(title, ["Cancel", action], body) == 1

	def message(self, title, body):
		self.menu(title, ["Back"], body)

	def notice(self, title, body, seconds=15):
		"""Like message(), but also closes on any key or after a while: it works without OK."""
		self.draw(title, ["Continue"], body)
		self.key(timeout=seconds)

	def progress(self, message):
		print(message, flush=True)
		last = message.split()[-1] if message.split() else ""
		value = int(last[:-1]) if last.endswith("%") and last[:-1].isdigit() else -1
		self.ui.amlProgress(self.section, message.encode(), value)

	def task(self, operation, *args):
		updates = SimpleQueue()

		def work():
			try:
				result = operation(lambda text: updates.put(("progress", text)), *args)
			except Exception as error:  # Shown to the user, the menu continues.
				updates.put(("error", error))
			else:
				updates.put(("done", result))

		worker = Thread(target=work, daemon=True)
		worker.start()
		while True:
			self.ui.amlTick()
			try:
				kind, value = updates.get(timeout=0.08)
			except Empty:
				continue
			if kind == "done":
				worker.join()
				return value
			if kind == "error":
				worker.join()
				raise value
			self.progress(value)


# ---------------------------------------------------------------- recovery.img

def bootImageId(header):
	"""Sizes and checksum in the header of an Android v0 boot image of this card, else None."""
	if len(header) < BOOT_PAGE or header[:8] != b"ANDROID!" or b"amlx3sd.sd=1" not in header[64:576]:
		return None
	return bytes(header[8:12] + header[16:20] + header[576:596])


def refreshRecoveryImage(kernelDevice, bootRoot):
	"""Keep recovery.img in step with the kernel partition. True: rewritten and running, restart.

	A vendor U-Boot that does not run aml_autoscript starts recovery.img. It holds the same kernel and boot menu as partition 2, with other load
	addresses. Flashing slot 1 (here or in Enigma2) renews partition 2 only: the old kernel
	would then start with the modules of the new image."""
	path = join(bootRoot, RECOVERY_IMAGE)
	if not isfile(path):
		return False
	with open(path, "rb") as source:
		old = source.read(BOOT_PAGE)
	current = bootImageId(old)
	if not current:
		return False  # a foreign recovery.img stays as it is
	with open(kernelDevice, "rb") as source:
		header = bytearray(source.read(BOOT_PAGE))
		wanted = bootImageId(header)
		if wanted == current:
			return False
		kernelSize, ramdiskSize, page = (unpack("<I", header[x:x + 4])[0] for x in (8, 16, 36))
		if not wanted or page != BOOT_PAGE or kernelSize + ramdiskSize > KERNEL_PART_BYTES:
			raise ValueError("no kernel image on partition 2")
		padded = [-(-size // page) * page for size in (kernelSize, ramdiskSize)]
		parts = [source.read(size) for size in padded]
	digest = sha1()
	for data, size in zip([*parts, b""], (kernelSize, ramdiskSize, 0)):
		digest.update(memoryview(data)[:size])
		digest.update(pack("<I", size))
	if digest.digest() != header[576:596]:
		raise ValueError("the kernel image on partition 2 is damaged")
	header[12:16], header[20:24] = old[12:16], old[20:24]  # load addresses of recovery.img
	temp = path + ".tmp"
	with open(temp, "wb") as target:
		for data in (header, *parts):
			target.write(data)
		target.flush()
		fsync(target.fileno())
	rename(temp, path)
	sync()
	log(f"{RECOVERY_IMAGE}: renewed from partition 2")
	# Only aml_autoscript passes rdinit: with it the kernel of partition 2 is running already.
	return "rdinit=/init" not in textFile("/proc/cmdline").split()


# ---------------------------------------------------------------- reboot

def rebootTo(target):
	"""target: 'sd' (vendor U-Boot update mode starts the card again), 'android' or 'off'."""
	sync()
	if target == "off":
		run(["poweroff", "-f"])
	elif target == "android":
		run(["reboot", "-f"])
	else:
		libc = CDLL(None, use_errno=True)
		# reboot(LINUX_REBOOT_MAGIC1, LINUX_REBOOT_MAGIC2, LINUX_REBOOT_CMD_RESTART2, "update")
		libc.syscall(c_long(142), c_ulong(0xfee1dead), c_ulong(672274793), c_ulong(0xa1b2c3d4), c_char_p(b"update"))
		log("reboot update failed:", get_errno())
		run(["reboot", "-f"])
	sleep(30)


# ---------------------------------------------------------------- eMMC backup (read only)

def mptPartitions(disk):
	"""Partitions of the Amlogic partition table of the eMMC (read only), [] without one."""
	try:
		with open(device(disk), "rb") as source:
			source.seek(MPT_OFFSET)
			data = source.read(24 + 32 * MPT_ENTRY.size)
	except OSError as error:
		log(f"MPT: {error}")
		return []
	if len(data) < 64 or data[:4] != b"MPT\0":
		return []
	count, checksum = unpack("<iI", data[16:24])
	if not 0 < count <= 32 or len(data) < 24 + count * MPT_ENTRY.size:
		return []
	# Version 01.00.00: the vendor U-Boot adds up the words of the first entry, once per
	# partition; later versions add up the words of all entries.
	first = sum(unpack("<10I", data[24:64])) * count & 0xffffffff
	every = sum(unpack(f"<{count * 10}I", data[24:24 + count * MPT_ENTRY.size])) & 0xffffffff
	if checksum not in (first, every):
		log("MPT: checksum does not match")
		return []
	total = sectors(disk)
	parts = []
	for index in range(count):
		name, size, offset, _ = MPT_ENTRY.unpack_from(data, 24 + index * MPT_ENTRY.size)
		name = name.split(b"\0")[0].decode("ascii", "replace")
		start = offset // 512
		length = min(size // 512, total - start)
		if re.fullmatch(r"[A-Za-z0-9_]+", name) and length > 0 and not offset % 512:
			parts.append({"name": name, "start": start, "sectors": length, "number": index + 1})
	return parts


def addMptPartitions(disk):
	"""Mainline kernels: give the partitions of the MPT to the kernel and name them /dev/<name>, as
	the vendor kernels do. BLKPG only tells the kernel; nothing is written to the eMMC. The new
	partitions become read-only like the rest of the eMMC."""
	parts = mptPartitions(disk)
	if not parts:
		return []
	added, linked = False, []
	fd = osOpen(device(disk), O_RDONLY)
	try:
		for part in parts:
			node = f"{disk}p{part['number']}"
			sysfs = join(BLOCK, node)
			if exists(sysfs):
				# Partitions of another table (an MBR) under the same numbers: left alone.
				if (int(textFile(join(sysfs, "start"), "-1")), int(textFile(join(sysfs, "size"), "-1"))) != (part["start"], part["sectors"]):
					log(f"MPT: {node} differs from {part['name']}, left out")
					continue
			else:
				partition = create_string_buffer(pack("<qqi64s64s4x", part["start"] * 512, part["sectors"] * 512, part["number"], b"", b""))
				try:
					ioctl(fd, BLKPG, pack("<iii4xQ", BLKPG_ADD_PARTITION, 0, len(partition), addressof(partition)))
					added = True
				except OSError as error:
					log(f"MPT: {part['name']}: {error}")
					continue
			for _ in range(50):
				if exists(device(node)):
					break
				sleep(0.02)
			link = device(part["name"])
			if not exists(device(node)):
				log(f"MPT: no {device(node)}")
				continue
			if part["name"] in MPT_NO_LINK:
				linked.append(part)  # known to the layout, never opened by name
				continue
			if not islink(link) and not exists(link):
				symlink(node, link)
			if realpath(link) == device(node):
				linked.append(part)
	finally:
		close(fd)
	if added:
		log("MPT:", " ".join(f"{x['name']}={disk}p{x['number']}" for x in linked))
		protectEmmc()
	return linked


def emmcDetails():
	disk = emmcDisk()
	if not disk:
		raise ValueError("No internal eMMC found.")
	base = realpath(join(BLOCK, disk))
	parts = []
	for path in glob(join(base, "*")):
		if isfile(join(path, "partition")):
			parts.append({"name": basename(path), "start": int(textFile(join(path, "start"))), "sectors": int(textFile(join(path, "size")))})
	# A mainline kernel knows no names (and as a rule no partitions) of the eMMC: those of the MPT.
	if all(re.fullmatch(rf"{disk}p\d+", x["name"]) for x in parts):
		parts = [{key: x[key] for key in ("name", "start", "sectors")} for x in addMptPartitions(disk)] or parts
	parts.sort(key=lambda x: x["start"])
	cid = textFile(join(base, "device/cid")).lower()
	areas = {"user": disk, "boot0": disk + "boot0", "boot1": disk + "boot1"}
	sizes = {key: sectors(name) * 512 for key, name in areas.items() if exists(join(BLOCK, name))}
	return disk, cid, areas, sizes, parts


def backupPlan(full):
	disk, cid, areas, sizes, parts = emmcDetails()
	items = []
	for key in ("boot0", "boot1"):
		if key in sizes:
			items.append((key, areas[key], sizes[key]))
	if full:
		items.append(("emmc", disk, sizes["user"]))
	else:
		# Everything up to Android's user data: bootloader, partition table, DTB, env, boot, super, ...
		data = [p for p in parts if p["name"] in ("data", "userdata")]
		end = data[0]["start"] * 512 if data else sizes["user"]
		items.append(("emmc-system", disk, end))
	return disk, cid, parts, items


def device(name):
	return join("/dev", name)


def board():
	return textFile("/proc/device-tree/model").rstrip("\0") or "unknown"


class SplitWriter:
	def __init__(self, base):
		self.base, self.index, self.used, self.target, self.files = base, -1, 0, None, []
		self.digest = None

	def nextFile(self):
		self.close()
		self.index += 1
		path = f"{self.base}.{self.index:03d}"
		self.target = open(path, "wb")
		self.files.append(path)
		self.used = 0
		self.digest = sha256()

	def write(self, data):
		while data:
			if self.target is None or self.used >= PART_SIZE:
				self.nextFile()
			piece = data[:PART_SIZE - self.used]
			self.target.write(piece)
			self.digest.update(piece)
			self.used += len(piece)
			data = data[len(piece):]

	def close(self):
		if self.target:
			self.target.flush()
			fsync(self.target.fileno())
			self.target.close()
			with open(self.files[-1] + ".sha256", "w") as sums:
				sums.write(f"{self.digest.hexdigest()}  {basename(self.files[-1])}\n")
			self.target = None


def saveImage(progress, source, length, base, label, done, total):
	"""gzip stream of the first length bytes of source, split into 1 GiB files."""
	digest = sha256()
	writer = SplitWriter(base + ".img.gz")
	packer = compressobj(1, DEFLATED, 31, 9, Z_DEFAULT_STRATEGY)
	with open(source, "rb", buffering=0) as disk:
		left = length
		while left:
			data = disk.read(min(CHUNK, left))
			if not data:
				raise OSError(f"{source}: short read")
			digest.update(data)
			writer.write(packer.compress(data))
			left -= len(data)
			percent = (done + len(data)) * 100 // total
			if percent != done * 100 // total:
				progress(f"Reading {label}   {percent}%")
			done += len(data)
	writer.write(packer.flush())
	writer.close()
	return digest.hexdigest(), [basename(x) for x in writer.files], done


def writeBackup(progress, medium, full):
	disk, cid, parts, items = backupPlan(full)
	total = sum(x[2] for x in items)
	if disk_usage(medium).free < total // 2 + 256 * 1024 ** 2:
		progress("Little free space: the backup may need up to the full eMMC size")
	stamp = datetime.now(timezone.utc).strftime("%Y%m%d-%H%M%S")
	name = f"{('full' if full else 'system')}-{cid[:8] or 'emmc'}-{stamp}"
	folder = join(medium, BACKUP_FOLDER, name)
	partial = folder + ".partial"
	makedirs(partial)
	meta = {"format": "amlx3sd-backup-1", "board": board(), "kernel": uname().release, "cid": cid, "full": full,
	        "partitions": parts, "files": {}}
	done = 0
	for key, name_, length in items:
		digest, files, done = saveImage(progress, device(name_), length, join(partial, key), key, done, total)
		meta["files"][key] = {"device": name_, "bytes": length, "sha256": digest, "parts": files}
	with open(join(partial, "backup.json"), "w") as target:
		dump(meta, target, indent=1)
	with open(join(partial, "RESTORE.txt"), "w") as target:
		target.write(f"{RECEIVER} backup of the internal eMMC (read-only copy).\n"
		             "Each *.img.gz.NNN set is one gzip stream: cat key.img.gz.* | gunzip > key.img\n"
		             "emmc-system: eMMC user area from byte 0 up to Android's data partition.\n"
		             "emmc: the complete eMMC user area. boot0/boot1: the hardware boot areas.\n"
		             "backup.json holds the SHA-256 of every uncompressed image and the partition layout.\n")
	sync()
	rename(partial, folder)
	progress("Verifying the written backup   0%")
	verifyBackup(progress, folder)
	return name


def verifyBackup(progress, folder):
	with open(join(folder, "backup.json")) as source:
		meta = load(source)
	total = sum(x["bytes"] for x in meta["files"].values())
	done = 0
	for key, item in meta["files"].items():
		digest, unpacker, count = sha256(), decompressobj(31), 0

		def consume(raw):
			nonlocal count, done
			digest.update(raw)
			count += len(raw)
			before = done * 100 // max(total, 1)
			done += len(raw)
			if done * 100 // max(total, 1) != before:
				progress(f"Verifying {key}   {min(100, done * 100 // max(total, 1))}%")

		for part in item["parts"]:
			path = join(folder, part)
			expected = textFile(path + ".sha256").split()[0] if isfile(path + ".sha256") else ""
			fileDigest = sha256()
			with open(path, "rb") as source:
				while data := source.read(CHUNK):
					fileDigest.update(data)
					# Empty eMMC areas pack about 1000:1: unpack at most CHUNK bytes at a time,
					# a whole compressed chunk would need gigabytes of RAM.
					while data:
						consume(unpacker.decompress(data, CHUNK))
						data = unpacker.unconsumed_tail
			if expected and fileDigest.hexdigest() != expected:
				raise ValueError(f"{part} is damaged (checksum mismatch).")
		while not unpacker.eof:
			raw = unpacker.decompress(b"", CHUNK)
			if not raw:
				break
			consume(raw)
		consume(unpacker.flush())
		if count != item["bytes"] or digest.hexdigest() != item["sha256"]:
			raise ValueError(f"{key}: content does not match the eMMC copy.")
	return basename(folder)


# ---------------------------------------------------------------- data targets

def removableTargets(layout):
	"""Unmounted partitions on the SD backup partition and USB drives."""
	mounted = {realpath(line.split()[0]) for line in textFile("/proc/mounts").splitlines() if line.startswith("/dev/")}
	result = []
	backup = layout.backupPart()
	if backup:
		result.append(backup)
	for path in sorted(glob(join(BLOCK, "sd*"))):
		name = basename(path)
		if isfile(join(path, "partition")) and device(name) not in mounted and basename(dirname(realpath(path))) != layout.disk:
			result.append(name)
	return [x for x in result if blkid(device(x), "TYPE") in ("vfat", "exfat", "ext4")]


def targetLabel(layout, name):
	size = sectors(name) * 512 / 1e9
	kind = "SD backup" if basename(dirname(realpath(join(BLOCK, name)))) == layout.disk else "USB"
	return f"{kind}   {name}   {blkid(device(name), 'TYPE')}   {size:.1f} GB"


def createBackupPartition(progress, layout):
	disk = layout.disk
	if disk == emmcDisk():
		raise ValueError("Refusing to change the internal eMMC.")
	if partitionOf(disk, 4):
		raise ValueError("Partition 4 already exists.")
	data = layout.data
	start = int(textFile(join(BLOCK, data, "start"))) + sectors(data)
	start = (start + 2047) // 2048 * 2048
	end = min(sectors(disk), 0xffffffff)
	if (end - start) * 512 < 2 * 1024 ** 3:
		raise ValueError("Less than 2 GB unused space after the slot partition.")
	progress("Creating the backup partition")
	run(["sfdisk", "--no-reread", "--no-tell-kernel", "--append", device(disk)], input=f"start={start}, size={end - start}, type=c\n", text=True, check=True)
	run(["partx", "--add", "--nr", "4", device(disk)], check=False)
	for attempt in range(50):
		name = partitionOf(disk, 4)
		if name and exists(device(name)):
			break
		sleep(0.1)
	else:
		raise OSError("The new partition did not appear.")
	progress("Formatting FAT32")
	run(["mkfs.vfat", "-F", "32", "-n", BACKUP_LABEL, device(name)], check=True)
	return name


def ext4Sectors(name):
	"""Size of the ext4 file system on a partition in 512 byte sectors, None without one."""
	try:
		with open(device(name), "rb") as source:
			source.seek(1024)
			superblock = source.read(1024)
	except OSError:
		return None
	if len(superblock) < 1024 or unpack("<H", superblock[0x38:0x3a])[0] != 0xef53:
		return None
	blocks = unpack("<I", superblock[0x04:0x08])[0]
	if unpack("<I", superblock[0x60:0x64])[0] & 0x80:  # INCOMPAT_64BIT
		blocks |= unpack("<I", superblock[0x150:0x154])[0] << 32
	return blocks * (1024 << unpack("<I", superblock[0x18:0x1c])[0]) // 512


def growFileSystem(data):
	"""Let the file system fill its partition. Also on every later start, as an earlier one may
	have grown only the partition."""
	size = ext4Sectors(data)
	if size is None or sectors(data) - size < 2048:
		return
	log(f"growing the file system on {data} to {sectors(data) // 2048} MiB")
	# The clock is not set here (1970). e2fsck then keeps the time of the last check, and resize2fs
	# refuses a file system mounted after it ("Please run 'e2fsck -f' first"), as on a card that
	# was mounted once before its first start. After a clean check, force it.
	if run(["e2fsck", "-fy", device(data)], check=False).returncode >= 4:
		raise OSError(f"e2fsck could not repair {data}")
	run(["resize2fs", "-f", device(data)], check=True)


def resizeDataPartition(layout, start, size):
	log(f"growing {layout.data} to {size // 2048} MiB")
	# type da: Android mounts a Linux partition (83) and makes all files its own
	run(["sfdisk", "--no-reread", "--no-tell-kernel", "-N", "3", device(layout.disk)], input=f"start={start}, size={size}, type=da\n", text=True, check=True)
	run(["partx", "--update", "--nr", "3", device(layout.disk)], check=True)


def largerData(layout):
	"""New size of the slot partition in sectors with room for other systems: 32 GiB, or all when not
	enough for a backup partition would be left. 0 if it cannot grow."""
	if partitionOf(layout.disk, 4):
		return 0
	start, now = int(textFile(join(BLOCK, layout.data, "start"))), sectors(layout.data)
	room = (min(sectors(layout.disk), 0xffffffff) - start) // 2048 * 2048
	size = 32 * 2097152 if room > 36 * 2097152 else room
	return size if size - now >= 2097152 else 0


def enlargeData(progress, layout):
	size = largerData(layout)
	if not size:
		raise ValueError("There is no free space behind the slot partition.")
	progress("Enlarging the slot partition")
	resizeDataPartition(layout, int(textFile(join(BLOCK, layout.data, "start"))), size)
	growFileSystem(layout.data)
	sync()
	return size


def growDataPartition(layout, bootRoot):
	marker = join(bootRoot, CARD, "grow-data")
	data = layout.data
	if isfile(marker) and not partitionOf(layout.disk, 4):
		try:
			limit = int(textFile(marker) or "8192") * 2048
		except ValueError:
			limit = 8192 * 2048
		start = int(textFile(join(BLOCK, data, "start")))
		end = min(sectors(layout.disk), 0xffffffff)
		size = end - start if limit <= 0 else min(end - start, limit)
		size = size // 2048 * 2048
		if size > sectors(data):
			resizeDataPartition(layout, start, size)
		remove(marker)
		sync()
	growFileSystem(data)
	sync()


# ---------------------------------------------------------------- the eMMC of boards without Android
# The eMMC of an ODROID-N2 belongs to the user: this system may move there. Partitions 1 to 3
# are those of the card, so the same boot.ini starts both; behind them an extended partition for
# other systems. The U-Boot in the first MiB stays when there is one: it reads boot.ini and
# looks at the card first. CoreELEC starts by a restart with the reason "update" and a file on
# the boot partition, which this menu deletes at its next start: one time only.

EMMC_MIB = 2048  # sectors
EMMC_BOOT, EMMC_KERNEL, EMMC_DATA = 2048, 526336, 657408  # first sectors, see boot.ini
UBOOT_END = 2048
COREELEC_FEED = "https://api.github.com/repos/CoreELEC/CoreELEC/releases?per_page=40"
COREELEC_ASSET = re.compile(r"CoreELEC-.+-Odroid_N2\.img\.gz")
NEXT_SYSTEM = "next-"
# Boards with boot.scr: the last sectors of the kernel partition hold the command for U-Boot, which erases
# them before it starts the system (it cannot delete a file). See boot.cmd.in.
NEXT_BLOCK = 8
SYSTEM_MARK = "os-"
# Files of the card that belong to the card or to the box it was in.
CARD_ONLY = re.compile(r"(STARTUP.*|cmdline\.txt|boot\.ini|.*\.tmp|.*\.old|amlx3sd/(android\.txt|grow-data|diag-.*|export/.*|tee/.*|next-.*|os-.*|coreelec\.dtb|(ubuntu|libreelec)\..*|rcu-teach\.log))")


def emmcSlots(size):
	"""Number of slots by the size of the eMMC in sectors: modules of 8, 16 and 32 GB or more."""
	gib = size / 2097152
	if gib < 6:
		raise ValueError("The eMMC is too small, 8 GB are needed.")
	return 4 if gib < 12 else 8 if gib < 24 else MAX_SLOTS


def emmcPlan(size, systems=()):
	"""Partitions of the eMMC: name, number, first sector, sectors, type."""
	total = min(size, 0xffffffff) // EMMC_MIB * EMMC_MIB
	gib = size / 2097152
	extra = []
	if "coreelec" in systems:
		extra += [("coreelec", 512, "c"), ("coreelec-storage", 1024 if gib < 12 else 2048 if gib < 24 else 4096, "83")]
	reserved = sum((x[1] + 1) * EMMC_MIB for x in extra)
	dataSectors = total - EMMC_DATA - reserved
	if dataSectors < 3 * 2097152:
		raise ValueError("Not enough space on the eMMC for this choice.")
	plan = [
		{"name": "boot", "number": 1, "start": EMMC_BOOT, "sectors": EMMC_KERNEL - EMMC_BOOT, "type": "c"},
		{"name": "kernel", "number": 2, "start": EMMC_KERNEL, "sectors": EMMC_DATA - EMMC_KERNEL, "type": "da"},
		{"name": "data", "number": 3, "start": EMMC_DATA, "sectors": dataSectors, "type": "da"},
	]
	if extra:
		start = EMMC_DATA + dataSectors
		plan.append({"name": "extended", "number": 4, "start": start, "sectors": reserved, "type": "f"})
		for index, (name, mib, kind) in enumerate(extra):
			plan.append({"name": name, "number": 5 + index, "start": start + EMMC_MIB, "sectors": mib * EMMC_MIB, "type": kind})
			start += (mib + 1) * EMMC_MIB
	return plan


def emmcSummary():
	disk = emmcDisk()
	if not disk:
		return "No eMMC found."
	labels = []
	for path in sorted(glob(join(BLOCK, disk + "p*")), key=lambda x: int(textFile(join(x, "partition")) or 0)):
		name = basename(path)
		labels.append(blkid(device(name), "LABEL") or blkid(device(name), "TYPE") or "-")
	return f"eMMC: {sectors(disk) * 512 / 1e9:.1f} GB, now on it: {', '.join(labels) or 'nothing'}"


def otherSystems(bootRoot, dataRoot):
	"""CoreELEC has partitions of its own and a mark, the others are there when their directory is."""
	return [x for x in SYSTEMS if (isdir(join(dataRoot, x)) if x in (UBUNTU, LIBREELEC) else isfile(join(bootRoot, CARD, SYSTEM_MARK + x)))]


def nextCommand(layout, text=""):
	"""Write the command for U-Boot, or erase one that was not used."""
	if not scriptBoard() or not layout.kernel:
		return
	size, data = NEXT_BLOCK * 512, text.encode()
	if len(data) >= size:
		raise ValueError("The start command is too long.")
	with open(device(layout.kernel), "r+b") as part:
		part.seek((sectors(layout.kernel) - NEXT_BLOCK) * 512)
		if part.read(size) == data.ljust(size, b"\0"):
			return
		part.seek(-size, 1)
		part.write(data.ljust(size, b"\0"))
		part.flush()
		fsync(part.fileno())


def clearNextSystem(layout, bootRoot):
	nextCommand(layout)
	for path in glob(join(bootRoot, CARD, NEXT_SYSTEM + "*")):
		remove(path)
		sync()


def boardTree(data):
	"""The device tree of this board out of CoreELEC's dtb.img (gzip, several trees in one file)."""
	if data[:2] == b"\x1f\x8b":
		data = decompressobj(16 + MAX_WBITS).decompress(data)
	wanted = textFile("/proc/device-tree/coreelec-dt-id").strip("\0 \n").encode()
	position = data.find(b"\xd0\x0d\xfe\xed")
	while position >= 0:
		size = unpack(">I", data[position + 4:position + 8])[0]
		tree = data[position:position + size]
		if wanted and wanted + b"\0" in tree:
			return tree
		position = data.find(b"\xd0\x0d\xfe\xed", position + 4)
	raise ValueError(f"CoreELEC has no device tree {wanted.decode() or 'for this board'}.")


def writeBootFile(path, content):
	"""Replace a file for U-Boot, if it is another one."""
	if isfile(path):
		with open(path, "rb") as source:
			if source.read() == content:
				return
	with open(path + ".tmp", "wb") as target:
		target.write(content)
		target.flush()
		fsync(target.fileno())
	rename(path + ".tmp", path)


def writeKeymap(source, storage):
	"""A keymap for CoreELEC or LibreELEC into .config of its storage."""
	config = join(storage, ".config")
	makedirs(join(config, "rc_keymaps"), exist_ok=True)
	copyfile(source, join(config, "rc_keymaps", COREELEC_KEYMAP))
	maps = join(config, "rc_maps.cfg")
	text = b""
	if isfile(maps):
		with open(maps, "rb") as lines:
			text = lines.read()
	if COREELEC_KEYMAP.encode() not in text:  # the first match counts, other lines are the user's
		with open(maps, "wb") as target:
			target.write(f"meson-ir\t*\t{COREELEC_KEYMAP}\n".encode() + text)


def giveKeymap(layout, bootRoot):
	"""The remote control taught here works in CoreELEC, too: it reads the same kind of file."""
	source, name = join(bootRoot, CARD, KEYMAP), partitionOf(layout.disk, 6)
	if not name or not isfile(source):
		return
	try:
		with Mounted(device(name), join(RUN, "system"), "ext4", writable=True) as storage:
			writeKeymap(source, storage)
			writeText(join(storage, ".config/remote.force_meson_ir"), "")
	except (OSError, CalledProcessError) as error:
		log("CoreELEC gets no remote control keymap:", error)


def prepareCoreElec(layout, bootRoot):
	name = partitionOf(layout.disk, 5)
	if not name:
		raise OSError("its partition is missing")
	# An update of CoreELEC may have brought a new device tree.
	with Mounted(device(name), join(RUN, "system"), "vfat") as flash:
		if not isfile(join(flash, "kernel.img")) or not isfile(join(flash, "SYSTEM")):
			raise OSError("its files are missing")
		with open(join(flash, "dtb.img"), "rb") as source:
			writeBootFile(join(bootRoot, CARD, "coreelec.dtb"), boardTree(source.read()))
	giveKeymap(layout, bootRoot)


def startSystem(layout, bootRoot, system):
	"""Restart into another system, once. Returns only on an error."""
	dataRoot = join(RUN, "data")
	if system in (UBUNTU, LIBREELEC):
		uuid = blkid(device(layout.data), "UUID")
		if system == UBUNTU:
			prepareUbuntu(dataRoot, bootRoot, uuid)
		else:
			run(["mount", "-o", "remount,rw", dataRoot], check=True)
			try:
				prepareLibreElec(dataRoot, bootRoot)
				sync()
			finally:
				run(["mount", "-o", "remount,ro", dataRoot], check=False)
	else:
		prepareCoreElec(layout, bootRoot)
	if scriptBoard():
		command = (libreElecCommand if system == LIBREELEC else ubuntuCommand)(bootRoot, uuid)
		nextCommand(layout, f"system_name={SYSTEMS[system]}\nsystem_boot={command}\n")
	else:
		writeText(join(bootRoot, CARD, NEXT_SYSTEM + system), "1\n")
	umount(join(RUN, "data"))
	umount(bootRoot)
	rebootTo("sd")


def copyBootFile(source, target):
	"""A file of another system for U-Boot. An update there brings a new one, then it is copied again."""
	info = lstat(source)
	mark = f"{basename(source)} {info.st_size} {int(info.st_mtime)}"
	if isfile(target) and isfile(target + ".txt") and textFile(target + ".txt").strip() == mark:
		return
	if isfile(target + ".txt"):
		remove(target + ".txt")
	copyfile(source, target + ".tmp")
	with open(target + ".tmp", "r+b") as copy:
		fsync(copy.fileno())
	rename(target + ".tmp", target)
	writeText(target + ".txt", mark + "\n")


def copyBootTree(source, target):
	"""The device tree of another system without the 1.8 V modes of the SD card (UHS). A restart leaves the
	card in such a mode, and the boot ROM of the S905 cannot read it then: black until the power is cut.
	The kernel skips a property with an unknown name, so only the names change, not the size."""
	with open(source, "rb") as tree:
		data = tree.read()
	if data[:4] != b"\xd0\x0d\xfe\xed":
		raise ValueError("its device tree has an unknown format")
	strings, size = unpack(">I", data[12:16])[0], unpack(">I", data[32:36])[0]
	names = data[strings:strings + size].replace(b"sd-uhs-", b"no-uhs-")
	writeBootFile(target, data[:strings] + names + data[strings + size:])


# U-Boot loads the parts of another system to these addresses (boards with boot.scr, 2 GB of memory).
# 0x08200000 is aligned to 2 MiB: booti leaves the kernel there, 78 MiB are free up to the device tree.
SCRIPT_KERNEL, SCRIPT_TREE, SCRIPT_INITRD = 0x08200000, 0x0d000000, 0x13000000


def bootCommand(system, files, arguments, start):
	"""One command for boot.scr. It goes on with openATV when a part of it fails."""
	steps = [f"load mmc ${{devnum}}:1 {address:#010x} {CARD}/{system}.{name}" for address, name in files]
	return " && ".join([*steps, f'setenv bootargs "{arguments}"', start])


# ---------------------------------------------------------------- LibreELEC in a directory of the slot partition
# Its initramfs runs /flash/post-flash.sh and /flash/mount-storage.sh when they are there. So it needs no
# partitions: "flash" and "storage" are directories next to the slots. disk= must not name the partition:
# the "hard reset" in the settings of LibreELEC formats what stands there. With a path it empties /storage.

LIBREELEC = "libreelec"
LIBREELEC_FEED = "https://releases.libreelec.tv/releases.json"
LIBREELEC_FILES = "https://releases.libreelec.tv/"
LIBREELEC_ASSET = re.compile(r"LibreELEC-(?:AMLGX|Amlogic)\.aarch64-(\d+)\.(\d+)\.(\d+)-odroid-c2\.img\.gz")
LIBREELEC_TREE = "meson-gxbb-odroidc2.dtb"
LIBREELEC_NEEDED = 1.5  # GB for the setup
LIBREELEC_FLASH = f"""# openATV multiboot: LibreELEC is in the directory {LIBREELEC} of this partition, next to the slots
if [ -f /flash/{LIBREELEC}/flash/SYSTEM ]; then
	mkdir -p /openatv
	mount --move /flash /openatv && mount -o bind /openatv/{LIBREELEC}/flash /flash
fi
"""
LIBREELEC_STORAGE = f"""# openATV multiboot: /storage is a directory of the partition with the slots
mount -o remount,rw /openatv && mount -o bind /openatv/{LIBREELEC}/storage /storage && umount /openatv
# After an update /flash becomes read-only again, and with it the partition. The open file prevents it.
if ( : > /storage/.openatv ) 2>/dev/null; then  # no touch in this busybox
	exec 9>/storage/.openatv
fi
"""


def libreElecReleases(progress):
	"""[(label, (URL, size, sha256))] of the LibreELEC images for this board, the newest stable one first."""
	progress("Asking the LibreELEC server")
	with openUrl(LIBREELEC_FEED, 30, UBUNTU_AGENT) as answer:
		feed = loads(answer.read().decode())
	found = {}
	for series in feed.values():
		for project in series.get("project", {}).values():
			for release in project.get("releases", {}).values():
				for asset in release.get("uboot", ()):
					match = LIBREELEC_ASSET.fullmatch(asset.get("name", ""))
					if match and re.fullmatch("[0-9a-f]{64}", asset.get("sha256", "")):
						found[tuple(int(x) for x in match.groups())] = asset
	# Test versions of the next one are x.90 and higher.
	stable = sorted((x for x in found if x[1] < 90), reverse=True)
	result = []
	for version in [*stable, *sorted((x for x in found if x[1] >= 90 and (not stable or x > stable[0])), reverse=True)]:
		asset = found[version]
		note = "test version" if version[1] >= 90 else "stable"
		result.append((f"{'.'.join(map(str, version))}   {asset.get('timestamp', '')[:10]}   {note}",
		               (LIBREELEC_FILES + asset["name"], int(asset["size"]), asset["sha256"])))
	if not result:
		raise ValueError("No LibreELEC image for this board found.")
	return result[:8]


def installLibreElec(progress, layout, bootRoot, source):
	"""LibreELEC into a directory next to the slots. The caller has released the data partition."""
	url, _, wanted = source
	with Mounted(device(layout.data), join(RUN, "install"), "ext4", writable=True) as dataRoot:
		root, new, image = join(dataRoot, LIBREELEC), join(dataRoot, LIBREELEC + ".new"), join(dataRoot, LIBREELEC + ".img")
		if exists(root):
			raise ValueError("LibreELEC is there already.")
		dropSystem(dataRoot, LIBREELEC)  # what an interrupted setup left
		if disk_usage(dataRoot).free < LIBREELEC_NEEDED * 10 ** 9:
			raise ValueError(f"{LIBREELEC_NEEDED} GB must be free on the slot partition for the setup.")
		try:
			unpackFirstPartition(progress, url, image, "LibreELEC", wanted, decompressobj(16 + MAX_WBITS))
			progress("Copying LibreELEC")
			makedirs(join(new, "flash/amlogic"))
			makedirs(join(new, "storage"))
			with Mounted(image, join(RUN, "system"), "vfat", extra="loop") as files:
				for name in ("KERNEL", "SYSTEM", f"amlogic/{LIBREELEC_TREE}"):
					copyfile(join(files, name), join(new, "flash", name))
					if getsize(join(files, name)) != getsize(join(new, "flash", name)):
						raise OSError(f"{name} was not copied completely.")
			remove(image)
			sync()
			rename(new, root)
			prepareLibreElec(dataRoot, bootRoot)
		except BaseException:
			dropSystem(dataRoot, LIBREELEC)
			raise
		progress("Writing to the card")
		sync()


def prepareLibreElec(dataRoot, bootRoot):
	"""Kernel and device tree on the partition U-Boot reads, the hooks and the remote control."""
	flash, storage = join(dataRoot, LIBREELEC, "flash"), join(dataRoot, LIBREELEC, "storage")
	if not isfile(join(flash, "KERNEL")) or not isfile(join(flash, "SYSTEM")):
		raise OSError("its files are missing")
	with open(join(flash, "KERNEL"), "rb") as source:
		if source.read(4) != b"\x27\x05\x19\x56":
			raise ValueError("its kernel has an unknown format")
	copyBootFile(join(flash, "KERNEL"), join(bootRoot, CARD, LIBREELEC + ".img"))
	copyBootTree(join(flash, "amlogic", LIBREELEC_TREE), join(bootRoot, CARD, LIBREELEC + ".dtb"))
	makedirs(storage, exist_ok=True)
	writeBootFile(join(dataRoot, "post-flash.sh"), LIBREELEC_FLASH.encode())
	writeBootFile(join(flash, "mount-storage.sh"), LIBREELEC_STORAGE.encode())
	if isfile(join(bootRoot, CARD, KEYMAP)):
		writeKeymap(join(bootRoot, CARD, KEYMAP), storage)


def libreElecCommand(_bootRoot, data):
	return bootCommand(LIBREELEC, ((SCRIPT_KERNEL, "img"), (SCRIPT_TREE, "dtb")),
	                   f"boot=UUID={data} disk=/{LIBREELEC}/storage quiet console=ttyAML0,115200n8 console=tty0",
	                   f"bootm {SCRIPT_KERNEL:#010x} - {SCRIPT_TREE:#010x}")


def dropSystem(dataRoot, system, everything=False):
	for name in (system + ".img", system + ".new", *([system] if everything else [])):
		path = join(dataRoot, name)
		if isfile(path):
			remove(path)
		elif isdir(path):
			rmtree(path)


def removeLibreElec(progress, layout, bootRoot):
	progress("Removing LibreELEC")
	for path in glob(join(bootRoot, CARD, LIBREELEC + ".*")):
		remove(path)
	sync()
	with Mounted(device(layout.data), join(RUN, "install"), "ext4", writable=True) as dataRoot:
		if isfile(join(dataRoot, "post-flash.sh")):
			remove(join(dataRoot, "post-flash.sh"))
		dropSystem(dataRoot, LIBREELEC, everything=True)


# ---------------------------------------------------------------- Ubuntu in a directory of the slot partition

UBUNTU = "ubuntu"
UBUNTU_FEED = "https://dl.armbian.com/{}/Resolute_current_"
UBUNTU_VARIANTS = (("xfce", "Ubuntu with desktop (XFCE)", 11, 5), ("minimal", "Ubuntu without desktop", 4, 2))  # GB needed for the setup, GB in use
UBUNTU_FIRST_START = ("Choose it in the boot menu. Its first start asks for a password and a user, with a USB keyboard. "
                      "Until then anybody in your network can log in with the password 1234 (root). A restart of Ubuntu leads back to openATV.")
UBUNTU_AGENT = {"User-Agent": "openATV"}
UBUNTU_BOARDS = {  # name at Armbian, device tree
	"hardkernel,odroid-n2": ("odroidn2", "meson-g12b-odroid-n2.dtb"),
	"hardkernel,odroid-n2-plus": ("odroidn2", "meson-g12b-odroid-n2-plus.dtb"),
	"hardkernel,odroid-c2": ("odroidc2", "meson-gxbb-odroidc2.dtb"),
}
UBUNTU_LOADER = 0x01000000  # the address its U-Boot is made for
UBUNTU_SCRIPT, UBUNTU_KERNEL, UBUNTU_TREE, UBUNTU_INITRD = 0x32000000, 0x34000000, 0x04080000, 0x13000000
UBUNTU_ARGUMENTS = "rootwait rw rootfstype=ext4 console=ttyAML0,115200 console=tty1 consoleblank=0 loglevel=4 splash plymouth.ignore-serial-consoles net.ifnames=0"
# In the initramfs of Ubuntu: its root is a directory of the data partition, next to the slots.
UBUNTU_ROOT_SCRIPT = """#!/bin/sh
# openATV multiboot: the root is the directory openatv.root= of the root file system
case "$1" in prereqs) exit 0 ;; esac
. /scripts/functions
directory=
for word in $(cat /proc/cmdline); do
	case "$word" in openatv.root=*) directory=${word#*=} ;; esac
done
[ -n "$directory" ] || exit 0
[ -x "${rootmnt}/$directory/sbin/init" ] || [ -L "${rootmnt}/$directory/sbin/init" ] || panic "openATV: $directory is missing"
mkdir -p /openatv
mount -o bind "${rootmnt}/$directory" /openatv && umount "${rootmnt}" && mount -o move /openatv "${rootmnt}" || panic "openATV: cannot mount $directory"
"""
# The menu starts Ubuntu once: the file that asked for it goes away.
UBUNTU_STARTED = """#!/bin/sh
# openATV multiboot: the next restart goes to the openATV boot menu again
directory=$(mktemp -d) || exit 1
if mount -t vfat UUID=%s "$directory"; then
	rm -f "$directory"/amlx3sd/next-*
	umount "$directory"
fi
rmdir "$directory"
"""
UBUNTU_UNIT = """[Unit]
Description=openATV multiboot: start the boot menu next time
After=local-fs.target systemd-modules-load.service

[Service]
Type=oneshot
ExecStart=/usr/local/sbin/openatv-started

[Install]
WantedBy=multi-user.target
"""

# U-Boot of this disk starts all systems, that of Armbian would start Ubuntu only (and is too long).
UBUNTU_LOADER_SCRIPT = "/usr/lib/u-boot/platform_install.sh"
UBUNTU_NO_LOADER = """# openATV multiboot: U-Boot of this disk starts openATV and all other systems, it must stay.
DIR=/usr/lib/linux-u-boot-current-%s
write_uboot_platform() { echo "openATV multiboot: U-Boot is not changed." >&2; }
write_uboot_platform_mtd() { write_uboot_platform; }
"""
UBUNTU_INI = re.compile(r"\n# Ubuntu: [^\n]*\nsetenv boot_ubuntu [^\n]*\nif test [^\n]*next-ubuntu;[^\n]*\n")
UBUNTU_MOUNTS = {"proc": "proc", "sys": "sysfs", "dev": "devtmpfs", "run": "tmpfs", "tmp": "tmpfs"}


def ubuntuBoard():
	"""(name at Armbian, device tree) of this board"""
	board = next((UBUNTU_BOARDS[x] for x in textFile("/proc/device-tree/compatible").split("\0") if x in UBUNTU_BOARDS), None)
	if not board:
		raise ValueError("no Ubuntu for this board")
	return board


def download(url):
	"""The size, then the parts of a file. A connection that breaks or stands still goes on at the same
	place: the servers send their clients to mirrors, the next one may be better."""
	size = done = tries = 0
	while True:
		try:
			with openUrl(url, 30, {**UBUNTU_AGENT, **({"Range": f"bytes={done}-"} if done else {})}) as answer:
				if not done:
					size = int(answer.headers["Content-Length"] or 0)
					yield size
				elif answer.status != 206:
					raise OSError("The server cannot continue an interrupted download.")
				while data := answer.read(1 << 18):
					done += len(data)
					yield data
			if done >= size:
				return
			reason = "connection closed"
		except (TimeoutError, ConnectionError, HTTPException) as error:
			reason = error
		tries += 1
		log(f"download interrupted at {done} of {size}: {reason}")
		if tries > 10:
			raise OSError("The download was interrupted too often. Try again later.")
		sleep(2)


def unpackFirstPartition(progress, url, path, title, wanted, unpacker):
	"""The first partition of a packed image from the internet into a file with holes, checked by its SHA-256."""
	check, table, position, done, shown = sha256(), b"", 0, 0, -1
	first = last = 0
	zero = bytes(65536)
	try:
		with open(path, "wb") as target:
			for data in download(url):
				if isinstance(data, int):
					size = data
					continue
				check.update(data)
				done += len(data)
				if size and done * 100 // size != shown:
					shown = done * 100 // size
					progress(f"Downloading {title} {min(shown, 100)}%")
				chunk = unpacker.decompress(data)
				if len(table) < 512:
					table += chunk[:512 - len(table)]
					if len(table) == 512:
						if table[510:] != b"\x55\xaa":
							raise ValueError("The image has no partition table.")
						first, count = unpack("<II", table[454:462])
						first, last = first * 512, (first + count) * 512
				begin, end = max(first, position), min(last, position + len(chunk))
				view = memoryview(chunk)
				while begin < end:
					part = view[begin - position:min(begin + 65536 - (begin - first) % 65536, end) - position]
					if part != zero[:len(part)]:
						target.seek(begin - first)
						target.write(part)
					begin += len(part)
				position += len(chunk)
			target.truncate(last - first)
	except (LZMAError, ZlibError, HTTPException) as error:
		raise ValueError(f"The download is damaged or not complete: {error}") from error
	if check.hexdigest() != wanted or not unpacker.eof:
		raise ValueError("The download is damaged.")


def insideUbuntu(root, *command):
	return ["chroot", root, "/usr/bin/env", "-i", "PATH=/usr/sbin:/usr/bin:/sbin:/bin", "LANG=C", "HOME=/root", *command]


def writeUbuntuFile(path, text, mode=0o644):
	makedirs(path.rsplit("/", 1)[0], exist_ok=True)
	with open(path, "w", encoding="utf-8") as target:
		target.write(text)
	chmod(path, mode)


def configureUbuntu(root, data, boot):
	writeUbuntuFile(join(root, "etc/fstab"), f"UUID={data} / ext4 defaults,noatime,errors=remount-ro 0 1\ntmpfs /tmp tmpfs defaults,nosuid,nodev 0 0\n")
	writeUbuntuFile(join(root, "etc/initramfs-tools/scripts/local-bottom/openatv"), UBUNTU_ROOT_SCRIPT, 0o755)
	writeUbuntuFile(join(root, "usr/local/sbin/openatv-started"), UBUNTU_STARTED % boot, 0o755)
	writeUbuntuFile(join(root, "etc/systemd/system/openatv-started.service"), UBUNTU_UNIT)
	wants = join(root, "etc/systemd/system/multi-user.target.wants")
	if not islink(join(wants, "openatv-started.service")):
		symlink("/etc/systemd/system/openatv-started.service", join(wants, "openatv-started.service"))
	# It would enlarge the data partition with the slots of openATV.
	writeUbuntuFile(join(root, "etc/systemd/system/armbian-resize-filesystem.service.d/openatv.conf"), "[Unit]\nConditionPathExists=!/etc/systemd/system/openatv-started.service\n")
	if islink(join(wants, "armbian-resize-filesystem.service")):
		remove(join(wants, "armbian-resize-filesystem.service"))
	# /dev of this small system comes without udev: scripts of Ubuntu read from /dev/fd.
	for name, target in (("fd", "/proc/self/fd"), ("stdin", "fd/0"), ("stdout", "fd/1"), ("stderr", "fd/2")):
		if not islink(join("/dev", name)):
			symlink(target, join("/dev", name))
	done = []
	try:
		for name, kind in UBUNTU_MOUNTS.items():
			run(["mount", "-t", kind, kind, join(root, name)], check=True)
			done.append(name)
		run(insideUbuntu(root, "dpkg-divert", "--local", "--rename", "--divert", UBUNTU_LOADER_SCRIPT + ".armbian", "--add", UBUNTU_LOADER_SCRIPT), check=True)
		writeUbuntuFile(join(root, UBUNTU_LOADER_SCRIPT[1:]), UBUNTU_NO_LOADER % ubuntuBoard()[0])
		run(insideUbuntu(root, "update-initramfs", "-u", "-k", "all"), check=True)
	finally:
		for name in reversed(done):
			run(["umount", "-l", join(root, name)], check=False)


def installUbuntu(progress, layout, bootRoot, variant, needed):
	"""Ubuntu into a directory next to the slots. The caller has released the data partition."""
	data, boot = blkid(device(layout.data), "UUID"), blkid(device(layout.boot), "UUID")
	work = join(RUN, "ubuntu")
	with Mounted(device(layout.data), join(RUN, "install"), "ext4", writable=True) as dataRoot:
		root, new, image = join(dataRoot, UBUNTU), join(dataRoot, UBUNTU + ".new"), join(dataRoot, UBUNTU + ".img")
		if exists(root):
			raise ValueError("Ubuntu is there already.")
		progress("Preparing the slot partition")
		dropSystem(dataRoot, UBUNTU)  # what an interrupted setup left
		if disk_usage(dataRoot).free < needed * 10 ** 9:
			raise ValueError(f"{needed} GB must be free on the slot partition for the setup.")
		mounted = []
		try:
			url = UBUNTU_FEED.format(ubuntuBoard()[0]) + variant
			with openUrl(url + ".sha", 30, UBUNTU_AGENT) as answer:
				wanted = answer.read(200).split()[0].decode()
			unpackFirstPartition(progress, url, image, "Ubuntu", wanted, LZMADecompressor())
			makedirs(new)
			makedirs(work, exist_ok=True)
			run(["mount", "-o", "loop,ro", image, work], check=True)
			mounted.append(work)
			run(["mount", "-o", "bind", new, join(work, "mnt")], check=True)
			mounted.append(join(work, "mnt"))
			flags = "--xattrs --xattrs-include='*' --acls --numeric-owner"
			watchCopy(progress, insideUbuntu(work, "/bin/bash", "-c", f"set -o pipefail; cd / && tar --one-file-system {flags} -cf - . | tar -C /mnt {flags} -xpf -"),
			          dataRoot, usedSpace(work), "Copying Ubuntu")
			for path in reversed(mounted):
				run(["umount", path], check=True)
			mounted = []
			remove(image)
			progress("Preparing Ubuntu, this takes a minute")
			configureUbuntu(new, data, boot)
			sync()
			rename(new, root)
			prepareUbuntu(dataRoot, bootRoot, data)
		except BaseException:
			for path in reversed(mounted):
				run(["umount", path], check=False)
			if not any(isMounted(join(new, x)) for x in UBUNTU_MOUNTS):
				dropSystem(dataRoot, UBUNTU)
			raise
		progress("Writing to the eMMC" if layout.internal else "Writing to the card")
		sync()


def removeUbuntu(progress, layout, bootRoot):
	progress("Removing Ubuntu")
	for path in [join(bootRoot, CARD, NEXT_SYSTEM + UBUNTU)] + glob(join(bootRoot, CARD, UBUNTU + ".*")):
		if isfile(path):
			remove(path)
	if not scriptBoard():
		setUbuntuBootIni(bootRoot, "")
	sync()
	with Mounted(device(layout.data), join(RUN, "install"), "ext4", writable=True) as dataRoot:
		dropSystem(dataRoot, UBUNTU, everything=True)


def inRoot(root, path):
	"""Follow links of another system inside its own root."""
	for _ in range(8):
		if not islink(join(root, path)):
			return join(root, path)
		link = readlink(join(root, path))
		path = link[1:] if link.startswith("/") else join(path.rsplit("/", 1)[0], link)
	raise OSError("too many links")


def ubuntuLoader(root):
	"""The U-Boot of Ubuntu without its header. The one of 2015 in the eMMC cannot start kernels of today,
	but it can start this one. It does not find the eMMC then: the old one loads all files, and the first
	entry of its boot order (USB boot by the ROM) runs our script in the memory instead."""
	paths = glob(join(root, "usr/lib/linux-u-boot-*-odroidn2/u-boot-dtb.img"))
	if not paths:
		raise OSError("its U-Boot is missing")
	with open(paths[0], "rb") as source:
		data = source.read()
	magic, size, load = unpack(">I8xII", data[:20])
	if magic != 0x27051956 or load != UBUNTU_LOADER or len(data) < size + 64:
		raise ValueError("its U-Boot has an unknown format")
	data = data[64:64 + size]
	name = b"\0bootcmd_romusb="
	first = data.find(name) + len(name)
	last = data.find(b"\0", first)
	command = f"source {UBUNTU_SCRIPT:#x}".encode()
	if data.count(name) != 1 or last - first < len(command) or b"boot_targets=romusb " not in data:
		raise ValueError("its U-Boot has an unknown boot order")
	data = data[:first] + command.ljust(last - first) + data[last:]
	return data.replace(b"\0bootdelay=2\0", b"\0bootdelay=0\0")


def ubuntuScript(data, initrdSize):
	"""Boot script for the U-Boot of Ubuntu (image type script), all files are in the memory already."""
	text = (f"setenv bootargs \"root=UUID={data} openatv.root={UBUNTU} {UBUNTU_ARGUMENTS}\"\n"
	        "echo Starting Ubuntu\n"
	        f"booti {UBUNTU_KERNEL:#x} {UBUNTU_INITRD:#x}:{initrdSize:x} {UBUNTU_TREE:#x}\n"
	        "echo Ubuntu does not start, back to openATV in 30 seconds\nsleep 30\nreset\n").encode()
	body = pack(">II", len(text), 0) + text
	header = [0x27051956, 0, 0, len(body), 0, 0, crc32(body), 5, 22, 6, 0, b"openATV: Ubuntu"]
	header[1] = crc32(pack(">7I4B32s", *header))
	return pack(">7I4B32s", *header) + body


def prepareUbuntu(dataRoot, bootRoot, data):
	"""Kernel, initramfs and device tree of Ubuntu on the partition U-Boot reads. An update in Ubuntu brings new ones."""
	root = join(dataRoot, UBUNTU)
	if not isdir(root):
		raise OSError("its files are missing")
	tree = ubuntuBoard()[1]
	tree = join(inRoot(root, "boot/dtb"), "amlogic", tree)
	copyBootFile(inRoot(root, "boot/Image"), join(bootRoot, CARD, UBUNTU + ".img"))
	copyBootFile(inRoot(root, "boot/initrd.img"), join(bootRoot, CARD, UBUNTU + ".rd"))
	if scriptBoard():
		copyBootTree(tree, join(bootRoot, CARD, UBUNTU + ".dtb"))
		return
	copyBootFile(tree, join(bootRoot, CARD, UBUNTU + ".dtb"))
	writeBootFile(join(bootRoot, CARD, UBUNTU + ".ub"), ubuntuLoader(root))
	writeBootFile(join(bootRoot, CARD, UBUNTU + ".scr"), ubuntuScript(data, getsize(join(bootRoot, CARD, UBUNTU + ".rd"))))
	setUbuntuBootIni(bootRoot, ubuntuBootIni())
	sync()


def ubuntuCommand(bootRoot, data):
	if getsize(join(bootRoot, CARD, UBUNTU + ".img")) > SCRIPT_TREE - SCRIPT_KERNEL:
		raise ValueError("its kernel is too large")
	# ${filesize} is the size of the last file: the initramfs
	return bootCommand(UBUNTU, ((SCRIPT_KERNEL, "img"), (SCRIPT_TREE, "dtb"), (SCRIPT_INITRD, "rd")),
	                   f"root=UUID={data} openatv.root={UBUNTU} {UBUNTU_ARGUMENTS}",
	                   f"booti {SCRIPT_KERNEL:#010x} {SCRIPT_INITRD:#010x}:${{filesize}} {SCRIPT_TREE:#010x}")


def setUbuntuBootIni(bootRoot, lines):
	path = join(bootRoot, "boot.ini")
	with open(path, encoding="utf-8") as source:
		old = source.read()
	head, mark, rest = UBUNTU_INI.sub("", old).partition("\nsetenv dtb_mem_addr")
	if not mark:
		raise ValueError("boot.ini is not the one of this image.")
	writeBootFile(path, (head + lines + mark + rest).encode())


def ubuntuBootIni():
	"""Lines for boot.ini: Ubuntu once, when the menu has asked for it."""
	files = ((UBUNTU_KERNEL, "img"), (UBUNTU_INITRD, "rd"), (UBUNTU_TREE, "dtb"), (UBUNTU_SCRIPT, "scr"), (UBUNTU_LOADER, "ub"))
	loads = "; ".join(f"load mmc ${{mmc_dev}}:1 {address:#010x} {CARD}/{UBUNTU}.{name}" for address, name in files)
	return ("\n# Ubuntu: only after the restart from the boot menu, which leaves this file. Its own U-Boot starts it.\n"
	        f"setenv boot_ubuntu \"{loads}; dcache flush; icache flush; go {UBUNTU_LOADER:#010x}\"\n"
	        "if test \"${reboot_mode}\" = \"update\"; then if load mmc ${mmc_dev}:1 0x32000000 " + f"{CARD}/{NEXT_SYSTEM}{UBUNTU}" + "; then run boot_ubuntu; fi; fi\n")


def coreElecReleases(progress):
	"""[(label, URL, size)] of the CoreELEC images for this board, the newest first."""
	progress("Asking the CoreELEC server")
	with openUrl(COREELEC_FEED, 30) as answer:
		releases = loads(answer.read().decode())
	result = []
	for release in releases:
		for asset in release.get("assets", ()):
			if COREELEC_ASSET.fullmatch(asset.get("name", "")):
				note = "test version" if release.get("prerelease") else "stable"
				result.append((f"{release['tag_name']}   {release['published_at'][:10]}   {note}", (asset["browser_download_url"], int(asset["size"]))))
	if not result:
		raise ValueError("No CoreELEC image for this board found.")
	return result[:8]


def writeStream(progress, chunks, targets):
	"""Write parts of an image that comes as a stream. targets: [(partition entry 0 or 1, device)]."""
	position, table, files = 0, b"", []
	try:
		for chunk in chunks:
			if len(table) < 512:
				table += chunk[:512 - len(table)]
				if len(table) == 512:
					if table[510:512] != b"\x55\xaa":
						raise ValueError("The image has no partition table.")
					for entry, name in targets:
						first, count = unpack("<II", table[446 + entry * 16 + 8:446 + entry * 16 + 16])
						if not count or count > sectors(name):
							raise ValueError(f"The image does not fit on {name}.")
						files.append((first * 512, (first + count) * 512, open(device(name), "r+b")))
			for first, last, target in files:
				begin, end = max(first, position), min(last, position + len(chunk))
				if begin < end:
					target.seek(begin - first)
					target.write(chunk[begin - position:end - position])
			position += len(chunk)
		if not files or position < max(x[1] for x in files):
			raise ValueError("The image is too short.")
		for _, _, target in files:
			target.flush()
			fsync(target.fileno())
	finally:
		for _, _, target in files:
			target.close()


def downloadChunks(progress, url, size, text):
	"""Content of a gzip file from the internet; its checksum is that of gzip."""
	done, shown, unpacker = 0, -1, decompressobj(16 + MAX_WBITS)
	with openUrl(url, 60) as answer:
		while True:
			data = answer.read(1 << 20)
			if not data:
				break
			done += len(data)
			if size and done * 100 // size != shown:
				shown = done * 100 // size
				progress(f"{text} {min(shown, 100)}%")
			yield unpacker.decompress(data)
	yield unpacker.flush()
	if not unpacker.eof or (size and done != size):
		raise ValueError("The download is not complete.")


def writeCoreElec(progress, disk, source):
	flash, storage = partitionOf(disk, 5), partitionOf(disk, 6)
	writeStream(progress, downloadChunks(progress, *source, "Downloading CoreELEC"), [(0, flash), (1, storage)])
	progress("Preparing CoreELEC")
	if run(["e2fsck", "-fy", device(storage)], check=False).returncode >= 4:
		raise OSError("the storage of CoreELEC is damaged")
	run(["resize2fs", "-f", device(storage)], check=True)
	# CoreELEC would enlarge "its" second partition at the first start and break this table.
	with Mounted(device(storage), join(RUN, "system"), "ext4", writable=True) as root:
		for name in (".please_resize_me", ".please_resize_me.old"):
			if isfile(join(root, name)):
				remove(join(root, name))
	with Mounted(device(flash), join(RUN, "system"), "vfat") as root:
		with open(join(root, "dtb.img"), "rb") as tree:
			boardTree(tree.read())  # raises where the board is missing
	return blkid(device(flash), "UUID"), blkid(device(storage), "UUID")


def coreElecBootIni(flash, storage):
	"""Lines for boot.ini: CoreELEC once, when the menu has asked for it."""
	arguments = (f"boot=UUID={flash} disk=UUID={storage} BOOT_IMAGE=kernel.img console=ttyS0,115200 console=tty0 no_console_suspend "
	             "vout=1080p60hz,dis frac_rate_policy=0 hdmitx=,444,8bit hdr_policy=1 quiet")
	return ("\n# CoreELEC: only after the restart from the boot menu, which leaves this file\n"
	        f"setenv coreelec_args \"{arguments}\"\n"
	        "setenv boot_coreelec \"load mmc ${mmc_dev}:5 0x08000000 kernel.img; load mmc ${mmc_dev}:1 0x01000000 amlx3sd/coreelec.dtb; setenv bootargs ${coreelec_args}; bootm 0x08000000\"\n"
	        f"if test \"${{reboot_mode}}\" = \"update\"; then if load mmc ${{mmc_dev}}:1 0x13000000 {CARD}/{NEXT_SYSTEM}coreelec; then run boot_coreelec; fi; fi\n")


def partitionTable(plan):
	lines = ["label: dos", "unit: sectors", ""]
	for part in plan:
		lines.append(f"start={part['start']}, size={part['sectors']}, type={part['type']}" + (", bootable" if part["number"] == 1 else ""))
	return "\n".join(lines) + "\n"


def partitionEmmc(progress, layout, disk, plan):
	"""New partition table. The U-Boot in front of the first partition stays, or comes from the card."""
	progress("Partitioning the eMMC")
	node = device(disk)
	with open(node, "rb") as source:
		front = source.read(UBOOT_END * 512)
	if front[528:532] != b"@AML":
		log("eMMC: no U-Boot, taking the one of the card")
		with open(device(layout.disk), "rb") as source:
			front = source.read(UBOOT_END * 512)
		if front[528:532] != b"@AML":
			raise ValueError("Neither the eMMC nor the SD card has a U-Boot for this board.")
	old = [basename(x) for x in glob(join(BLOCK, disk + "p*"))]
	for name in old:
		run(["partx", "--delete", "--nr", textFile(join(BLOCK, name, "partition")), node], check=False)
	# File systems of the old partitions must not show through in the new ones.
	with open(node, "r+b") as target:
		for part in plan:
			target.seek(part["start"] * 512)
			target.write(bytes(1 << 20))
		target.flush()
		fsync(target.fileno())
	run(["sfdisk", "--no-reread", "--no-tell-kernel", "--wipe", "never", "--wipe-partitions", "never", node], input=partitionTable(plan), text=True, check=True)
	with open(node, "r+b") as target:
		table = target.read(512)
		target.seek(0)
		target.write(front[:440] + table[440:512] + front[512:])
		target.flush()
		fsync(target.fileno())
	run(["partx", "--add", node], check=True)
	for attempt in range(100):
		if all(x["type"] == "f" or (partitionOf(disk, x["number"]) and exists(device(partitionOf(disk, x["number"])))) for x in plan):
			break
		sleep(0.1)
	else:
		raise OSError("The new partitions did not appear.")
	for part in plan:
		if part["type"] != "f" and sectors(partitionOf(disk, part["number"])) != part["sectors"]:
			raise OSError(f"Partition {part['number']} has the wrong size.")


def usedSpace(path):
	state = statvfs(path)
	return (state.f_blocks - state.f_bfree) * state.f_frsize


def watchCopy(progress, command, target, need, text):
	"""Run a copy with a progress in percent, by the space it takes."""
	first = usedSpace(target)
	copy = Popen(command)
	shown = -1
	while copy.poll() is None:
		value = min(99, max(0, usedSpace(target) - first) * 100 // max(need, 1))
		if value != shown:
			shown = value
			progress(f"{text} {value}%")
		sleep(0.5)
	if copy.returncode:
		raise OSError(f"{text}: copy failed ({copy.returncode})")


def copyTree(progress, source, target, text):
	need = int(run(["du", "-skx", source], capture_output=True, text=True, check=True).stdout.split()[0]) * 1024
	watchCopy(progress, ["cp", "-a", source, target], target, need, text)


def countFiles(root):
	return sum(len(files) + len(folders) for _, folders, files in walk(root))


def copyBootFiles(bootRoot, target):
	for folder, _, files in walk(bootRoot):
		inside = relpath(folder, bootRoot)
		for name in files:
			path = name if inside == "." else join(inside, name)
			if CARD_ONLY.fullmatch(path):
				continue
			makedirs(join(target, inside), exist_ok=True)
			copyfile(join(folder, name), join(target, path))


def setUpEmmc(progress, layout, bootRoot, dataRoot, plan, slots, coreelec=None):
	disk = emmcDisk()
	if not ownEmmcBoard() or layout.internal or not disk or disk == layout.disk or mptPartitions(disk):
		raise ValueError("The eMMC of this box is not touched.")
	filled = [x for x in SLOTS if slotInfo(dataRoot, x)]
	if not filled:
		raise ValueError("The SD card has no image to copy.")
	setReadOnly([disk, *[basename(x) for x in glob(join(BLOCK, disk + "p*"))]], False)
	partitionEmmc(progress, layout, disk, plan)
	boot, kernel, data = (partitionOf(disk, x) for x in (1, 2, 3))
	progress("Formatting the eMMC")
	run(["mkfs.vfat", "-F", "32", "-n", BOOT_LABEL, device(boot)], check=True, capture_output=True)
	run(["mke2fs", "-t", "ext4", "-F", "-q", "-b", "4096", "-m", "0", "-L", DATA_LABEL, "-O", "^orphan_file", device(data)], check=True)
	uuid = blkid(device(data), "UUID")
	ids = writeCoreElec(progress, disk, coreelec) if coreelec else None
	with Mounted(device(data), join(RUN, "install"), "ext4", writable=True) as root:
		for slot in filled:
			copyTree(progress, join(dataRoot, f"linuxrootfs{slot}"), root, f"Copying slot {slot}")
		for slot in range(1, slots + 1):
			makedirs(join(root, f"linuxrootfs{slot}"), exist_ok=True)
		progress("Writing to the eMMC")
		sync()
		for slot in filled:
			if countFiles(join(dataRoot, f"linuxrootfs{slot}")) != countFiles(join(root, f"linuxrootfs{slot}")):
				raise OSError(f"Slot {slot} was not copied completely.")
	progress("Copying the kernel")
	digests = []
	with open(device(layout.kernel), "rb") as source, open(device(kernel), "r+b") as target:
		image = source.read(KERNEL_PART_BYTES)
		target.write(image)
		target.flush()
		fsync(target.fileno())
		ioctl(target.fileno(), BLKFLSBUF, 0)
		target.seek(0)
		digests = [sha256(image).digest(), sha256(target.read(len(image))).digest()]
	if digests[0] != digests[1]:
		raise OSError("The kernel on the eMMC differs from the one on the card.")
	progress("Copying the boot files")
	with Mounted(device(boot), join(RUN, "install"), "vfat", writable=True) as root:
		copyBootFiles(bootRoot, root)
		for slot in range(1, slots + 1):
			writeText(join(root, f"STARTUP_{slot}"), f"root=UUID={uuid} rootsubdir=linuxrootfs{slot} kernel={device(kernel)} kernelpolicy=slot1 rootfstype=ext4 rw rootwait\n")
		first = Startup(bootRoot).default()
		writeText(join(root, "STARTUP"), textFile(join(root, f"STARTUP_{first if first in filled else filled[0]}")) + "\n")
		writeText(join(root, "STARTUP_RECOVERY"), "bootcmd=amlx3sd recovery\n")
		ini = textFile(join(bootRoot, "boot.ini")) + "\n"
		if ids:
			head, mark, rest = ini.partition("\nsetenv dtb_mem_addr")
			if not mark:
				raise ValueError("boot.ini of the card is not the one of this image.")
			ini = head + coreElecBootIni(*ids) + mark + rest
			writeText(join(root, CARD, SYSTEM_MARK + "coreelec"), "CoreELEC on partition 5 and 6\n")
		writeText(join(root, "boot.ini"), ini)
	sync()
	setReadOnly([disk, *[basename(x) for x in glob(join(BLOCK, disk + "p*"))]], True)
	return slots


# ---------------------------------------------------------------- slot installation

def zipMembers(archive):
	files = [x.filename for x in archive.infolist() if not x.is_dir()]
	for prefix in (f"{MACHINE}/", ""):
		kernel, root = f"{prefix}kernel.bin", f"{prefix}rootfs.tar.bz2"
		if kernel in files and root in files:
			return kernel, root
	raise ValueError(f"Choose an {MACHINE} flash ZIP with {MACHINE}/kernel.bin and rootfs.tar.bz2.")


def installSlot(progress, layout, zipPath, slot):
	with ZipFile(zipPath) as archive:
		kernelName, rootName = zipMembers(archive)
		kernel = archive.read(kernelName)
		if kernel[:8] != b"ANDROID!" or len(kernel) > KERNEL_PART_BYTES:
			raise ValueError(f"kernel.bin is not an {MACHINE} kernel image.")
		with Mounted(device(layout.data), join(RUN, "install"), "ext4", writable=True) as data:
			target = join(data, f"linuxrootfs{slot}")
			stage = join(data, f".linuxrootfs{slot}.new")
			if exists(stage):
				rmtree(stage)
			makedirs(stage)
			progress(f"Unpacking the root filesystem into slot {slot}")
			with archive.open(rootName) as stream, openTar(fileobj=stream, mode="r|bz2") as tar:
				tar.extractall(stage, numeric_owner=True, filter="fully_trusted")
			if not isfile(join(stage, "usr/bin/enigma2")):
				rmtree(stage)
				raise ValueError("The image has no Enigma2.")
			old = join(data, f".linuxrootfs{slot}.old")
			if exists(target):
				rename(target, old)
			rename(stage, target)
			progress("Removing the previous slot contents")
			if exists(old):
				rmtree(old)
	if slot == 1:
		progress("Writing the shared kernel")
		with open(device(layout.kernel), "r+b") as part:
			part.write(kernel)
			part.flush()
			fsync(part.fileno())
	sync()
	return slot


# ---------------------------------------------------------------- image download (into a slot, never the eMMC)
# Like Flash Online in Enigma2. oe-alliance/bootmenu has the list amlx3sd/images, one
# distribution per line as "Name","URL" or Name URL. For an openATV entry
# (images.mynonpublic.com/openatv/<version>/current.php?open=<box>) the images come from
# the server's JSON feed json/<box>, the one Flash Online reads; any other URL is a JSON
# feed of that form or one image. Only *multiboot.zip images are offered: sdcard, usb
# and emmc ZIPs cannot be installed into a slot. A file amlx3sd/images on the SD boot
# partition takes the place of the list, e.g. for a test or an own server.

IMAGE_FEED = f"https://raw.githubusercontent.com/oe-alliance/bootmenu/master/{MACHINE}/images"
IMAGE_LIST = "images"
CA_BUNDLE = "/etc/ssl/certs/ca-certificates.crt"


def openUrl(url, timeout, headers=None):
	try:
		return urlopen(Request(url, headers=headers or {}), timeout=timeout, context=create_default_context(cafile=CA_BUNDLE if isfile(CA_BUNDLE) else None))
	except HTTPError as error:  # the server answered: no network problem
		raise ValueError(f"{url}\nThe server answered {error.code} {error.reason}.") from error
	except URLError as error:
		raise ValueError(f"{url}\ncannot be loaded: {error.reason}. Check the network cable.") from error


def parseImageList(text):
	images = []
	for line in text.splitlines():
		line = line.strip()
		if not line or line.startswith("#"):
			continue
		if line.startswith('"'):
			fields = next(csvReader([line]), [])
			name, url = (fields[0].strip(), fields[1].strip()) if len(fields) >= 2 else ("", "")
		else:
			words = line.rsplit(None, 1)
			name, url = (words[0].replace("_", " "), words[1]) if len(words) == 2 else ("", words[0])
		address = urlsplit(url)
		if address.scheme in ("https", "http") and address.hostname and not any(x.isspace() for x in url):
			images.append((name or address.hostname, url))
	if not images:
		raise ValueError("The image list has no download entry.")
	return images


def imageList(progress, bootRoot):
	local = join(bootRoot, CARD, IMAGE_LIST)
	if isfile(local):
		return parseImageList(textFile(local))
	progress("Reading the image list")
	with openUrl(IMAGE_FEED, 20) as source:
		data = source.read(65537)
	if len(data) > 65536:
		raise ValueError("The image list is too long.")
	return parseImageList(data.decode("utf-8-sig", errors="replace"))


MULTIBOOT_SUFFIX = "multiboot.zip"


def openAtvFeed(url):
	"""JSON feed and version of an openATV current.php entry, else (None, None)."""
	address = urlsplit(url)
	parts = address.path.strip("/").split("/")  # openatv/8.0/current.php
	box = parse_qs(address.query).get("open", [""])[0]
	if address.hostname != "images.mynonpublic.com" or len(parts) != 3 or parts[2] != "current.php" or not box or "/" in box:
		return None, None
	return f"https://{address.hostname}/{parts[0]}/json/{box}", parts[1]


def feedImages(progress, url):
	"""(file name, link) of the multiboot ZIPs a list entry offers, newest first."""
	feed, version = openAtvFeed(url)
	progress("Reading the images on the server")
	with openUrl(feed or url, 30) as source:
		isJson = feed is not None or source.headers.get_content_type() == "application/json"
		if not isJson:  # one image: its name is enough, the download comes later
			name = basename(source.headers.get_filename() or urlsplit(source.geturl()).path)
			if not name.lower().endswith(MULTIBOOT_SUFFIX):
				raise ValueError(f"{name or url}\nis not a multiboot image; only *{MULTIBOOT_SUFFIX} can go into a slot.")
			return [(name, url)]
		data = source.read(8 * 1024 ** 2 + 1)
	if len(data) > 8 * 1024 ** 2:
		raise ValueError("The image list of the server is too long.")
	try:
		categories = loads(data.decode("utf-8-sig"))
	except ValueError as error:
		raise ValueError(f"{feed or url}\ndoes not answer with an image list.") from error
	found = []
	for category, images in (categories.items() if isinstance(categories, dict) else ()):
		if version and not str(category).startswith(version) or not isinstance(images, dict):
			continue
		for image in images.values():
			if not isinstance(image, dict):
				continue
			name, link = basename(str(image.get("name", ""))), str(image.get("link", ""))
			if name.lower().endswith(MULTIBOOT_SUFFIX) and urlsplit(link).scheme in ("https", "http"):
				found.append((image.get("date") or 0, name, link))
	if not found:
		raise ValueError(f"No {MACHINE} multiboot image on {urlsplit(feed or url).hostname}" + (f" for {version}" if version else "") + " yet.")
	return [(name, link) for _, name, link in sorted(found, key=lambda x: (x[0], x[1]), reverse=True)]


def downloadImage(progress, url, directory):
	"""The ZIP goes to /tmp (memory): the SD card keeps its slots as they are until the install."""
	with open("/proc/meminfo") as info:
		available = next(int(x.split()[1]) * 1024 for x in info if x.startswith("MemAvailable:"))
	budget = min(disk_usage(directory).free, available) - 128 * 1024 ** 2
	message = "Not enough free memory for the download. Copy the image ZIP to USB and install it from there."
	progress("Connecting to the image server")
	with openUrl(url, 30) as source:
		# current.php names the ZIP only in its answer.
		filename = basename(source.headers.get_filename() or urlsplit(source.geturl()).path).strip()
		path = join(directory, filename if filename.lower().endswith(".zip") and not filename.startswith(".") else "image.zip")
		header = source.headers.get("Content-Length")
		length = int(header) if header is not None else None
		if budget <= 0 or length is not None and length > budget:
			raise ValueError(message)
		count, lastUpdate = 0, monotonic()
		with open(path, "xb") as target:
			while data := source.read(1024 * 1024):
				count += len(data)
				if count > budget:
					raise ValueError(message)
				target.write(data)
				if monotonic() - lastUpdate >= 0.5:
					progress(f"Downloading the image   {count * 100 // length}%" if length else f"Downloaded {count // 1024 ** 2} MiB")
					lastUpdate = monotonic()
	if length is not None and count != length:
		raise ValueError("The image download is incomplete.")
	return path


def downloadAndInstall(progress, layout, url, slot):
	with TemporaryDirectory(dir="/tmp") as directory:
		path = downloadImage(progress, url, directory)
		progress(f"Checking {basename(path)}")
		try:
			archive = ZipFile(path)
		except BadZipFile as error:
			raise ValueError(f"The download is not a ZIP file. Does the image server offer an {MACHINE} image?") from error
		with archive:
			zipMembers(archive)
			damaged = archive.testzip()
		if damaged:
			raise ValueError(f"The downloaded image is damaged ({damaged}).")
		return installSlot(progress, layout, path, slot)


# ---------------------------------------------------------------- Android device tree export (read only)

def exportAndroidDtb(progress, bootRoot):
	folder = join(bootRoot, CARD, "export")
	makedirs(folder, exist_ok=True)
	saved = []
	if exists("/dev/dtb"):
		with open("/dev/dtb", "rb") as source:
			data = source.read(4 * 1024 ** 2)
		with open(join(folder, "android-dtb.bin"), "wb") as target:
			target.write(data)
		saved.append("android-dtb.bin")
	reserved = next((device(x) for x in ("reserved",) if exists(device(x))), None)
	if reserved:
		with open(reserved, "rb") as source:
			source.seek(4 * 1024 ** 2)
			data = source.read(512 * 1024)
		with open(join(folder, "android-reserved-dtb-area.bin"), "wb") as target:
			target.write(data)
		saved.append("android-reserved-dtb-area.bin")
	with open(join(folder, "system.txt"), "w") as target:
		target.write(systemInfo(readProps(join(bootRoot, CARD, ANDROID_INFO))) + "\n\n")
		target.write(textFile("/proc/partitions") + "\n\n" + textFile("/proc/cmdline") + "\n")
	saved.append("system.txt")
	sync()
	return ", ".join(saved)


# ---------------------------------------------------------------- video decoder firmware for the TEE (read only)
# The secure OS (Amlogic BL32) of these boxes lets the video decoder run only after
# its trusted application has checked the signed decoder firmware package. Both are
# specific to the box's BL32 and come with its own Android, in the vendor partition:
# copied (read only) to amlx3sd/tee/ on the boot partition, again when the SD card
# moves to another box. Enigma2 hands them to the TEE at every start (amlx3sd-vdec-tee).

TEE_FOLDER = "tee"
TEE_FIRMWARE = "lib/firmware/video/video_ucode.bin"
TEE_TA_DIR = "lib/teetz"
GPU_FIRMWARE = "lib/firmware/mali_csffw.bin"  # S905X5M / S905A only, see amlx4sd-gpu
# MaxLinear MxL248 tuner (Beacon UCA-BI60R): its firmware is part of Android's driver.
TUNER_MODULE = "lib/modules/mxl248_fe.ko"
TUNER_FIRMWARE = "dvb-demod-mxl248.fw"  # the name the driver asks for, see amlx3sd-dvb
TUNER_MAGIC = bytes.fromhex("4d31100240000080")
TEE_CONTENT = "2"  # raised when more files are copied: the folder is filled again once
LP_GEOMETRY_MAGIC, LP_HEADER_MAGIC = 0x616C4467, 0x414C5030
LOOP_CTL_GET_FREE, LOOP_SET_FD, LOOP_CLR_FD, LOOP_SET_STATUS64 = 0x4C82, 0x4C00, 0x4C01, 0x4C04
LO_FLAGS_READ_ONLY = 1


def superExtents(path, names, slot):
	"""(name, [(byte offset, size)]) of the first of names inside Android's super, or None.

	liblp metadata: slot is the metadata slot, 0 for Android slot _a, 1 for _b. After an
	A/B update a logical partition is often split into several extents; each must be a
	linear piece of super itself.
	"""
	with open(path, "rb") as source:
		source.seek(4096)
		geometry = source.read(4096)
		magic, = unpack("<I", geometry[:4])
		if magic != LP_GEOMETRY_MAGIC:
			return None
		metadataMax, slots = unpack("<II", geometry[40:48])
		source.seek(4096 + 4096 * 2 + metadataMax * min(slot, max(slots - 1, 0)))
		header = source.read(metadataMax)
	magic, _, _, headerSize = unpack("<IHHI", header[:12])
	if magic != LP_HEADER_MAGIC:
		return None
	tables = [unpack("<III", header[80 + 12 * i:92 + 12 * i]) for i in range(2)]
	body = header[headerSize:]
	(pOffset, pCount, pSize), (eOffset, eCount, eSize) = tables
	# (sectors, target type, target data, target source): type 0 is linear, source 0 is super
	extents = [unpack("<QIQI", body[eOffset + i * eSize:eOffset + i * eSize + 24]) for i in range(eCount)]
	found = {}
	for i in range(pCount):
		entry = body[pOffset + i * pSize:pOffset + (i + 1) * pSize]
		name = entry[:36].split(b"\0")[0].decode(errors="replace")
		if name not in names:
			continue
		_, first, count, _ = unpack("<IIII", entry[36:52])
		own = extents[first:first + count]
		if own and all(kind == 0 and index == 0 for _, kind, _, index in own):
			found[name] = [(data * 512, size * 512) for size, _, data, _ in own]
		else:
			log(f"super: {name} has {len(own)} extents, not supported")
	for name in names:
		if name in found:
			return name, found[name]
	return None


def memAvailable():
	for line in textFile("/proc/meminfo").splitlines():
		if line.startswith("MemAvailable:"):
			return int(line.split()[1]) * 1024
	return 0


class ReadOnlyLoop:
	"""A read-only loop device over pieces [(offset, size)] of a (read-only) block device.

	One piece: the loop device shows it in place. Several (a logical partition that an
	A/B update split): they are joined in a file in RAM first; the eMMC is only read.
	"""

	def __init__(self, path, extents):
		self.path, self.extents = path, extents
		self.offset, self.size = extents[0]
		self.node = self.loop = self.source = self.copy = None

	def joinPieces(self):
		total = sum(size for _, size in self.extents)
		if total > memAvailable() // 2:
			raise OSError(f"{len(self.extents)} pieces of {total >> 20} MiB do not fit in RAM")
		self.copy = join(RUN, "pieces.img")
		makedirs(RUN, exist_ok=True)
		with open(self.path, "rb") as reader, open(self.copy, "wb") as writer:
			for offset, size in self.extents:
				reader.seek(offset)
				while size:
					chunk = reader.read(min(size, 1 << 20))
					if not chunk:
						raise OSError(f"{self.path}: short read")
					writer.write(chunk)
					size -= len(chunk)
		self.path, self.offset, self.size = self.copy, 0, total

	def __enter__(self):
		if len(self.extents) > 1:
			try:
				self.joinPieces()
			except OSError:
				self.removeCopy()
				raise
		control = osOpen("/dev/loop-control", O_RDONLY)
		try:
			number = ioctl(control, LOOP_CTL_GET_FREE)
		finally:
			close(control)
		self.node = f"/dev/loop{number}"
		self.source = osOpen(self.path, O_RDONLY)
		self.loop = osOpen(self.node, O_RDONLY)
		ioctl(self.loop, LOOP_SET_FD, self.source)
		try:
			ioctl(self.loop, LOOP_SET_STATUS64, pack("<QQQQQIIII64s64s32sQQ", 0, 0, 0, self.offset, self.size,
			                                          0, 0, 0, LO_FLAGS_READ_ONLY, b"", b"", b"", 0, 0))
		except OSError:
			ioctl(self.loop, LOOP_CLR_FD, 0)
			raise
		return self.node

	def __exit__(self, *args):
		if self.loop is not None:
			try:
				ioctl(self.loop, LOOP_CLR_FD, 0)
			except OSError as error:
				log(f"{self.node}: {error}")
			close(self.loop)
		if self.source is not None:
			close(self.source)
		self.removeCopy()

	def removeCopy(self):
		if self.copy and exists(self.copy):
			remove(self.copy)


def activeSlot():
	"""Android's active A/B slot ("_a", "_b") from the vendor U-Boot environment, or ""."""
	try:
		_, _, pairs = readEnv(device(envPartition()))
	except (OSError, ValueError):
		return ""
	slot = dict(pairs).get("active_slot", "")
	return slot if slot in ("_a", "_b") else ""


def vendorSource():
	"""Where Android's vendor file system is: (device, [(offset, size)]) or None."""
	slot = activeSlot()
	names = ["vendor"] + [f"vendor{s}" for s in dict.fromkeys((slot, "_a", "_b")) if s]
	for name in names:
		if exists(device(name)):
			return device(name), [(0, sectors(name) * 512)]
	if exists(device("super")):
		found = superExtents(device("super"), names, 1 if slot == "_b" else 0)
		if found:
			name, extents = found
			log(f"super: {name} in {len(extents)} pieces")
			return device("super"), extents
	return None


def tunerFirmware(path):
	"""The MxL248 firmware inside Android's tuner driver, None when there is none.

	Header of 16 bytes: magic, size of the rest (24 bit), sum of the rest (8 bit).
	"""
	try:
		with open(path, "rb") as source:
			module = source.read()
	except OSError:
		return None
	start = module.find(TUNER_MAGIC)
	while start >= 0:
		end = start + 16 + int.from_bytes(module[start + 8:start + 11], "big")
		firmware = module[start:end]
		if end <= len(module) and len(firmware) > 16 and sum(firmware[16:]) & 0xFF == firmware[11]:
			return firmware
		start = module.find(TUNER_MAGIC, start + 1)
	log(f"tuner: no firmware in {path}")
	return None


def exportVideoTee(bootRoot):
	folder = join(bootRoot, CARD, TEE_FOLDER)
	try:
		_, cid, _, _, _ = emmcDetails()
	except ValueError as error:
		log(error)
		return
	content = f"{cid} {TEE_CONTENT}"
	if textFile(join(folder, "cid.txt")) == content and isfile(join(folder, "video_ucode.bin")):
		return
	source = vendorSource()
	if not source:
		log("video TEE: no Android vendor partition found")
		return
	mountPoint = join(RUN, "vendor")
	with ReadOnlyLoop(*source) as loop:
		kind = blkid(loop, "TYPE")
		if kind not in ("ext4", "erofs"):
			log(f"video TEE: vendor file system {kind or 'unknown'} not supported")
			return
		mount(loop, mountPoint, kind, extra="noload" if kind == "ext4" else "")
		try:
			firmware = join(mountPoint, TEE_FIRMWARE)
			apps = sorted(glob(join(mountPoint, TEE_TA_DIR, "*.ta")))
			if not isfile(firmware) or not apps:
				log("video TEE: Android has no video firmware or no trusted applications")
				return
			if exists(folder):
				rmtree(folder)
			makedirs(folder)
			gpu = join(mountPoint, GPU_FIRMWARE)
			for path in [firmware] + ([gpu] if isfile(gpu) else []) + apps:
				with open(path, "rb") as reader, open(join(folder, basename(path)), "wb") as writer:
					writer.write(reader.read())
			tuner = join(mountPoint, TUNER_MODULE)
			data = tunerFirmware(tuner) if isfile(tuner) else None
			if data:
				with open(join(folder, TUNER_FIRMWARE), "wb") as writer:
					writer.write(data)
				log("tuner: MxL248 firmware from Android")
			writeText(join(folder, "cid.txt"), content + "\n")
			log(f"video TEE: firmware and {len(apps)} trusted applications from {source[0]}")
		finally:
			umount(mountPoint)
	sync()


# ---------------------------------------------------------------- Android model and device tree (read only)
# Which box this is, from the Android in the eMMC (vendor build.prop), whatever device
# tree was chosen: for the boot menu, the recovery, the diagnostics and Enigma2 (support),
# and to point at the matching device tree. Kept in amlx3sd/android.txt, read again when
# the SD card moves to another box (eMMC CID).

ANDROID_INFO = "android.txt"
ANDROID_KEYS = ("manufacturer", "brand", "model", "device")
# Words of the Android manufacturer, brand, model or device name (all of them must be
# there) -> the device tree of that box. First match wins: "spiritpromax" and
# "spiritwhite" (Android devices of the Spirit Pro Max and Spirit White) before "spirit".
KNOWN_BOXES = (("spiritpromax", "sc2_s905x4_octagon_spirit_pro_max"),
               ("spiritwhite", "s4_s905y4_octagon_spirit_white"),
               ("dreambox ultrahd", "s4_s905y4_dreambox_play_ultrahd"),
               ("hs86pro16", "s7_s905y5_hs86_pro_16"),
               ("x88pro s905a", "s7d_s905a_x88_pro_x5m"),
               ("spirit", "sm1_s905x3_octagon_spirit"), ("km1", "sm1_s905x3_mecool_km1"),
               ("bi60r", "sm1_s905x3_beacon_bi60r"),
               ("dreamtv", "g12a_s905x2_dreamtv_mini_ultrahd"),
               ("km9pro", "g12a_s905x2_mecool_km9pro"),
               ("azw gtking", "g12b_s922x_beelink_gt_king_rev_a"))


def readProps(path):
	values = {}
	for line in textFile(path).splitlines():
		key, sep, value = line.partition("=")
		if sep and not key.startswith("#"):
			values[key.strip()] = value.strip()
	return values


def androidProps(source, propFiles):
	"""build.prop of an Android file system (device, [(offset, size)]), mounted read-only: {key: value}."""
	mountPoint = join(RUN, "vendor")
	with ReadOnlyLoop(*source) as loop:
		kind = blkid(loop, "TYPE")
		if kind not in ("ext4", "erofs"):
			log(f"Android model: file system {kind or 'unknown'} of {source[0]} not supported")
			return {}
		mount(loop, mountPoint, kind, extra="noload" if kind == "ext4" else "")
		try:
			for name in propFiles:
				props = readProps(join(mountPoint, name))
				if props:
					return props
		finally:
			umount(mountPoint)
	return {}


def androidModel(bootRoot):
	"""Brand, model and device of the box's Android: {key: value}, {} when unknown."""
	path = join(bootRoot, CARD, ANDROID_INFO)
	_, cid, _, _, _ = emmcDetails()
	saved = readProps(path)
	if saved.get("cid") == cid and any(key in saved for key in ANDROID_KEYS):
		return saved
	sources = []
	source = vendorSource()
	if source:
		sources.append((source, ["build.prop"]))
	if exists(device("system")):
		# Android 6 and 7 (GXL) have no vendor partition, Android 8 no model in it: build.prop
		# of the system partition, at its root or in system/ (system as root).
		sources.append(((device("system"), [(0, sectors("system") * 512)]), ["build.prop", "system/build.prop"]))
	if not sources:
		log("Android model: no vendor partition found")
		return {}
	result = {}
	for source, propFiles in sources:
		props = androidProps(source, propFiles)
		for key in ANDROID_KEYS:
			value = props.get(f"ro.product.vendor.{key}") or props.get(f"ro.product.{key}")
			if value:
				result[key] = value.encode("ascii", "replace").decode("ascii").replace("\n", " ")
		if result:
			break
	result["cid"] = cid
	makedirs(dirname(path), exist_ok=True)
	writeText(path, "".join(f"{key}={value}\n" for key, value in result.items()))
	sync()
	log(f"Android model: {androidName(result) or 'unknown'}")
	return result


def androidName(info):
	model = info.get("model", "")
	brand = info.get("brand") or info.get("manufacturer") or ""
	# Some vendors keep Amlogic's reference brand and name themselves only as manufacturer.
	if brand.lower() == "amlogic" and info.get("manufacturer"):
		brand = info["manufacturer"]
	name = model if not brand or model.lower().startswith(brand.lower()) else f"{brand} {model}"
	if info.get("device") and info["device"].lower() not in name.lower():
		name += f" ({info['device']})"
	return name.strip()


def deviceTree():
	"""Model and CoreELEC id of the running device tree (dtb.img)."""
	return board(), textFile("/proc/device-tree/coreelec-dt-id").rstrip("\0")


def matchingDeviceTree(info, bootRoot):
	"""File in device_trees/ for the box Android names, when dtb.img is another one."""
	words = set(re.split(r"[^a-z0-9]+", " ".join(info.get(key, "") for key in ANDROID_KEYS).lower()))
	for needed, name in KNOWN_BOXES:
		if set(needed.split()) <= words:
			if deviceTree()[1] == name or not isfile(join(bootRoot, "device_trees", name + ".dtb")):
				return None
			return name + ".dtb"
	return None


def useDeviceTree(bootRoot, name):
	"""Copy device_trees/<name> to dtb.img on the SD boot partition; the old one stays as dtb.img.old."""
	target = join(bootRoot, "dtb.img")
	with open(join(bootRoot, "device_trees", name), "rb") as source:
		data = source.read()
	if isfile(target):
		with open(target, "rb") as old, open(target + ".old", "wb") as backup:
			backup.write(old.read())
	with open(target + ".tmp", "wb") as new:
		new.write(data)
		new.flush()
		fsync(new.fileno())
	rename(target + ".tmp", target)
	sync()


def systemInfo(android=None):
	lines = [board(), f"Linux {uname().release}"]
	model, treeId = deviceTree()
	lines[0] = f"Device tree: {model}" + (f" ({treeId})" if treeId else "")
	if android:
		lines.insert(0, f"Android: {androidName(android) or 'unknown'}")
	lines.insert(0, f"Image: {RECEIVER} ({MACHINE})")
	memory = next((x for x in textFile("/proc/meminfo").splitlines() if x.startswith("MemTotal:")), "")
	if memory:
		lines.append(f"RAM: {int(memory.split()[1]) // 1024} MiB")
	try:
		disk, cid, _, sizes, parts = emmcDetails()
		lines.append(f"eMMC {disk}: {sizes['user'] / 1e9:.2f} GB, read-only, {len(parts)} Android partitions")
	except ValueError as error:
		lines.append(str(error))
	for name in sorted(listdir("/sys/class/net")):
		if exists(join("/sys/class/net", name, "device")):  # real network cards only
			lines.append(f"{name}: {netStatus(name)}")
	return "\n".join(lines)


def netStatus(name):
	result = run(["ip", "-4", "addr", "show", "dev", name], capture_output=True, text=True, errors="replace")
	addresses = [words[1].split("/")[0] for words in (line.split() for line in result.stdout.splitlines())
	             if len(words) > 1 and words[0] == "inet"]
	if addresses:
		return ", ".join(addresses)
	base = join("/sys/class/net", name)
	if textFile(join(base, "operstate")).strip() == "down" or textFile(join(base, "carrier")).strip() == "0":
		return "no link (cable?)"
	return "no address yet (DHCP)"


# ---------------------------------------------------------------- U-Boot environment (permanent SD boot)
# The only write to the eMMC: the vendor U-Boot environment in partition "env", on
# the user's request, after an eMMC backup and with a copy of the old environment.

ENV_SIZES = (0x10000, 0x8000, 0x20000, 0x4000, 0x40000, 0x2000)
SDBOOT_VAR, SDBOOT_SAVED = "amlx3sd_sdboot", "amlx3sd_bootcmd"
# @ADDR@: the address the vendor recovery itself loads aml_autoscript to (vendorAutoscript).
SDBOOT_LOAD = ("if mmcinfo; then if fatload mmc 0 @ADDR@ amlx3sd/amlx3sd-boot; then "
               "if fatload mmc 0 @ADDR@ aml_autoscript; then autoscr @ADDR@; fi;@SDRECOVERY@ fi; fi")
# Then USB: the first partition of USB devices 0-3 (aml_autoscript also starts from USB).
# Every step that fails falls through to the next and finally to the vendor bootcmd.
# The vendor env of some boxes names cfgload scripts too (Octagon Spirit), but its U-Boot
# has no "source" command: they never run. Only autoscr, as in the update mode, is used.
USBBOOT_LOAD = ("if @USBSTART@; then for amlx3_d in 0 1 2 3; do "
                "if fatload usb ${amlx3_d}:1 @ADDR@ amlx3sd/amlx3sd-boot; then "
                "if fatload usb ${amlx3_d}:1 @ADDR@ aml_autoscript; then autoscr @ADDR@; fi;@USBRECOVERY@ fi; done; fi")
# Some U-Boots load aml_autoscript but do not run it (S905Y5, U-Boot 2023); they start recovery.img
# instead. autoscr does not return where it works, so after it the vendor's own
# variable is run: it loads recovery.img and dtb.img exactly as "reboot update" does.
RECOVERY_VARS = (("@SDRECOVERY@", "recovery_from_sdcard", "mmc"), ("@USBRECOVERY@", "recovery_from_udisk", "usb"))
# A plain reboot (Android's own, or "Android" in the boot menu) is reboot_mode
# "normal" and stays in Android. Power on, wake-up and "reboot update" use the SD/USB.
SDBOOT_SCRIPT = 'if test "${reboot_mode}" != "normal"; then ' + SDBOOT_LOAD + "; fi"
SDUSBBOOT_SCRIPT = 'if test "${reboot_mode}" != "normal"; then ' + SDBOOT_LOAD + "; " + USBBOOT_LOAD + "; fi"
# X3 (SM1, U-Boot 2015): fatload mmc 0 ${loadaddr} aml_autoscript.
# X4 (SC2, U-Boot 2019): recovery_from_sdcard/udisk set fatload_dev to mmc/usb and run
# recovery_from_fat_dev: setenv loadaddr ${loadaddr_kernel}; fatload ${fatload_dev} 0 ${loadaddr} aml_autoscript.
AUTOSCRIPT_LOAD = re.compile(r"fatload (mmc|usb|\$\{fatload_dev\}) 0 \$\{(\w+)\} aml_autoscript")


def vendorAutoscript(pairs):
	"""(address, SD, USB): where and from which media the vendor recovery loads aml_autoscript.

	The address is the variable the vendor uses at that point, following a "setenv loadaddr ${...}"
	before it in the same variable; None if the environment shows no aml_autoscript load."""
	values = dict(pairs)
	address, media = None, set()
	for value in values.values():
		for match in AUTOSCRIPT_LOAD.finditer(value):
			medium, name = match.groups()
			moved = re.findall(r"setenv " + name + r" \$\{(\w+)\}", value[:match.start()])
			name = moved[-1] if moved else name
			if not values.get(name):
				continue
			address = address or "${" + name + "}"
			if medium == "${fatload_dev}":
				media.update(m for m in ("mmc", "usb") if any(f"setenv fatload_dev {m}" in v for v in values.values()))
			else:
				media.add(medium)
	return address, "mmc" in media, "usb" in media


def vendorRecovery(pairs, name, medium):
	"""True if the vendor variable starts recovery.img from this medium, itself or through recovery_from_fat_dev."""
	values = dict(pairs)
	value = values.get(name, "")
	if f"setenv fatload_dev {medium}" in value and "run recovery_from_fat_dev" in value:
		value = values.get("recovery_from_fat_dev", "").replace("${fatload_dev}", medium)
	return f"fatload {medium} 0 " in value and " recovery.img" in value and "bootm " in value


def bootScript(pairs, usb):
	"""SDBOOT_SCRIPT or SDUSBBOOT_SCRIPT with the vendor's address and its spelling of "usb start"."""
	address = vendorAutoscript(pairs)[0] or "${loadaddr}"
	usbStart = "usb start 0" if any("usb start 0" in value for _, value in pairs) else "usb start"
	script = SDUSBBOOT_SCRIPT if usb else SDBOOT_SCRIPT
	for mark, name, medium in RECOVERY_VARS:
		script = script.replace(mark, f" run {name};" if vendorRecovery(pairs, name, medium) else "")
	return script.replace("@USBSTART@", usbStart).replace("@ADDR@", address)


def usbBootCheck(pairs):
	"""What USBBOOT_LOAD needs beyond SDBOOT_LOAD; [] if the vendor environment shows it."""
	values = dict(pairs)
	used = lambda word: any(word in value for value in values.values())
	missing = [] if used("usb start") else ["usb start"]
	if not vendorAutoscript(pairs)[2]:
		missing.append("fatload usb ... aml_autoscript")
	return missing


def envPartition():
	_, _, _, _, parts = emmcDetails()
	for part in parts:
		if part["name"] == "env":
			return part["name"]
	raise ValueError("The eMMC has no env partition: permanent SD boot is not available on this box.")


def parseEnv(data):
	pairs = []
	for entry in data.split(b"\0\0", 1)[0].split(b"\0"):
		if b"=" in entry:
			key, value = entry.split(b"=", 1)
			pairs.append((key.decode("latin-1"), value.decode("latin-1")))
	return pairs


def readEnv(path):
	"""(size, raw bytes, [(name, value)]) of a single (not redundant) U-Boot environment."""
	with open(path, "rb") as source:
		raw = source.read(max(ENV_SIZES))
	if len(raw) >= 4:
		stored = unpack("<I", raw[:4])[0]
		for size in ENV_SIZES:
			if size <= len(raw) and crc32(raw[4:size]) & 0xffffffff == stored:
				return size, raw[:size], parseEnv(raw[4:size])
	raise ValueError("The U-Boot environment of this box has an unknown format: permanent SD boot is not available.")


def envBlob(size, pairs):
	body = b"".join(f"{key}={value}".encode("latin-1") + b"\0" for key, value in pairs) + b"\0"
	if len(body) > size - 4:
		raise ValueError("The U-Boot environment is full.")
	body += b"\0" * (size - 4 - len(body))
	return pack("<I", crc32(body) & 0xffffffff) + body


def sdBootCheck(pairs):
	"""What SDBOOT_SCRIPT needs, proven by the vendor environment itself; [] if all is there.

	U-Boot commands cannot be tested from Linux. A vendor variable that uses a command
	shows that this U-Boot has it, so every box model is checked on its own."""
	values = dict(pairs)
	used = lambda word: any(word in value for value in values.values())
	missing = []
	if not values.get("bootcmd"):
		missing.append("bootcmd")
	if not used("get_rebootmode"):
		missing.append("get_rebootmode (sets reboot_mode before bootcmd)")
	for command in ("mmcinfo", "autoscr"):
		if not used(command):
			missing.append(command)
	address, sd, _ = vendorAutoscript(pairs)
	if not address or not sd:
		missing.append("fatload mmc 0 (or fatload_dev mmc) ... aml_autoscript with a set load address (SD card = mmc 0)")
	return missing


def sdBootPairs(pairs, enable, script):
	values = dict(pairs)
	if enable:
		if SDBOOT_VAR in values:
			return pairs
		if not values.get("bootcmd"):
			raise ValueError("The U-Boot environment has no bootcmd: permanent SD boot is not available.")
		result = [(k, f"run {SDBOOT_VAR}; {v}" if k == "bootcmd" else v) for k, v in pairs]
		return result + [(SDBOOT_SAVED, values["bootcmd"]), (SDBOOT_VAR, script)]
	if SDBOOT_VAR not in values:
		return pairs
	original = values.get(SDBOOT_SAVED)
	if not original:
		raise ValueError(f"{SDBOOT_SAVED} is missing: restore the saved environment copy instead.")
	return [(k, original if k == "bootcmd" else v) for k, v in pairs if k not in (SDBOOT_VAR, SDBOOT_SAVED)]


def exportEnv(folder, raw, pairs, note=""):
	"""Copy of the vendor environment (bin + txt) on the SD boot partition, for support of new box models."""
	makedirs(folder, exist_ok=True)
	stamp = datetime.now(timezone.utc).strftime("%Y%m%d-%H%M%S")
	for name in (f"uboot-env-{stamp}.bin", "uboot-env-original.bin"):
		if name.endswith("original.bin") and isfile(join(folder, name)):
			continue
		with open(join(folder, name), "wb") as target:
			target.write(raw)
	text = "".join(f"{k}={v}\n" for k, v in pairs)
	if note:
		text = "".join(f"# {line}\n" for line in note.splitlines()) + text
	writeText(join(folder, f"uboot-env-{stamp}.txt"), text)
	sync()
	return f"uboot-env-{stamp}.txt"


def setReadOnly(names, readOnly):
	for name in names:
		fd = osOpen(device(name), O_RDONLY)
		try:
			ioctl(fd, BLKROSET, pack("i", 1 if readOnly else 0))
		finally:
			close(fd)


def writeEnv(part, blob):
	"""Writes the environment, then sets the whole eMMC read-only again and checks the result."""
	disk = emmcDisk()
	try:
		setReadOnly([disk, part], False)
		with open(device(part), "r+b") as target:
			target.write(blob)
			target.flush()
			fsync(target.fileno())
	finally:
		protectEmmc()
	with open(device(part), "rb") as source:
		try:
			ioctl(source.fileno(), BLKFLSBUF)  # drop the page cache: compare with the eMMC itself
		except OSError as error:
			log(f"BLKFLSBUF: {error}")
		if source.read(len(blob)) != blob:
			raise OSError("The U-Boot environment does not read back as written. Restore the saved copy.")


def findEmmcBackup(layout, cid):
	"""Label of an amlx3sd backup of this eMMC (same CID) on the SD backup partition or USB, or None."""
	for name in removableTargets(layout):
		try:
			with Mounted(device(name), join(RUN, "target"), blkid(device(name), "TYPE")) as medium:
				for meta in sorted(glob(join(medium, BACKUP_FOLDER, "*", "backup.json"))):
					with open(meta) as source:
						if load(source).get("cid") == cid:
							return f"{targetLabel(layout, name)}: {basename(dirname(meta))}"
		except (OSError, ValueError) as error:
			log(f"backup search {name}: {error}")
	return None


# ---------------------------------------------------------------- remote control

def rcDevice(wait=10):
	"""The rc device that init.sh prepared (all protocols, no keymap), e.g. 'rc0'."""
	end = monotonic() + wait
	while monotonic() < end:
		name = textFile(join(RUN, "ir-ready")).strip()
		if name:
			return name
		sleep(0.2)
	raise OSError("No infrared receiver found (meson-ir).")


def lircDevice(rc):
	for path in sorted(glob(f"/sys/class/rc/{rc}/lirc*")):
		return join("/dev", basename(path))
	raise OSError(f"{rc} has no LIRC device.")


def loadKeymap(rc, path=None):
	"""Load a keymap into the kernel, or clear it and decode every protocol."""
	if path and isfile(path):
		command = ["ir-keytable", "-s", rc, "-c", "-w", path]
	else:
		command = ["ir-keytable", "-s", rc, "-c", "-p", "all"]
	result = run(command, capture_output=True, text=True)
	if result.returncode:
		log(" ".join(command), result.stdout, result.stderr)
	elif path and isfile(path):
		setWakeKey(path)
	return result.returncode == 0


# Standby firmware (BL30): after power off it wakes the box with the power key of the
# original remote, built into the bootloader, and with one more key that Linux sends
# (amlx3sd-ir-wakeup), until the power is cut. amlx3sd-ir-keymap does the same in E2.
WAKE_KEY = "/sys/devices/platform/bl30_manager/ir_power_key"


def necFrame(scan, variant):
	"""32-bit frame of the IR decoder for a NEC scancode, as the firmware compares it:
	address, its inverse or a second address byte (NECX), command, inverse command."""
	if variant == "nec":
		address, second = scan >> 8 & 0xff, ~scan >> 8 & 0xff
	elif variant == "necx":
		address, second = scan >> 16 & 0xff, scan >> 8 & 0xff
	else:
		return None
	command = scan & 0xff
	return (~command & 0xff) << 24 | command << 16 | second << 8 | address


def powerKeyFrame(path):
	"""Frame of KEY_POWER in an ir-keytable TOML keymap, None without a NEC power key."""
	protocol = variant = None
	for line in textFile(path).splitlines():
		line = line.strip()
		if line == "[[protocols]]":
			protocol = variant = None
		elif match := re.match(r'(protocol|variant)\s*=\s*"([^"]*)"', line):
			if match[1] == "protocol":
				protocol = match[2]
			else:
				variant = match[2]
		elif (match := re.match(r'0x([0-9a-fA-F]+)\s*=\s*"KEY_POWER"', line)) and protocol == "nec":
			return necFrame(int(match[1], 16), variant or "nec")
	return None


def setWakeKey(path):
	frame = powerKeyFrame(path)
	if frame is None:
		return
	if not exists(WAKE_KEY):
		run(["modprobe", "amlx3sd_ir_wakeup"], capture_output=True)
	try:
		with open(WAKE_KEY, "w") as key:
			key.write(f"{frame:08x}\n")
	except OSError as error:
		log("IR power key for the standby firmware:", error)


def keymapScans(path):
	"""Scancodes of an ir-keytable TOML keymap."""
	return {int(x, 16) for x in re.findall(r"^\s*0x([0-9a-fA-F]+)\s*=", textFile(path), re.M)}


def keymapText(learned):
	"""learned: {scancode: (key, rc_proto)} -> ir-keytable TOML, one table per protocol."""
	groups = {}
	for scan, (key, proto) in learned.items():
		groups.setdefault(RC_PROTOCOLS.get(proto, ("nec", None)), []).append((scan, key))
	lines = ["# Taught on the box: Recovery > Teach the remote control.", ""]
	for (protocol, variant), keys in sorted(groups.items(), key=lambda x: (x[0][0], x[0][1] or "")):
		lines += ["[[protocols]]", f'name = "{CARD}-user"', f'protocol = "{protocol}"']
		if variant:
			lines.append(f'variant = "{variant}"')
		lines += ["", "[protocols.scancodes]"]
		lines += [f'0x{scan:x} = "{key}"' for scan, key in sorted(keys)]
		lines.append("")
	return "\n".join(lines)


class LircReader:
	"""Key presses (scancode mode) and raw IR bursts (mode2) of one LIRC device.
	A burst without a decoded scancode means: signal received, but not recognized."""

	def __init__(self, path, tick):
		self.tick, self.raw = tick, None
		self.scan = osOpen(path, O_RDONLY | O_NONBLOCK)
		try:
			ioctl(self.scan, LIRC_SET_REC_MODE, pack("I", LIRC_MODE_SCANCODE))
		except OSError:
			close(self.scan)
			raise
		try:
			self.raw = osOpen(path, O_RDONLY | O_NONBLOCK)
			ioctl(self.raw, LIRC_SET_REC_MODE, pack("I", LIRC_MODE_MODE2))
		except OSError as error:
			log(f"LIRC mode2 not available: {error}")
			if self.raw is not None:
				close(self.raw)
			self.raw = None
		self.events, self.burst, self.decoded = [], [], False

	def close(self):
		for fd in (self.scan, self.raw):
			if fd is not None:
				close(fd)

	def next(self, seconds):
		"""('key', scancode, rc_proto), ('lost', raw samples) or None after `seconds`.
		Repeat codes are no key press. Every decoded event is kept in self.events."""
		end = monotonic() + seconds
		while True:
			self.tick()
			left = end - monotonic()
			if left <= 0:
				return None
			fds = [self.scan] if self.raw is None else [self.scan, self.raw]
			ready, _, _ = select(fds, [], [], min(0.1, left))
			result = None
			if self.scan in ready:
				data = read(self.scan, LIRC_SCANCODE.size * 16)
				for offset in range(0, len(data) - LIRC_SCANCODE.size + 1, LIRC_SCANCODE.size):
					_, flags, proto, _, scan = LIRC_SCANCODE.unpack_from(data, offset)
					self.events.append((monotonic(), scan, proto, flags))
					self.decoded = True
					if result is None and not flags & LIRC_SCANCODE_FLAG_REPEAT:
						result = ("key", scan, proto)
			if self.raw is not None and self.raw in ready:
				data = read(self.raw, 4 * 512)
				for (sample,) in iter_unpack("I", data[:len(data) // 4 * 4]):
					kind, value = sample & LIRC_MODE2_MASK, sample & LIRC_VALUE_MASK
					if kind == LIRC_MODE2_TIMEOUT:
						if len(self.burst) >= RAW_MIN_SAMPLES and not self.decoded and result is None:
							result = ("lost", self.burst)
						self.burst, self.decoded = [], False
					elif kind == LIRC_MODE2_PULSE:
						self.burst.append(f"+{value}")
					elif kind == LIRC_MODE2_SPACE:
						self.burst.append(f"-{value}")
			if result:
				return result


def protocolName(proto):
	protocol, variant = RC_PROTOCOLS.get(proto, (f"protocol {proto}", None))
	return variant or protocol


def writeDiagnostics(path, bootLog=None):
	"""Kernel log, interrupts, CPU idle states and IR devices, for remote control and boot problems.
	bootLog: kernel log of the last slot start (init.sh), if the data partition is mounted."""
	parts = [("cmdline", textFile("/proc/cmdline")), ("kernel", uname().release), ("board", board()),
	         ("device tree", " ".join(deviceTree())), ("android", textFile(join(dirname(path), ANDROID_INFO))),
	         ("menu.log", textFile(join(RUN, "menu.log"))[-200000:]), ("partitions", textFile("/proc/partitions")),
	         ("mounts", textFile("/proc/mounts"))]
	for title, command in (("dmesg", ["dmesg"]), ("lsmod", ["cat", "/proc/modules"]), ("interrupts", ["cat", "/proc/interrupts"])):
		result = run(command, capture_output=True, text=True, errors="replace")
		parts.append((title, result.stdout[-200000:]))
	idle = []
	for state in sorted(glob("/sys/devices/system/cpu/cpu*/cpuidle/state*")):
		idle.append(f"{state.split('/')[5]} {basename(state)} {textFile(join(state, 'name'))} latency={textFile(join(state, 'latency'))} "
		            f"disable={textFile(join(state, 'disable'))} usage={textFile(join(state, 'usage'))}")
	parts.append(("cpuidle", "\n".join(idle)))
	for title, command in (("ip addr", ["ip", "addr"]), ("ip route", ["ip", "route"]),
	                       ("network.log", ["cat", "/run/amlx3sd/network.log"]), ("udhcpc.log", ["cat", "/run/amlx3sd/udhcpc.log"])):
		result = run(command, capture_output=True, text=True, errors="replace")
		parts.append((title, result.stdout + result.stderr))
	# Kernel log of the previous start (ramoops), e.g. a slot that crashed and fell back to Android.
	if not glob("/sys/fs/pstore/*"):
		run(["mount", "-t", "pstore", "pstore", "/sys/fs/pstore"], capture_output=True)
	for record in sorted(glob("/sys/fs/pstore/*")):
		parts.append((f"pstore {basename(record)}", textFile(record)[-300000:]))
	if bootLog and isfile(bootLog):
		parts.append(("last slot start", textFile(bootLog)[-300000:]))
	rc = []
	for rcPath in sorted(glob("/sys/class/rc/rc*")):
		rc.append(f"{basename(rcPath)} {realpath(join(rcPath, 'device'))} protocols: {textFile(join(rcPath, 'protocols'))}")
	parts.append(("rc", "\n".join(rc)))
	# Vendor U-Boot environment (read only), for permanent SD boot on new box models.
	try:
		_, _, pairs = readEnv(device(envPartition()))
		missing = sdBootCheck(pairs)
		parts.append(("u-boot env", f"permanent SD boot check: {', '.join(missing) or 'ok'}; "
		              f"USB: {', '.join(usbBootCheck(pairs)) or 'ok'}\n" + "".join(f"{k}={v}\n" for k, v in pairs)))
	except (OSError, ValueError) as error:
		parts.append(("u-boot env", f"not readable: {error}"))
	makedirs(dirname(path), exist_ok=True)
	with open(path, "w", encoding="utf-8", errors="replace") as target:
		for title, text in parts:
			target.write(f"===== {title}\n{text.rstrip()}\n\n")


# ---------------------------------------------------------------- the application

class App:
	HOME = (
		"Start Enigma2, Android or this recovery.",
		"Copy the internal eMMC to the SD backup partition or a USB drive. The eMMC is only read.",
		"Check a backup against its checksums.",
		"Choose the default slot and the boot menu timeout. Start from the SD card permanently.",
		f"Download the current image or install an {MACHINE} flash ZIP into slot 1 to 4 of this SD card.",
		"Create a FAT32 backup partition in the free space of this SD card.",
		"Teach the remote control. Board, kernel, eMMC and network. Export the Android device tree.",
		"Restart from SD, start Android or power off.",
	)
	HOME_NO_ANDROID = {0: "Start Enigma2 or this recovery.", 7: "Restart or power off."}

	def __init__(self):
		makedirs(RUN, exist_ok=True)
		self.layout = Layout()
		if ownEmmcBoard():
			self.HOME = [*self.HOME[:5], "Set up the eMMC with this system, add or remove Ubuntu, create a backup partition.", *self.HOME[6:]]
		if scriptBoard():
			self.HOME = [*self.HOME[:5], "Add or remove LibreELEC and Ubuntu, create a backup partition.", *self.HOME[6:]]
		if withoutAndroid():
			self.HOME = [self.HOME_NO_ANDROID.get(x, text) for x, text in enumerate(self.HOME)]
		self.bootRoot = join(RUN, "boot")
		self.dataRoot = join(RUN, "data")
		mount(device(self.layout.boot), self.bootRoot, "vfat", writable=True, extra="noexec,umask=022")
		loadSlots(self.bootRoot)
		clearNextSystem(self.layout, self.bootRoot)
		self.startup = Startup(self.bootRoot)
		self.uuid = blkid(device(self.layout.data), "UUID") if self.layout.data else ""
		self.screen = None
		self.android = None
		self.problems = []
		self.restart = False  # recovery.img was renewed: start again with the new kernel

	def androidInfo(self):
		if self.android is None:
			try:
				self.android = androidModel(self.bootRoot)
			except (OSError, ValueError, CalledProcessError) as error:
				log(f"Android model: {error}")
				self.android = {}
		return self.android

	def deviceTreeHint(self):
		name = matchingDeviceTree(self.androidInfo(), self.bootRoot)
		if not name:
			return ""
		model, treeId = deviceTree()
		return (f"{androidName(self.android)} detected, but dtb.img is {treeId or model}. "
		        f"Recovery > System information > Use {name}")

	# -- boot menu

	def attempt(self, what, operation, *args):
		"""Run one step of prepare(). If it fails, keep the reason and go on."""
		try:
			operation(*args)
			return True
		except (OSError, ValueError, TypeError, CalledProcessError) as error:
			log(f"{what}: {error}\n{format_exc()}")
			self.problems.append(f"{what}: {error}")
			return False

	def mountData(self):
		if not self.layout.data:
			raise OSError("partition 3 (slots) not found")
		try:
			mount(device(self.layout.data), self.dataRoot, "ext4")
		except CalledProcessError as error:
			# E.g. after a power cut while Android had the stick mounted: repair once.
			log(f"slot partition: {error}, checking it")
			run(["e2fsck", "-fy", device(self.layout.data)], check=False)
			mount(device(self.layout.data), self.dataRoot, "ext4")

	def refreshKernel(self):
		self.restart = refreshRecoveryImage(device(self.layout.kernel), self.bootRoot)

	def prepare(self):
		if self.layout.kernel:
			self.attempt(f"Renewing {RECOVERY_IMAGE}", self.refreshKernel)
			if self.restart:
				return False
		self.attempt("Growing the slot partition", growDataPartition, self.layout, self.bootRoot)
		if self.layout.kernel:
			self.attempt("Start records", self.startup.fixKernelDevice, device(self.layout.kernel), self.uuid)
		mounted = self.attempt("Opening the slot partition", self.mountData)
		self.androidInfo()  # amlx3sd/android.txt for Enigma2
		return mounted

	def showProblems(self):
		"""Name the steps of prepare() that failed, on the screen and for support on the card."""
		if not self.problems:
			return
		path = join(self.bootRoot, CARD, "diag-error.txt")
		try:
			writeDiagnostics(path)
			sync()
		except OSError as error:
			log(f"diagnostics: {error}")
		self.openScreen()
		self.screen.notice("Start problem", "\n".join(self.problems) + f"\nDetails for support: {CARD}/{basename(path)} on the boot partition.", seconds=30)
		self.problems = []

	def entries(self):
		result = []
		for slot in SLOTS:
			info = slotInfo(self.dataRoot, slot)
			if info:
				result.append((slot, f"Slot {slot}:  {info}"))
		result += [(x, SYSTEMS[x]) for x in otherSystems(self.bootRoot, self.dataRoot)]
		if not withoutAndroid():
			result.append(("android", "Android (internal eMMC)"))
		result.append(("recovery", "Recovery"))
		result.append(("learn", "Teach the remote control"))
		return result

	def keymapPath(self):
		return join(self.bootRoot, CARD, KEYMAP)

	def localClock(self):
		"""Time zone and (if the clock is behind) the saved time of an Enigma2 slot."""
		default = self.startup.default()
		for slot in ([default] if default in SLOTS else []) + list(SLOTS):
			root = join(self.dataRoot, f"linuxrootfs{slot}")
			zone = slotTimezone(root)
			if zone is None:
				continue
			environ["TZ"] = zone
			tzset()
			try:
				saved = datetime.strptime(textFile(join(root, "etc/fake-hwclock.data")).strip(), "%Y-%m-%d %H:%M:%S")
			except (OSError, ValueError):
				return
			saved = saved.replace(tzinfo=timezone.utc)
			if saved.timestamp() > time():  # never turn the clock back
				run(["date", "-u", "-s", saved.strftime("%Y-%m-%d %H:%M:%S")], check=False, capture_output=True)
			return

	def openScreen(self):
		if self.screen:
			return
		try:
			self.localClock()
		except OSError as error:
			log(f"clock: {error}")
		self.screen = Screen()
		try:
			self.screen.useKeymap(isfile(self.keymapPath()) and loadKeymap(rcDevice(), self.keymapPath()), self.keymapPath())
		except OSError as error:
			log(error)

	def bootMenu(self):
		once = self.startup.consumeOnce()
		default = once or self.startup.default()
		entries = self.entries()
		codes = [x[0] for x in entries]
		if default not in codes:
			default = codes[0]
		settings = self.startup.settings()
		try:
			timeout = max(0, int(settings.get("timeout", "5")))
		except ValueError:
			timeout = 5
		if once == "recovery":
			return "recovery"
		if timeout == 0 and not once:
			return default
		self.openScreen()
		try:
			writeDiagnostics(join(self.bootRoot, CARD, "diag-initramfs.txt"), join(self.dataRoot, BOOT_LOG))
		except OSError as error:
			log(f"diagnostics: {error}")
		index = codes.index(default)
		labels = [x[1] for x in entries]
		# Without a taught remote control the first key of any remote control selects teaching
		# it: one key is enough, more keys select the other entries.
		teachFirst = not self.screen.keymap
		if teachFirst and timeout and not once:
			timeout = max(timeout, UNTAUGHT_WAIT)
		hint = "" if self.screen.keymap else (UNTAUGHT_HINT[1:] + " Each further key selects the next entry, "
		                                      "the selection starts 3 s later.")
		treeHint = self.deviceTreeHint()
		if treeHint:
			hint = treeHint + ("\n" + hint if hint else "")
		self.screen.section = 0
		deadline = monotonic() + timeout if timeout else None
		while True:
			left = None if deadline is None else max(0, int(deadline - monotonic() + 0.99))
			body = (f"Starting in {left} s" if left is not None else "Choose a system") + ("\n" + hint if hint else "")
			self.screen.draw("Boot menu", labels, body, index, BOOT_KEYS)
			if left == 0:
				return codes[index]
			key = self.screen.key(timeout=1 if deadline else None)
			if key is None:
				continue
			if key == "any":
				index = codes.index("learn") if teachFirst else (index + 1) % len(codes)
				teachFirst = False
				deadline = monotonic() + 3
			elif key == "up":
				index = (index - 1) % len(codes)
				deadline = None
			elif key == "down":
				index = (index + 1) % len(codes)
				deadline = None
			elif key == "ok":
				return codes[index]
			elif key in ("back", "left"):
				return "menu"  # to the section list on the left

	def bootSlot(self, slot):
		try:
			exportVideoTee(self.bootRoot)
		except (OSError, ValueError, CalledProcessError) as error:
			log(f"video TEE: {error}")
		record = self.startup.read(f"STARTUP_{slot}")
		writeText(join(self.bootRoot, "cmdline.txt"), record + "\n")
		umount(self.dataRoot)
		sync()
		umount(self.bootRoot)
		with open(join(RUN, "boot.env"), "w") as target:
			target.write(f"SLOT=linuxrootfs{slot}\nDATA={device(self.layout.data)}\nBOOT={device(self.layout.boot)}\n"
			             f"KERNEL={device(self.layout.kernel)}\n")
		return 0

	# -- recovery

	def recovery(self, section=1):
		self.openScreen()
		run(["/sbin/amlx3sd-network", "start"], check=False)
		while True:
			self.screen.section = section
			untaught = not self.screen.keymap
			self.screen.ui.amlHome(section, (self.HOME[section] + (UNTAUGHT_HINT if untaught else "")).encode())
			key = self.screen.key()
			if key == "any" and untaught:
				# An unknown remote control has no OK here, it could only leaf through the list.
				try:
					self.learnRemote()
				except OSError as error:
					log(error)
					self.screen.notice("Remote control", str(error))
			elif key == "up":
				section = (section - 1) % len(self.HOME)
			elif key in ("down", "any"):
				section = (section + 1) % len(self.HOME)
			elif key in ("ok", "right"):
				try:
					result = self.operation(section)
				except (OSError, ValueError, KeyError, EOFError, BadZipFile, CalledProcessError, Stop) as error:
					log(error)
					self.screen.message("Operation stopped", str(error))
					continue
				if result is not None:
					return result

	def chooseTarget(self, title):
		names = removableTargets(self.layout)
		if not names:
			raise ValueError("Create the SD backup partition (SD storage) or connect a USB drive with FAT32, exFAT or ext4.")
		index = self.screen.menu(title, [targetLabel(self.layout, x) for x in names])
		return None if index is None else names[index]

	def operation(self, section):
		screen = self.screen
		if section == 0:
			entries = [x for x in self.entries() if x[0] != "learn"]
			index = screen.menu("Start", [x[1] for x in entries])
			if index is None:
				return None
			return entries[index][0]
		if section == 1:
			mode = screen.menu("Back up eMMC", ["Back", "Android system (without user data)", "Complete eMMC (needs eMMC size)"],
			                   "The eMMC is read-only for this system. Backups are gzip files split into 1 GiB parts.")
			if not mode:
				return None
			full = mode == 2
			name = self.chooseTarget("Choose backup storage")
			if not name:
				return None
			disk, cid, parts, items = backupPlan(full)
			total = sum(x[2] for x in items)
			kind = blkid(device(name), "TYPE")
			with Mounted(device(name), join(RUN, "target"), kind, writable=True, extra="noexec") as medium:
				free = disk_usage(medium).free
				if not screen.confirm("Start backup?", f"{targetLabel(self.layout, name)}\n{total / 1e9:.2f} GB to read, {free / 1e9:.2f} GB free.\nCompressed size depends on the data.", "Start backup"):
					return None
				result = screen.task(writeBackup, medium, full)
			screen.message("Backup written and verified", join(BACKUP_FOLDER, result))
			return None
		if section == 2:
			name = self.chooseTarget("Choose backup storage")
			if not name:
				return None
			with Mounted(device(name), join(RUN, "target"), blkid(device(name), "TYPE")) as medium:
				base = join(medium, BACKUP_FOLDER)
				folders = sorted(x for x in glob(join(base, "*")) if isfile(join(x, "backup.json")))
				if not folders:
					raise ValueError("No amlx3sd backup found on this drive.")
				index = screen.menu("Choose backup", [basename(x) for x in folders])
				if index is None:
					return None
				result = screen.task(lambda progress: verifyBackup(progress, folders[index]))
			screen.message("Backup verified", result)
			return None
		if section == 3:
			entries = [(s, slotInfo(self.dataRoot, s)) for s in SLOTS]
			labels = [f"Slot {s}:  {info or 'empty'}" for s, info in entries]
			current = self.startup.default()
			labels.append("Boot menu timeout")
			if not withoutAndroid():  # U-Boot of these boards looks at the card first, always
				labels.append("SD card / USB boot: permanent on / off")
			index = screen.menu("Multiboot", labels, f"Default: slot {current}" if isinstance(current, int) else "Default: " + str(current))
			if index is None:
				return None
			if index == len(SLOTS) + 1:
				self.permanentSdBoot()
				return None
			if index == len(SLOTS):
				choices = ["0 s (no menu; open it again via Enigma2 > reboot to recovery)", "3 s", "5 s", "10 s", "30 s"]
				pick = screen.menu("Boot menu timeout", choices)
				if pick is None:
					return None
				self.setTimeout((0, 3, 5, 10, 30)[pick])
				return None
			slot = entries[index][0]
			if not entries[index][1]:
				raise ValueError(f"Slot {slot} is empty.")
			writeText(join(self.bootRoot, "STARTUP"), self.startup.read(f"STARTUP_{slot}") + "\n")
			screen.message("Default saved", f"Slot {slot} starts by default.")
			return None
		if section == 4:
			sources = [("Download the current image", None), ("SD boot partition", self.bootRoot)]
			for name in removableTargets(self.layout):
				sources.append((targetLabel(self.layout, name), name))
			index = screen.menu("Image location", [x[0] for x in sources],
			                    f"Download from the internet (network cable), or place the {MACHINE} *_multiboot.zip in the top folder.")
			if index is None:
				return None
			if sources[index][1] is None:
				return self.downloadSlot()
			mountPoint = None
			root = sources[index][1]
			if not root.startswith("/"):
				mountPoint = join(RUN, "source")
				mount(device(root), mountPoint, blkid(device(root), "TYPE"))
				root = mountPoint
			try:
				files = sorted(x.name for x in scandir(root) if x.is_file() and x.name.lower().endswith(".zip"))
				if not files:
					raise ValueError("No ZIP file in the top folder.")
				pick = screen.menu("Choose image", files)
				if pick is None:
					return None
				slot = screen.menu("Choose slot", [f"Slot {s}:  {slotInfo(self.dataRoot, s) or 'empty'}" for s in SLOTS])
				if slot is None:
					return None
				slot += 1
				note = "Slot 1 also replaces the shared kernel of all slots." if slot == 1 else "The shared kernel of slot 1 is kept."
				if not screen.confirm(f"Replace slot {slot}?", f"{files[pick]}\n{note}", "Install"):
					return None
				umount(self.dataRoot)
				try:
					screen.task(installSlot, self.layout, join(root, files[pick]), slot)
				finally:
					mount(device(self.layout.data), self.dataRoot, "ext4")
				screen.message("Slot installed", f"Slot {slot} is ready. Choose it in the boot menu.")
			finally:
				if mountPoint:
					umount(mountPoint)
			return None
		if section == 5:
			if self.layout.internal:
				return self.ubuntuStorage()
			if scriptBoard() and self.systemStorage():
				return None
			if ownEmmcBoard() and not self.layout.internal and emmcDisk():
				action = screen.menu("Storage", ["Back", "Set up the eMMC with this system", "Backup partition on the SD card"], emmcSummary())
				if action == 1:
					return self.setUpEmmc()
				if not action:
					return None
			backup = self.layout.backupPart()
			if backup:
				screen.message("SD storage", f"Backup partition: {targetLabel(self.layout, backup)}")
				return None
			if not screen.confirm("Create backup partition?", "Uses the free space after the slot partition of THIS SD card. The eMMC is not touched.", "Create"):
				return None
			name = screen.task(createBackupPartition, self.layout)
			screen.message("Storage ready", f"{name} ({BACKUP_LABEL}) can now be chosen for backups.")
			return None
		if section == 6:
			try:
				writeDiagnostics(join(self.bootRoot, CARD, "diag-recovery.txt"), join(self.dataRoot, BOOT_LOG))
			except OSError as error:
				log(f"diagnostics: {error}")
			matching = matchingDeviceTree(self.androidInfo(), self.bootRoot)
			actions = ["Back", "Teach the remote control", "Forget the taught remote control", "Export Android device tree to SD"]
			if matching:
				actions.append(f"Use {matching}")
			action = screen.menu("System information", actions, systemInfo(self.android))
			if action == 1:
				self.learnRemote()
			elif action == 2:
				if isfile(self.keymapPath()) and screen.confirm("Forget the remote control?", "The boot menu, the recovery and Enigma2 no longer use the taught keys.", "Forget"):
					remove(self.keymapPath())
					sync()
					loadKeymap(rcDevice())
					screen.useKeymap(False)
			elif action == 3:
				result = screen.task(exportAndroidDtb, self.bootRoot)
				screen.message("Exported", f"{CARD}/export on the SD boot partition: {result}")
			elif action == 4 and matching:
				if screen.confirm(f"Use {matching}?", f"dtb.img becomes device_trees/{matching} (the old one stays as dtb.img.old). It takes effect at the next start.", "Use"):
					useDeviceTree(self.bootRoot, matching)
					screen.message("Device tree", f"{matching} is now dtb.img. Restart to use it.")
			return None
		if section == 7:
			choices = [("sd", "Restart"), ("off", "Power off")] if withoutAndroid() else [("sd", "Restart (SD)"), ("android", "Start Android"), ("off", "Power off")]
			action = screen.menu("Power", ["Back", *[x[1] for x in choices]])
			if action:
				return choices[action - 1][0]
			return None
		return None

	def setUpEmmc(self):
		"""openATV, and on request CoreELEC, from this card to the eMMC. Erases the eMMC."""
		screen = self.screen
		disk = emmcDisk()
		if mptPartitions(disk):
			raise ValueError("The eMMC has the partition table of an Android. It is not touched.")
		size = sectors(disk)
		slots = emmcSlots(size)
		offers = [(), ("coreelec",)]
		labels = [f"openATV, {slots} slots", f"openATV, {slots} slots, and CoreELEC"]
		pick = screen.menu("Set up the eMMC", ["Back", *labels], f"{emmcSummary()}\nCoreELEC is downloaded from its server (about 400 MB, network cable). "
		                   "Ubuntu can be added later, with the same menu started from the eMMC.")
		if not pick:
			return None
		systems, source = offers[pick - 1], None
		plan = emmcPlan(size, systems)
		if "coreelec" in systems:
			releases = screen.task(coreElecReleases)
			choice = screen.menu("CoreELEC version", ["Back", *[x[0] for x in releases]], "The first one is the newest.")
			if not choice:
				return None
			source = releases[choice - 1][1]
		data = next(x for x in plan if x["name"] == "data")
		if not screen.confirm("Erase the eMMC?", f"EVERYTHING on the eMMC ({size * 512 / 1e9:.1f} GB) is deleted, also an Ubuntu or Android on it.\n"
		                      f"New: {labels[pick - 1]}. {data['sectors'] / 2097152:.1f} GB for the slots.\nThe SD card stays as it is.", "Continue"):
			return None
		if not screen.confirm("Really erase the eMMC?", "This is the last question. Without a backup the old content is lost.", "Erase and set up"):
			return None
		screen.task(setUpEmmc, self.layout, self.bootRoot, self.dataRoot, plan, slots, source)
		screen.message("eMMC ready", "Remove the SD card, then restart. With the card inserted the board starts from the card.")
		return None

	def systemStorage(self):
		"""LibreELEC and Ubuntu next to the slots of this card. False: go on with the backup partition."""
		screen = self.screen
		there = {x: isdir(join(self.dataRoot, x)) for x in (LIBREELEC, UBUNTU)}
		offers = [(LIBREELEC, None)] + ([(UBUNTU, None)] if there[UBUNTU] else [(UBUNTU, x) for x in UBUNTU_VARIANTS])
		labels = [("Remove " if there[x] else "Install ") + (variant[1] if variant else SYSTEMS[x]) for x, variant in offers]
		free = disk_usage(self.dataRoot).free / 1e9
		pick = screen.menu("Storage", ["Back", *labels, "Backup partition on the SD card"],
		                   f"{free:.1f} GB free for slots and other systems.\nThey are downloaded from their servers (network cable) and start from the boot menu.")
		if pick == len(offers) + 1:
			return False
		if not pick:
			return True
		system, variant = offers[pick - 1]
		name = variant[1] if variant else SYSTEMS[system]
		if there[system]:
			if not screen.confirm(f"Remove {name}?", f"All files in {name} are deleted, also your own. openATV and all other systems stay.", "Remove"):
				return True
			self.withoutData(removeUbuntu if system == UBUNTU else removeLibreElec, self.bootRoot)
			screen.message(f"{name} removed", "The space is free again.")
			return True
		if system == UBUNTU:
			needed, used, minutes = variant[2], variant[3], "15 to 45 minutes"
			task = (installUbuntu, self.bootRoot, variant[0], needed)
		else:
			releases = screen.task(libreElecReleases)
			choice = screen.menu("LibreELEC version", ["Back", *[x[0] for x in releases]], "The first one is the newest stable version.")
			if not choice:
				return True
			needed, used, minutes = LIBREELEC_NEEDED, 0.5, "a few minutes"
			task = (installLibreElec, self.bootRoot, releases[choice - 1][1])
		size = 0
		if free < needed:
			size = largerData(self.layout)
			if free + (size - sectors(self.layout.data)) * 512 / 1e9 < needed:
				raise ValueError(f"{name} needs {needed} GB of free space for the setup, {free:.1f} GB are free.")
		text = f"About {used} GB stay in use. It takes {minutes}, with a network cable.\nopenATV stays as it is."
		if size:
			text += f"\nThe slot partition is enlarged to {size / 2097152:.0f} GB first."
		if not screen.confirm(f"Install {name}?", text, "Install"):
			return True
		if size:
			self.withoutData(enlargeData)
		self.withoutData(*task)
		if system == UBUNTU:
			screen.message("Ubuntu is ready", UBUNTU_FIRST_START)
		else:
			screen.message("LibreELEC is ready", "Choose it in the boot menu. A restart of LibreELEC leads back to openATV.")
		return True

	def withoutData(self, task, *args):
		"""Run a task that needs the slot partition for itself."""
		umount(self.dataRoot)
		try:
			return self.screen.task(task, self.layout, *args)
		finally:
			mount(device(self.layout.data), self.dataRoot, "ext4")

	def ubuntuStorage(self):
		"""The system runs from the eMMC: Ubuntu into a directory next to the slots, or remove it."""
		screen = self.screen
		there = isdir(join(self.dataRoot, UBUNTU))
		free = disk_usage(self.dataRoot).free / 1e9
		offers = [None] if there else [x for x in UBUNTU_VARIANTS if ownEmmcBoard()]
		labels = ["Remove Ubuntu"] if there else ["Install " + x[1] for x in offers]
		pick = screen.menu("Storage", ["Back", *labels], f"{emmcSummary()}\n{free:.1f} GB free for slots and Ubuntu.\n"
		                   + ("Ubuntu is installed, start it in the boot menu. To install it again, remove it first." if there else "Ubuntu is not installed. It is downloaded from its server (network cable)."))
		if not pick:
			return None
		if there:
			if not screen.confirm("Remove Ubuntu?", "All files in Ubuntu are deleted, also your own. openATV and CoreELEC stay.", "Remove"):
				return None
			task = (removeUbuntu, self.layout, self.bootRoot)
		else:
			variant, name, needed, used = offers[pick - 1]
			if free < needed:
				raise ValueError(f"{name} needs {needed} GB of free space for the setup, {free:.1f} GB are free.")
			if not screen.confirm(f"Install {name}?", f"Armbian from its server, about {used} GB stay in use. It takes 5 to 15 minutes, with a network cable.\n"
			                      "openATV and CoreELEC stay as they are.", "Install"):
				return None
			task = (installUbuntu, self.layout, self.bootRoot, variant, needed)
		umount(self.dataRoot)
		try:
			screen.task(*task)
		finally:
			mount(device(self.layout.data), self.dataRoot, "ext4")
		if there:
			screen.message("Ubuntu removed", "The space is free again.")
		else:
			screen.message("Ubuntu is ready", UBUNTU_FIRST_START)
		return None

	def downloadSlot(self):
		screen = self.screen
		feeds = screen.task(imageList, self.bootRoot)
		pick = screen.menu("Choose distribution", [x[0] for x in feeds], "Online images for this box, as in Flash Online of Enigma2.")
		if pick is None:
			return None
		distribution, feedUrl = feeds[pick]
		images = screen.task(feedImages, feedUrl)
		pick = screen.menu("Choose image", [x[0] for x in images], f"{distribution}: multiboot images, newest first.")
		if pick is None:
			return None
		name, url = images[pick]
		slot = screen.menu("Choose slot", [f"Slot {s}:  {slotInfo(self.dataRoot, s) or 'empty'}" for s in SLOTS], name)
		if slot is None:
			return None
		slot += 1
		note = "Slot 1 also replaces the shared kernel of all slots." if slot == 1 else "The shared kernel of slot 1 is kept."
		if not screen.confirm(f"Replace slot {slot}?", f"{name}\n{distribution}, {urlsplit(url).hostname}\n{note}", "Download and install"):
			return None
		umount(self.dataRoot)
		try:
			screen.task(downloadAndInstall, self.layout, url, slot)
		finally:
			mount(device(self.layout.data), self.dataRoot, "ext4")
		screen.message("Slot installed", f"Slot {slot} is ready. Choose it in the boot menu.")
		return None

	def permanentSdBoot(self):
		screen = self.screen
		part = envPartition()
		folder = join(self.bootRoot, CARD, "export")
		try:
			size, raw, pairs = readEnv(device(part))
		except ValueError:
			# Unknown format: keep the raw partition start for support, then stop.
			with open(device(part), "rb") as source:
				raw = source.read(max(ENV_SIZES))
			makedirs(folder, exist_ok=True)
			with open(join(folder, "uboot-env-unknown.bin"), "wb") as target:
				target.write(raw)
			sync()
			raise
		values = dict(pairs)
		enabled = SDBOOT_VAR in values
		script = bootScript(pairs, True)
		usbBoot = True
		if enabled:
			if not screen.confirm("Permanent SD card boot is on", "Switch it off? The box then starts Android again unless the reset button or 'reboot update' is used.\n"
			                      f"bootcmd returns to: {values.get(SDBOOT_SAVED, '?')[:160]}", "Switch off"):
				return
		else:
			missing = sdBootCheck(pairs)
			if missing:
				saved = exportEnv(folder, raw, pairs, f"{board()}\npermanent SD boot not possible, missing: " + ", ".join(missing))
				raise ValueError("The U-Boot of this box does not show what permanent SD boot needs: "
				                 + ", ".join(missing) + f". Nothing was written to the eMMC; its environment is saved for support in "
				                 f"{CARD}/export/{saved} on the SD boot partition. Use the reset button to start from SD.")
			usbMissing = usbBootCheck(pairs)
			if usbMissing:
				script, usbBoot = bootScript(pairs, False), False
				log("permanent boot: SD card only, the vendor U-Boot does not show " + ", ".join(usbMissing))
			_, cid, _, _, _ = emmcDetails()
			backup = findEmmcBackup(self.layout, cid)
			if not backup:
				# The backup may be elsewhere (a reflashed SD card, a PC): the user confirms it.
				if not screen.confirm("No eMMC backup found",
				                      "No backup of this eMMC was found on the SD card or on USB. Permanent SD boot changes the U-Boot "
				                      "environment in the eMMC.\nContinue only if you have backed up and verified the eMMC of this box "
				                      "('Back up eMMC', 'Verify backup'). At your own risk.", "I have a verified backup"):
					return
				backup = "confirmed by the user, not on this SD card or USB"
			media = "SD card or USB stick" if usbBoot else "SD card (this U-Boot shows no USB load)"
			if not screen.confirm("Start from SD card / USB permanently?",
			                      f"Writes the U-Boot environment in the eMMC (only the env partition). With an amlx3sd {media} inserted "
			                      "the box starts from it after power on (SD card first); a normal reboot and a box without it start "
			                      "Android: if nothing is found, the unchanged vendor bootcmd runs.\n"
			                      f"eMMC backup: {backup}\nbootcmd now: {values.get('bootcmd', '')[:160]}", "Write"):
				return
		exportEnv(folder, raw, pairs)
		writeEnv(part, envBlob(size, sdBootPairs(pairs, not enabled, script)))
		if enabled:
			screen.message("Permanent SD boot off", "The box starts Android after power on.")
		else:
			screen.message("Permanent SD boot on", f"The box starts from an amlx3sd SD card{' or USB stick' if usbBoot else ''} after power on. Copy of the old environment: {CARD}/export on the SD boot partition.")

	def setTimeout(self, seconds):
		path = join(self.bootRoot, "bootconfig.txt")
		lines = textFile(path).splitlines()
		lines = [f"timeout={seconds}" if x.startswith("timeout=") else x for x in lines]
		if not any(x.startswith("timeout=") for x in lines):
			lines.insert(0, f"timeout={seconds}")
		writeText(path, "\n".join(lines) + "\n")

	def learnRemote(self):
		"""Teaches any infrared remote: one key after the other, no key skips it."""
		screen = self.screen
		tick = screen.ui.amlTick
		rc = rcDevice()
		loadKeymap(rc)  # no keymap while teaching: every press only gives a scancode
		screen.useKeymap(False)
		reader = LircReader(lircDevice(rc), tick)
		learned, skippedKeys, journal = {}, [], []
		title = "Teach the remote control"
		last = "Point the remote control at the box. Press each key once."
		# The key just taught: its own retransmissions are not the next key.
		ignoreScan, ignoreUntil = None, 0.0
		exitScan, finishUntil, finished = None, 0.0, False
		okScan = None
		try:
			skippedInRow = 0
			for number, (key, label) in enumerate(RCU_KEYS, 1):
				note = ""
				skipsToFinish = RCU_SKIPS_TO_FINISH if learned else RCU_SKIPS_UNUSED
				deadline = monotonic() + RCU_WAIT
				while True:
					left = deadline - monotonic()
					if left <= 0:
						skippedInRow += 1
						skippedKeys.append(label)
						last = f"{label}: skipped"
						journal.append(f"{key}: skipped")
						break
					screen.draw(title, [f"{number} / {len(RCU_KEYS)}:  {label}"],
					            f"Press {label}.   Skipped in {int(left + 0.99)} s.\n{last}{note}\n"
					            f"Taught {len(learned)}, skipped {len(skippedKeys)}. "
					            + ("OK skips this key, EXIT twice finishes." if exitScan is not None else f"{skipsToFinish} skipped keys in a row finish."))
					pressed = reader.next(min(1.0, left))
					if pressed is None:
						continue
					now = monotonic()
					if pressed[0] == "lost":
						note = f"\nSignal received but not recognized. Press {label} again."
						journal.append(f"{key}: not recognized, raw us: {' '.join(pressed[1][:100])}")
						deadline = now + RCU_WAIT
						continue
					_, scan, proto = pressed
					if scan == ignoreScan and now < ignoreUntil:
						ignoreUntil = now + 0.3
						continue
					ignoreScan, ignoreUntil = scan, now + 0.3
					if scan == okScan:
						skippedKeys.append(label)
						last = f"{label}: skipped with OK"
						journal.append(f"{key}: skipped with OK")
						break
					if scan == exitScan:
						if now < finishUntil:
							finished = True
							journal.append("finished with EXIT")
							break
						finishUntil = now + RCU_FINISH_WINDOW
						note = f"\nPress EXIT again to finish teaching, or press {label}."
						continue
					if scan in learned:
						note = f"\nThat key is already {learned[scan][0][4:]}. Press {label}."
						journal.append(f"{key}: 0x{scan:x} already {learned[scan][0]}")
						deadline = now + RCU_WAIT
						continue
					learned[scan] = (key, proto)
					if key == "KEY_EXIT":
						exitScan = scan
					elif key == "KEY_OK":
						okScan = scan
					skippedInRow = 0
					last = f"OK: {label} taught  ({protocolName(proto)} 0x{scan:x})"
					journal.append(f"{key}: 0x{scan:x} {protocolName(proto)}")
					break
				if finished or skippedInRow >= skipsToFinish:
					break
		finally:
			reader.close()
			events = reader.events
			start = events[0][0] if events else 0
			try:
				makedirs(join(self.bootRoot, CARD), exist_ok=True)
				writeText(join(self.bootRoot, CARD, "rcu-teach.log"),
				          "\n".join(journal) + "\n\n# decoded events: seconds scancode protocol flags(1 toggle, 2 repeat)\n"
				          + "".join(f"{t - start:8.3f} 0x{scan:x} {protocolName(proto)} {flags}\n" for t, scan, proto, flags in events))
				writeDiagnostics(join(self.bootRoot, CARD, "diag-initramfs.txt"), join(self.dataRoot, BOOT_LOG))
				sync()
			except OSError as error:
				log(f"rcu-teach.log: {error}")
		path = self.keymapPath()
		if not learned:
			screen.useKeymap(isfile(path) and loadKeymap(rc, path), path)
			screen.notice("Nothing taught", "No key was received. The previous remote control setting is kept.")
			return
		makedirs(dirname(path), exist_ok=True)
		writeText(path, keymapText(learned))
		sync()
		screen.useKeymap(loadKeymap(rc, path), path)
		keys = {key for key, _ in learned.values()}
		missing = [x[4:] for x in RCU_REQUIRED if x not in keys]
		body = f"{len(learned)} keys saved on the SD card. The boot menu, the recovery and Enigma2 in every slot use them."
		if skippedKeys:
			body += f"\nSkipped: {', '.join(skippedKeys[:20])}{' ...' if len(skippedKeys) > 20 else ''}"
		if missing:
			body += f"\nMissing: {', '.join(missing)}. Without them menus cannot be used; teach the remote again."
		screen.notice("Remote control saved", body, seconds=30)


def main():
	command = argv[1] if len(argv) > 1 else "boot"
	if command == "protect":
		protectEmmc()
		return 0
	protectEmmc()
	app = App()
	if not app.layout.internal:
		protectEmmc()  # the card may have been too slow for the first call
	if command == "recovery":
		app.attempt("Opening the slot partition", app.mountData)  # the recovery lists the slots, too
		app.showProblems()
		choice = "recovery"
	else:
		ready = app.prepare()
		if app.restart:
			umount(app.bootRoot)
			rebootTo("sd")
		app.showProblems()
		choice = app.bootMenu() if ready else "recovery"
	while True:
		if choice in ("recovery", "menu"):
			choice = app.recovery(0 if choice == "menu" else 1)
			continue
		if isinstance(choice, int):
			return app.bootSlot(choice)
		if choice in SYSTEMS:
			try:
				startSystem(app.layout, app.bootRoot, choice)
			except (OSError, ValueError, CalledProcessError) as error:
				log(f"{choice}: {error}\n{format_exc()}")
				app.openScreen()
				app.screen.notice(SYSTEMS[choice], f"Cannot start it: {error}")
			choice = app.bootMenu()
			continue
		if choice in ("android", "sd", "off"):
			rebootTo(choice)
		if choice == "learn":
			try:
				app.learnRemote()
			except OSError as error:
				log(error)
				app.screen.notice("Remote control", str(error))
			choice = app.bootMenu()
			continue
		choice = "recovery"


if __name__ == "__main__":
	sysExit(main())
