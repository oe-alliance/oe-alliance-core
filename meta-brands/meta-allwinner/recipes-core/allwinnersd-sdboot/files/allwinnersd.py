#!/usr/bin/python3
# SPDX-License-Identifier: GPL-3.0-only
"""Boot menu of the generic Allwinner SD card (allwinnersd).

Runs from the initramfs of the SD kernel. The SD card holds:
  8 KiB  boot loader of the box profile (SPL, TF-A, crust, U-Boot)
  p1  FAT32  AWSDBOOT  boot.scr, device_trees/, profiles/, STARTUP records, bootconfig.txt,
                       rc_keymap.toml (the remote control taught here), allwinnersd/ (logs)
  p2  raw              shared kernel: Android v0 boot image with this initramfs
  p3  ext4   AWSDDATA  linuxrootfs1..4 (Enigma2 slots), grown to the end of the card at
                       the first start

The internal eMMC (Android) is never written: every eMMC block device is set read-only
before anything else happens. Menu, slots and remote control teaching follow amlx3sd.py of
the Amlogic SD images.
"""
from ctypes import CDLL, POINTER, c_char_p, c_int
from datetime import datetime, timezone
from fcntl import ioctl
from glob import glob
from os import O_NONBLOCK, O_RDONLY, close, environ, fsync, makedirs, open as osOpen, read, readlink, remove, rename, sync, uname
from os.path import basename, dirname, exists, isfile, islink, join, realpath
import re
from select import select
from struct import Struct, iter_unpack, pack, unpack
from subprocess import CalledProcessError, run
from sys import argv, exit as sysExit
from time import monotonic, sleep, time, tzset
from traceback import format_exc

BOOT_LABEL = "AWSDBOOT"
DATA_LABEL = "AWSDDATA"
# Folder of the boot menu on the boot partition (logs, first start).
CARD = "allwinnersd"
# Shown in the system information, for support; allwinnersd-initramfs fills it in.
RECEIVER = "@RECEIVER@"
SLOTS = (1, 2, 3, 4)
RUN = "/run/allwinnersd"
BLOCK = "/sys/class/block"
BLKROSET = 0x125d

# Android in the internal eMMC. The boot ROM starts the SD card before the eMMC and cannot be
# told otherwise. CMD15 (GO_INACTIVE_STATE) makes the SD card ignore every command until its
# supply goes off; the SD slot is on the always-on 3.3 V rail, which a restart keeps. After
# the restart the boot ROM finds no SD card and starts boot0 of the eMMC: Android runs with
# its own boot chain, and the eMMC is only read here. Android stays until the box is switched
# off. STARTUP_ANDROID is the Android slot ("A") of Enigma2 MultiBoot.
ANDROID = "android"
ANDROID_RECORD = "bootcmd=allwinnersd android"
EGON_SECTORS = (16, 256)  # boot0 and its copy, as the boot ROM reads them
EGON_STAMP = 0x5f0a6c39
EGON_MAX = 120 * 1024  # up to the copy; the boot0 of the A523 has 68 KiB
MMC_IOC_CMD = 0xc048b300  # _IOWR(MMC_BLOCK_MAJOR, 0, struct mmc_ioc_cmd)
MMC_IOC_CMD_STRUCT = Struct("<iiII4I8IQ")  # struct mmc_ioc_cmd, 72 bytes
MMC_GO_INACTIVE_STATE = 15
EVENT = Struct("@llHHi")
KEY_UP, KEY_DOWN, KEY_LEFT, KEY_RIGHT = 103, 108, 105, 106
KEYS_OK = (28, 96, 352, 353)
KEYS_BACK = (1, 158, 174)

# Remote control. The keymap taught here is rc_keymap.toml in the top folder of the boot
# partition: allwinnersd-ir-keymap loads it in every slot instead of the keymap of the box
# profile, and gives its power keys to crust (allwinnersd_wakeup, RTC registers 4 to 7).
KEYMAP = "rc_keymap.toml"
PROFILE_KEYMAPS = "etc/rc_keymaps/allwinnersd"
WAKE_KEYS = "/sys/module/allwinnersd_wakeup/parameters/ir_power_keys"
LIRC_SET_REC_MODE, LIRC_MODE_MODE2, LIRC_MODE_SCANCODE, LIRC_SCANCODE_FLAG_REPEAT = 0x40046912, 4, 8, 2
LIRC_MODE2_SPACE, LIRC_MODE2_PULSE, LIRC_MODE2_TIMEOUT = 0x00000000, 0x01000000, 0x03000000
LIRC_MODE2_MASK, LIRC_VALUE_MASK = 0xff000000, 0x00ffffff
RAW_MIN_SAMPLES = 12  # shorter bursts are repeat codes or noise
# A decoded frame of (nearly) only one bits, like 0x7fffffff, is noise: stray light gives it
# every few seconds on some boxes, and no remote control sends it (NEC carries the inverse
# of address and command). It once started auto mode by itself, which then taught it.
NOISE_MIN_ONES = 30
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
BOOT_KEYS = "UP-DOWN: Navigate   OK: Start   LEFT/BACK: More"
# Auto mode, as long as no remote control is taught: a key of any other remote control starts
# it, the selection then moves by itself and the next key of that remote chooses the selected
# entry. So a remote control can be taught without the one of the box.
AUTO_STEP = 2.0  # seconds per entry
AUTO_GRACE = 0.5  # a key this soon after a step means the entry before
AUTO_GUARD = 1.2  # keys this soon after auto mode starts or a list opens are a double click
AUTO_ROUNDS = 3  # the boot menu starts the default after this many rounds without a key
AUTO_OFFER = "Other remote control: press any key, then the selection moves by itself."
AUTO_HINT = "Remote control unknown: the selection moves by itself. Any key of it chooses."
AUTO_KEYS = "Any key of this remote control: choose the selected entry"
KNOWN_GUARD = 0.3  # unknown codes this close to a known key come from the same frame
RCU_WAIT, RCU_SKIPS_TO_FINISH, RCU_FINISH_WINDOW = 10, 8, 3.0
EV_KEY, EV_MSC, MSC_SCAN = 1, 4, 4
TIMEOUTS = (0, 3, 5, 10, 30)


class Stop(Exception):
	pass


def irNoise(scan):
	return bin(scan & 0xffffffff).count("1") >= NOISE_MIN_ONES


def log(*args):
	print("allwinnersd:", *args, flush=True)


def textFile(path, default=""):
	try:
		with open(path, encoding="utf-8", errors="replace") as source:
			return source.read().strip()
	except OSError:
		return default


def writeText(path, content):
	temp = path + ".tmp"
	with open(temp, "w", encoding="utf-8") as target:
		target.write(content)
		target.flush()
		fsync(target.fileno())
	rename(temp, path)


def blkid(device, tag):
	result = run(["blkid", "-p", "-s", tag, "-o", "value", device], capture_output=True, text=True)
	return result.stdout.strip() if result.returncode == 0 else ""


def device(name):
	return join("/dev", name) if name else None


def sectors(name):
	return int(textFile(join(BLOCK, name, "size"), "0"))


def partitionOf(disk, number):
	for path in glob(join(BLOCK, "*")):
		if textFile(join(path, "partition")) == str(number) and basename(dirname(realpath(path))) == disk:
			return basename(path)
	return None


def mmcType(disk):
	return textFile(join(BLOCK, disk, "device/type"))


def cmdlineValue(key):
	for word in textFile("/proc/cmdline").split():
		if word.startswith(key + "="):
			return word[len(key) + 1:]
	return ""


# ---------------------------------------------------------------- storage

def emmcDisk():
	disks = [basename(x) for x in glob(join(BLOCK, "mmcblk*")) if basename(x)[6:].isdigit() and mmcType(basename(x)) == "MMC"]
	return disks[0] if len(disks) == 1 else None


def protectEmmc():
	"""Set the eMMC user area, every eMMC partition and both boot areas read-only."""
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


def egonValid(data):
	"""An eGON boot0 (Allwinner, not signed) with a correct checksum, as the boot ROM checks it."""
	if len(data) < 32 or data[4:12] != b"eGON.BT0":
		return False
	length = unpack("<I", data[16:20])[0]
	if length < 32 or length > len(data) or length % 4:
		return False
	words = list(unpack(f"<{length // 4}I", data[:length]))
	stored, words[3] = words[3], EGON_STAMP
	return sum(words) & 0xffffffff == stored


def androidOnEmmc():
	"""True if the boot ROM can start Android from the eMMC: a valid boot0 or its copy."""
	disk = emmcDisk()
	if not disk:
		return False
	try:
		with open(device(disk), "rb") as source:
			for sector in EGON_SECTORS:
				source.seek(sector * 512)
				if egonValid(source.read(EGON_MAX)):
					return True
	except OSError as error:
		log(f"Android boot0: {error}")
	return False


def sdGoInactive(disk):
	"""CMD15 to the SD card: it answers nothing until its supply goes off. Never the eMMC."""
	if not disk or mmcType(disk) != "SD" or disk == emmcDisk():
		raise OSError(f"{disk} is no SD card")
	name = basename(realpath(join(BLOCK, disk, "device")))  # mmc<host>:<RCA>
	rca = int(name.partition(":")[2], 16)
	if not rca:
		raise OSError(f"{name}: no card address")
	command = MMC_IOC_CMD_STRUCT.pack(0, 0, MMC_GO_INACTIVE_STATE, rca << 16, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0)
	fd = osOpen(device(disk), O_RDONLY)
	try:
		ioctl(fd, MMC_IOC_CMD, command)
	finally:
		close(fd)


class Layout:
	"""The running allwinnersd SD card: boot (p1), kernel (p2) and slot partition (p3)."""

	def __init__(self):
		self.disk = self.boot = self.kernel = self.data = None
		emmc = emmcDisk()
		for second in range(30):
			for path in sorted(glob(join(BLOCK, "*"))):
				name = basename(path)
				if textFile(join(path, "partition")) != "1":
					continue
				disk = basename(dirname(realpath(path)))
				if disk == emmc:
					continue
				if blkid(device(name), "LABEL") == BOOT_LABEL and blkid(device(name), "TYPE") == "vfat":
					self.disk, self.boot = disk, name
					break
			if self.boot:
				break
			sleep(1)
		if not self.boot:
			raise OSError(f"SD card with the partition label {BOOT_LABEL} not found")
		for attempt in range(50):
			self.kernel = partitionOf(self.disk, 2)
			self.data = partitionOf(self.disk, 3)
			if self.kernel and self.data:
				break
			sleep(0.1)


def mount(source, path, kind=None, writable=False, extra=""):
	makedirs(path, exist_ok=True)
	# A menu that was killed leaves its mounts behind: release them.
	if isMounted(path):
		log(f"{path}: still mounted, releasing it")
		sync()
		umount(path)
	options = ("rw" if writable else "ro") + ",nodev,nosuid" + (("," + extra) if extra else "")
	command = ["mount", "-o", options]
	if kind:
		command += ["-t", kind]
	run(command + [source, path], check=True)


def umount(path):
	run(["umount", path], check=False)


def isMounted(path):
	return any(line.split()[1] == path for line in textFile("/proc/mounts").splitlines())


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
	# The clock may not be set yet: e2fsck then keeps the time of the last check, and resize2fs
	# refuses a file system mounted after it ("Please run 'e2fsck -f' first"). After a clean
	# check, force it.
	if run(["e2fsck", "-fy", device(data)], check=False).returncode >= 4:
		raise OSError(f"e2fsck could not repair {data}")
	run(["resize2fs", "-f", device(data)], check=True)


def growDataPartition(layout, bootRoot):
	"""First start: the slot partition takes the rest of the card (MBR: at most 2 TiB)."""
	marker = join(bootRoot, CARD, "grow-data")
	data = layout.data
	if isfile(marker) and not partitionOf(layout.disk, 4):
		start = int(textFile(join(BLOCK, data, "start")))
		end = min(sectors(layout.disk), 0xffffffff)
		size = (end - start) // 2048 * 2048
		if size > sectors(data):
			log(f"growing {data} to {size // 2048} MiB")
			run(["sfdisk", "--no-reread", "--no-tell-kernel", "-N", "3", device(layout.disk)], input=f"start={start}, size={size}, type=83\n", text=True, check=True)
			run(["partx", "--update", "--nr", "3", device(layout.disk)], check=True)
		remove(marker)
		sync()
	growFileSystem(data)
	sync()


# ---------------------------------------------------------------- startup records

def record(text):
	return " ".join(text.split())


def bootable(code):
	"""A choice that starts a system: an Enigma2 slot or Android."""
	return code in SLOTS or code == ANDROID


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
		if text == self.read("STARTUP_RECOVERY"):
			return "menu"
		if text == ANDROID_RECORD and isfile(join(self.root, "STARTUP_ANDROID")):
			return ANDROID
		for word in text.split():
			if word.startswith("rootsubdir=linuxrootfs") and word[22:].isdigit() and int(word[22:]) in SLOTS:
				return int(word[22:])
		return None

	def default(self):
		value = self.slotOf(self.read("STARTUP"))
		return value if bootable(value) else 1

	def offerAndroid(self, present):
		"""STARTUP_ANDROID only where the eMMC holds Android: Enigma2 lists it as slot A."""
		path = join(self.root, "STARTUP_ANDROID")
		if present and self.read("STARTUP_ANDROID") != ANDROID_RECORD:
			writeText(path, ANDROID_RECORD + "\n")
		elif not present and isfile(path):
			remove(path)
		else:
			return False
		sync()
		return True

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

	def timeout(self):
		for line in textFile(join(self.root, "bootconfig.txt")).splitlines():
			if line.startswith("timeout="):
				try:
					return max(0, int(line[8:].strip()))
				except ValueError:
					break
		return 5

	def setTimeout(self, seconds):
		path = join(self.root, "bootconfig.txt")
		lines = textFile(path).splitlines()
		lines = [f"timeout={seconds}" if x.startswith("timeout=") else x for x in lines]
		if not any(x.startswith("timeout=") for x in lines):
			lines.append(f"timeout={seconds}")
		writeText(path, "\n".join(lines) + "\n")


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
		self.ui = CDLL("/usr/lib/libawsd-ui.so")
		self.ui.awsdMenu.argtypes = [c_int, c_char_p, c_char_p, POINTER(c_char_p), c_int, c_int, c_char_p]
		self.ui.awsdHome.argtypes = [c_int, c_char_p]
		self.ui.awsdProgress.argtypes = [c_int, c_char_p, c_int]
		if not self.ui.awsdOpen():
			raise OSError("Could not open the HDMI framebuffer")
		self.devices = {}
		self.section = 0
		self.keymap = False
		self.knownScans = set()  # scancodes of the loaded keymap: they arrive as key events
		self.lastScan = None
		self.repeatScan, self.repeatTime = None, 0.0
		self.lastHeld = 0.0
		self.lastKnown = 0.0
		self.autoAllowed = False  # no remote control taught: unknown keys may start auto mode
		self.auto = False

	def useKeymap(self, path, auto=False):
		self.keymap = bool(path)
		self.knownScans = keymapScans(path) if path else set()
		self.autoAllowed = auto
		if not auto:
			self.auto = False
		return self.keymap

	def key(self, timeout=None):
		"""Returns 'up', 'down', 'left', 'right', 'ok', 'back', 'any' (an unknown remote key) or None on timeout."""
		end = None if timeout is None else monotonic() + timeout
		# An unknown code waits a moment: another decoder may read the frame of a known key
		# as a code of its own, and the key event of that frame then cancels it.
		pending = None
		while True:
			self.ui.awsdTick()
			for path in glob("/dev/input/event*"):
				if path not in self.devices:
					try:
						self.devices[path] = osOpen(path, O_RDONLY | O_NONBLOCK)
					except OSError:
						pass
			wait = 0.1 if end is None else max(0.0, min(0.1, end - monotonic()))
			if pending is not None:
				wait = max(0.01, min(0.1, pending + KNOWN_GUARD - monotonic()))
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
						self.lastKnown, pending = monotonic(), None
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
					continue  # a known key (or its repeat codes) gives key events
				if irNoise(scan):
					continue  # no key, and never auto mode
				now = monotonic()
				if scan == self.repeatScan and now - self.repeatTime < 0.3:
					self.repeatTime = now  # repeat frames of an unknown key held down
					continue
				self.repeatScan, self.repeatTime = scan, now
				if now - self.lastKnown < KNOWN_GUARD:
					continue
				self.lastScan = scan
				pending = now
			now = monotonic()
			if pending is not None and now - pending >= KNOWN_GUARD:
				return "any"
			if end is not None and now >= end and pending is None:
				return None

	def choose(self, count, index, draw, deadline=None, keys=("ok", "back", "left"), rounds=0):
		"""Selection loop of every list: returns (key, index) with key one of keys, 'timeout'
		(deadline reached) or 'idle' (auto mode: rounds rounds without a key; 0: never).
		draw(index, left) shows the list, left: seconds until the deadline or None."""
		opened = monotonic()
		stepAt = opened + AUTO_STEP if self.auto else None
		steppedAt, steps = 0.0, 0
		while True:
			now = monotonic()
			left = None if deadline is None else max(0, int(deadline - now + 0.99))
			draw(index, left)
			if left == 0:
				return "timeout", index
			ends = [x for x in (deadline, stepAt) if x is not None]
			key = self.key(timeout=min(1.0, max(0.0, min(ends) - now)) if ends else None)
			now = monotonic()
			if key is None:
				if stepAt is not None and now >= stepAt:
					index = (index + 1) % count
					steppedAt, stepAt = now, now + AUTO_STEP
					steps += 1
					if rounds and steps >= rounds * count:
						return "idle", index
				continue
			if key == "any":
				if not self.autoAllowed:
					continue  # a taught remote control is in use: other remotes are ignored
				if not self.auto:
					self.auto = True
					deadline, opened = None, now
					index = (index + 1) % count  # moves at once: the key was seen
					steppedAt, stepAt, steps = now, now + AUTO_STEP, 0
					continue
				if now - opened < AUTO_GUARD:
					continue
				if now - steppedAt < AUTO_GRACE:
					index = (index - 1) % count
				return "ok", index
			self.auto, stepAt = False, None  # the known remote control navigates again
			if key == "up":
				index = (index - 1) % count
				deadline = None
			elif key == "down":
				index = (index + 1) % count
				deadline = None
			elif key in keys:
				return key, index

	def menu(self, title, labels, body="", index=0, footer=""):
		def draw(index, left):
			text = f"{body}\n{AUTO_HINT}" if self.auto and body else AUTO_HINT if self.auto else body
			self.draw(title, labels, text, index, AUTO_KEYS if self.auto else footer)
		key, index = self.choose(len(labels), index, draw)
		return index if key == "ok" else None

	def draw(self, title, labels, body="", index=0, footer=""):
		items = (c_char_p * len(labels))(*(x.encode() for x in labels))
		self.ui.awsdMenu(self.section, title.encode(), body.encode(), items, len(labels), index, footer.encode())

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
		self.ui.awsdProgress(self.section, message.encode(), -1)


def rebootTo(target):
	"""target: 'sd' (the boot ROM starts the card again) or 'off' (crust waits for the power key)."""
	sync()
	run(["poweroff" if target == "off" else "reboot", "-f"])
	sleep(30)


# ---------------------------------------------------------------- remote control

def rcDevice(wait=10):
	"""The rc device that init.sh prepared (all protocols, no keymap), e.g. 'rc0'."""
	end = monotonic() + wait
	while monotonic() < end:
		name = textFile(join(RUN, "ir-ready")).strip()
		if name:
			return name
		sleep(0.2)
	raise OSError("No infrared receiver found (sunxi-cir).")


def lircDevice(rc):
	for path in sorted(glob(f"/sys/class/rc/{rc}/lirc*")):
		return join("/dev", basename(path))
	raise OSError(f"{rc} has no LIRC device.")


def necFrame(scan, variant):
	"""32-bit frame of a NEC scancode as crust compares it: address, its inverse or a second
	address byte (NECX), command, inverse command; the byte received first lowest."""
	if variant == "nec":
		address, second = scan >> 8 & 0xff, ~scan >> 8 & 0xff
	elif variant == "necx":
		address, second = scan >> 16 & 0xff, scan >> 8 & 0xff
	else:
		return None
	command = scan & 0xff
	return (~command & 0xff) << 24 | command << 16 | second << 8 | address


def powerKeyFrames(path):
	"""Frames of the KEY_POWER keys of an ir-keytable TOML keymap (NEC only), at most four."""
	frames, protocol, variant = [], None, None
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
			frame = necFrame(int(match[1], 16), variant or "nec")
			if frame is not None and frame not in frames:
				frames.append(frame)
	return frames[:4]


def setWakeKeys(frames):
	"""Power keys of a taught remote for crust; none for the remote of the box profile (crust
	knows it). The same as allwinnersd-ir-keymap does in the slots."""
	if not exists(WAKE_KEYS):
		run(["modprobe", "allwinnersd_wakeup"], capture_output=True)
	try:
		with open(WAKE_KEYS, "w") as keys:
			keys.write(",".join(f"{x:08x}" for x in frames) + "\n")
	except OSError as error:
		log("IR power keys for crust:", error)


def loadKeymap(rc, path=None, taught=False, allProtocols=False):
	"""Load a keymap into the kernel, or clear it and decode every protocol. allProtocols:
	the keymap and every protocol (ir-keytable adds -p to the protocols of the keymap)."""
	if path and isfile(path):
		command = ["ir-keytable", "-s", rc, "-c", "-w", path] + (["-p", "all"] if allProtocols else [])
	else:
		command = ["ir-keytable", "-s", rc, "-c", "-p", "all"]
	result = run(command, capture_output=True, text=True)
	if result.returncode:
		log(" ".join(command), result.stdout, result.stderr)
		return False
	if path and isfile(path):
		setWakeKeys(powerKeyFrames(path) if taught else [])
	return True


def keymapScans(path):
	"""Scancodes of an ir-keytable TOML keymap."""
	return {int(x, 16) for x in re.findall(r"^\s*0x([0-9a-fA-F]+)\s*=", textFile(path), re.M)}


def keymapText(learned):
	"""learned: {scancode: (key, rc_proto)} -> ir-keytable TOML, one table per protocol."""
	groups = {}
	for scan, (key, proto) in learned.items():
		groups.setdefault(RC_PROTOCOLS.get(proto, ("nec", None)), []).append((scan, key))
	lines = ["# Taught on the box: boot menu > Remote control.", ""]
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
					if irNoise(scan):
						continue  # stray light: no key to teach, nor a lost one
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


# ---------------------------------------------------------------- system information

def deviceTreeModel():
	return textFile("/proc/device-tree/model").rstrip("\0")


def diskSize(name):
	size = sectors(name) * 512
	return f"{size / 1e9:.1f} GB" if size else "?"


def writeDiagnostics(path):
	"""Kernel log, interrupts, partitions and IR devices, for remote control and boot problems."""
	parts = [("cmdline", textFile("/proc/cmdline")), ("kernel", uname().release), ("board", deviceTreeModel()),
	         ("menu.log", textFile(join(RUN, "menu.log"))[-200000:]), ("ir.log", textFile(join(RUN, "ir.log"))),
	         ("partitions", textFile("/proc/partitions")), ("mounts", textFile("/proc/mounts"))]
	for title, command in (("dmesg", ["dmesg"]), ("lsmod", ["cat", "/proc/modules"]), ("interrupts", ["cat", "/proc/interrupts"])):
		result = run(command, capture_output=True, text=True, errors="replace")
		parts.append((title, result.stdout[-200000:]))
	rc = []
	for rcPath in sorted(glob("/sys/class/rc/rc*")):
		rc.append(f"{basename(rcPath)} {realpath(join(rcPath, 'device'))} protocols: {textFile(join(rcPath, 'protocols'))}")
	parts.append(("rc", "\n".join(rc)))
	parts.append(("ir_power_keys", textFile(WAKE_KEYS, "allwinnersd_wakeup not loaded")))
	makedirs(dirname(path), exist_ok=True)
	with open(path, "w", encoding="utf-8", errors="replace") as target:
		for title, text in parts:
			target.write(f"===== {title}\n{text.rstrip()}\n\n")


# ---------------------------------------------------------------- the application

class App:
	HOME = (
		"Start an Enigma2 slot of this SD card.",
		"Choose the default slot and how long the boot menu waits.",
		"Teach any infrared remote control, or forget the taught one: then the remote control of the box profile works again.",
		"Box profile, board, kernel, storage and remote control.",
		"Restart from the SD card or power off.",
	)

	def __init__(self):
		makedirs(RUN, exist_ok=True)
		self.layout = Layout()
		self.bootRoot = join(RUN, "boot")
		self.dataRoot = join(RUN, "data")
		mount(device(self.layout.boot), self.bootRoot, "vfat", writable=True, extra="noexec,umask=022")
		self.startup = Startup(self.bootRoot)
		self.uuid = blkid(device(self.layout.data), "UUID") if self.layout.data else ""
		self.profile = cmdlineValue("allwinnersd.profile")
		self.screen = None
		self.problems = []
		self.keymapSource = "none"
		self.android = False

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
			# E.g. after a power cut: repair once.
			log(f"slot partition: {error}, checking it")
			run(["e2fsck", "-fy", device(self.layout.data)], check=False)
			mount(device(self.layout.data), self.dataRoot, "ext4")

	def prepare(self):
		self.attempt("Growing the slot partition", growDataPartition, self.layout, self.bootRoot)
		if self.layout.kernel:
			self.attempt("Start records", self.startup.fixKernelDevice, device(self.layout.kernel), self.uuid)
		self.android = androidOnEmmc()
		self.attempt("Android slot", self.startup.offerAndroid, self.android)
		return self.attempt("Opening the slot partition", self.mountData)

	def remount(self):
		"""After a failed start: boot and slot partition back for the menu."""
		mount(device(self.layout.boot), self.bootRoot, "vfat", writable=True, extra="noexec,umask=022")
		self.attempt("Opening the slot partition", self.mountData)

	def slotOrder(self):
		"""Slots 1-4, the default slot first (Android as default: slot 1 first)."""
		default = self.startup.default()
		first = default if default in SLOTS else 1
		return [first] + [x for x in SLOTS if x != first]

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
		try:
			self.openScreen()
		except OSError as error:
			log(f"no screen: {error}")
			return
		self.screen.notice("Start problem", "\n".join(self.problems) + f"\nDetails for support: {CARD}/{basename(path)} on the boot partition.", seconds=30)
		self.problems = []

	def entries(self):
		result = []
		for slot in SLOTS:
			info = slotInfo(self.dataRoot, slot)
			if info:
				result.append((slot, f"Slot {slot}:  {info}"))
		if self.android:
			result.append((ANDROID, "Android (internal eMMC)"))
		result.append(("learn", "Teach the remote control"))
		result.append(("menu", "Multiboot, system information, power off"))
		return result

	def keymapPath(self):
		return join(self.bootRoot, KEYMAP)

	def profileKeymap(self):
		"""Keymap of the original remote of the box profile, from a slot (default slot first)."""
		if not self.profile:
			return None
		for slot in self.slotOrder():
			path = join(self.dataRoot, f"linuxrootfs{slot}", PROFILE_KEYMAPS, f"{self.profile}.toml")
			if isfile(path):
				return path
		return None

	def loadRemote(self):
		"""The taught remote control, else that of the box profile, else none. Without a taught
		one every protocol is decoded, and any other remote control can start auto mode."""
		rc = rcDevice()
		taught = self.keymapPath()
		if isfile(taught) and loadKeymap(rc, taught, taught=True):
			self.keymapSource = "taught"
			return self.screen.useKeymap(taught)
		profile = self.profileKeymap()
		if profile and loadKeymap(rc, profile, allProtocols=True):
			self.keymapSource = f"box profile {self.profile}"
			return self.screen.useKeymap(profile, auto=True)
		loadKeymap(rc)
		self.keymapSource = "none"
		return self.screen.useKeymap(None, auto=True)

	def localClock(self):
		"""Time zone and (if the clock is behind) the saved time of an Enigma2 slot."""
		for slot in self.slotOrder():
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
			self.loadRemote()
		except OSError as error:
			log(error)

	def bootMenu(self):
		once = self.startup.consumeOnce()
		if once == "menu":
			return "menu"
		default = once or self.startup.default()
		entries = self.entries()
		codes = [x[0] for x in entries]
		if default not in codes:
			default = codes[0]
		timeout = self.startup.timeout()
		if default == ANDROID:
			# Android stays until the box is switched off: without a countdown the boot menu,
			# and with it Enigma2, could not be reached any more.
			timeout = max(timeout, 5)
		if timeout == 0 and not once and bootable(default):
			return default
		try:
			self.openScreen()
		except OSError as error:
			# No picture (HDMI framebuffer missing): start the default slot.
			log(f"no screen, starting the default slot: {error}")
			return default if bootable(default) else self.startup.default()
		index = codes.index(default)
		labels = [x[1] for x in entries]
		screen = self.screen
		screen.section = 0
		deadline = monotonic() + timeout if timeout and bootable(default) else None

		def draw(index, left):
			body = f"Starting in {left} s" if left is not None else "Choose a system"
			hint = AUTO_HINT if screen.auto else AUTO_OFFER if screen.autoAllowed else ""
			screen.draw("Boot menu", labels, f"{body}\n{hint}" if hint else body, index, AUTO_KEYS if screen.auto else BOOT_KEYS)

		key, index = screen.choose(len(codes), index, draw, deadline, rounds=AUTO_ROUNDS)
		if key == "idle":  # auto mode by a stray key: start as without it
			return default if bootable(default) else "menu"
		if key in ("back", "left"):
			return "menu"
		return codes[index]

	def bootSlot(self, slot):
		record = self.startup.read(f"STARTUP_{slot}")
		# Enigma2 tells the running slot by this file (Tools/MultiBoot.py).
		writeText(join(self.bootRoot, "cmdline.txt"), record + "\n")
		umount(self.dataRoot)
		sync()
		umount(self.bootRoot)
		with open(join(RUN, "boot.env"), "w") as target:
			target.write(f"SLOT=linuxrootfs{slot}\nDATA={device(self.layout.data)}\nBOOT={device(self.layout.boot)}\n")
		return 0

	def startAndroid(self):
		"""Restart into the Android of the eMMC: the boot ROM must not find the SD card."""
		if not self.android:
			raise OSError("No Android found in the eMMC.")
		if mmcType(self.layout.disk) != "SD" or self.layout.disk == emmcDisk():
			raise OSError(f"{self.layout.disk} is no SD card")
		if self.screen:
			self.screen.notice("Starting Android", "Android starts from the internal eMMC and stays until the box is switched off. "
			                   "Back to Enigma2: unplug the power (also of a powered USB hub at the box) and plug it in again.", seconds=8)
			self.screen.progress("Starting Android")
		umount(self.dataRoot)
		sync()
		umount(self.bootRoot)
		sync()
		sdGoInactive(self.layout.disk)
		log("SD card inactive, restarting into Android")
		rebootTo("sd")
	# -- sections

	def sections(self, section=0):
		self.openScreen()
		count = len(self.HOME)
		screen = self.screen

		def draw(index, left):
			screen.section = index
			hint = AUTO_HINT if screen.auto else AUTO_OFFER if screen.autoAllowed else ""
			screen.ui.awsdHome(index, (f"{self.HOME[index]}\n\n{hint}" if hint else self.HOME[index]).encode())

		while True:
			key, section = screen.choose(count, section, draw, keys=("ok", "right"))
			if key in ("ok", "right"):
				try:
					result = self.operation(section)
				except (OSError, ValueError, KeyError, CalledProcessError, Stop) as error:
					log(error)
					self.screen.message("Operation stopped", str(error))
					continue
				if result is not None:
					return result

	def operation(self, section):
		screen = self.screen
		if section == 0:
			entries = [x for x in self.entries() if bootable(x[0])]
			if not entries:
				raise ValueError("No slot holds an Enigma2 image.")
			index = screen.menu("Start", [x[1] for x in entries])
			return None if index is None else entries[index][0]
		if section == 1:
			entries = [(s, slotInfo(self.dataRoot, s)) for s in SLOTS]
			if self.android:
				entries.append((ANDROID, "Android (internal eMMC)"))
			current = self.startup.default()
			labels = [(f"Slot {s}:  {info or 'empty'}" if s in SLOTS else info) + ("   (default)" if s == current else "") for s, info in entries]
			labels.append(f"Boot menu timeout: {self.startup.timeout()} s")
			index = screen.menu("Multiboot", labels, "OK on a slot makes it the default slot.")
			if index is None:
				return None
			if index == len(entries):
				choices = ["0 s (no menu; open it again with Enigma2 > Restart > Boot menu)"] + [f"{x} s" for x in TIMEOUTS[1:]]
				pick = screen.menu("Boot menu timeout", choices)
				if pick is not None:
					self.startup.setTimeout(TIMEOUTS[pick])
				return None
			slot, info = entries[index]
			if not info:
				raise ValueError(f"Slot {slot} is empty.")
			if slot == ANDROID:
				writeText(join(self.bootRoot, "STARTUP"), ANDROID_RECORD + "\n")
				screen.message("Default saved", "Android starts by default. The boot menu then always waits at least 5 s.")
				return None
			writeText(join(self.bootRoot, "STARTUP"), self.startup.read(f"STARTUP_{slot}") + "\n")
			screen.message("Default saved", f"Slot {slot} starts by default.")
			return None
		if section == 2:
			actions = ["Back", "Teach the remote control", "Forget the taught remote control"]
			action = screen.menu("Remote control", actions, f"In use: {self.keymapSource}.")
			if action == 1:
				self.learnRemote()
			elif action == 2:
				if not isfile(self.keymapPath()):
					screen.message("Remote control", "No remote control was taught on this SD card.")
				elif screen.confirm("Forget the remote control?", "The boot menu and Enigma2 in every slot use the remote control of the box profile again.", "Forget"):
					remove(self.keymapPath())
					sync()
					self.loadRemote()
					setWakeKeys([])
			return None
		if section == 3:
			try:
				writeDiagnostics(join(self.bootRoot, CARD, "diag-menu.txt"))
				sync()
			except OSError as error:
				log(f"diagnostics: {error}")
			screen.message("System information", self.systemInfo())
			return None
		if section == 4:
			action = screen.menu("Power", ["Back", "Restart", "Power off (the power key of the remote control starts the box)"])
			if action:
				return ("sd", "off")[action - 1]
			return None
		return None

	def systemInfo(self):
		emmc = emmcDisk()
		slots = ", ".join(f"{s}" for s in SLOTS if slotInfo(self.dataRoot, s)) or "none"
		lines = [
			f"Image: {RECEIVER}",
			f"Box profile: {self.profile or '?'}   Board: {deviceTreeModel() or '?'}",
			f"Kernel: {uname().release}",
			f"SD card: {diskSize(self.layout.disk)}   eMMC: {diskSize(emmc) + ' (read-only)' if emmc else 'none'}",
			f"Slots with Enigma2: {slots}   Default: {'Android' if self.startup.default() == ANDROID else f'slot {self.startup.default()}'}",
			f"Android in the eMMC: {'yes' if self.android else 'no'}",
			f"Remote control: {self.keymapSource}",
			f"Details for support: {CARD}/diag-menu.txt on the boot partition.",
		]
		return "\n".join(lines)

	def learnRemote(self):
		"""Teaches any infrared remote: one key after the other, no key skips it."""
		screen = self.screen
		tick = screen.ui.awsdTick
		rc = rcDevice()
		loadKeymap(rc)  # no keymap while teaching: every press only gives a scancode
		screen.useKeymap(None)  # and no auto mode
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
					            + ("OK skips this key, EXIT twice finishes." if exitScan is not None else f"{RCU_SKIPS_TO_FINISH} skipped keys in a row finish."),
					            0, "Press the key named above on the remote control")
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
				if finished or skippedInRow >= RCU_SKIPS_TO_FINISH:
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
				writeDiagnostics(join(self.bootRoot, CARD, "diag-menu.txt"))
				sync()
			except OSError as error:
				log(f"rcu-teach.log: {error}")
		path = self.keymapPath()
		if not learned:
			self.loadRemote()
			screen.notice("Nothing taught", "No key was received. The previous remote control setting is kept.")
			return
		writeText(path, keymapText(learned))
		sync()
		self.loadRemote()
		keys = {key for key, _ in learned.values()}
		missing = [x[4:] for x in RCU_REQUIRED if x not in keys]
		body = f"{len(learned)} keys saved on the SD card. The boot menu and Enigma2 in every slot use them."
		if "KEY_POWER" in keys and not powerKeyFrames(path):
			body += "\nPOWER is no NEC key: only the remote control of the box profile wakes the box after power off."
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
	ready = app.prepare()
	app.showProblems()
	if command == "menu" or not ready:
		choice = "menu"
	else:
		choice = app.bootMenu()
	while True:
		if choice == "menu":
			try:
				app.openScreen()
			except OSError as error:
				# No picture: the menu cannot be used, start the default slot.
				log(f"no screen: {error}")
				if not ready:
					raise
				choice = app.startup.default()
				continue
			choice = app.sections()
			continue
		if isinstance(choice, int):
			return app.bootSlot(choice)
		if choice in ("sd", "off"):
			umount(app.dataRoot)
			sync()
			umount(app.bootRoot)
			rebootTo(choice)
		if choice == ANDROID:
			try:
				app.startAndroid()
			except (OSError, CalledProcessError) as error:
				log(f"Android: {error}")
				app.remount()
				if app.screen:
					app.screen.notice("Android", str(error))
			choice = "menu"
			continue
		if choice == "learn":
			try:
				app.learnRemote()
			except OSError as error:
				log(error)
				app.screen.notice("Remote control", str(error))
			choice = app.bootMenu()
			continue
		choice = "menu"


if __name__ == "__main__":
	sysExit(main())
