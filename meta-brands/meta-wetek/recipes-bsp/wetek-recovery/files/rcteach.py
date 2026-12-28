# SPDX-License-Identifier: GPL-3.0-only
#
# Teaches infrared remotes in the recovery of the WeTek Play2 and Hub. The
# keys go to rc_keymap.toml on the boot partition (WETEKBOOT) of the SD card
# and of an Enigma2 eMMC; the recovery and Enigma2 in every slot
# (wetek-ir-keymap) load them on top of the remote of the box, which keeps
# working. Taken from amlx3sd.py (meta-amlogic).

from fcntl import ioctl
from glob import glob
from os import O_NONBLOCK, O_RDONLY, close, fsync, open as osOpen, read, rename
from os.path import basename, isfile, join
from select import select
from struct import Struct, iter_unpack, pack
from subprocess import run
from time import monotonic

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
RCU_WAIT, RCU_SKIPS_TO_FINISH, RCU_FINISH_WINDOW = 10, 8, 3.0
DECODERS = ("nec", "rc5", "rc6", "sony", "jvc", "sanyo", "sharp", "rcmm", "xmp")
# The remotes of the boxes: scancode without the key -> OK, BACK. They are not
# taught again, their OK and BACK steer the teaching.
BOX_REMOTES = {0x5e5f: (0x47, 0x61), 0x77: (0xf8, 0xf9)}


def rcDevice():
	# USB tuners bring receivers of their own
	for path in sorted(glob("/sys/class/rc/rc*")):
		try:
			with open(join(path, "uevent")) as source:
				if "DRV_NAME=meson-ir" in source.read():
					return basename(path)
		except OSError:
			continue
	raise OSError("No infrared receiver found (meson-ir).")


def lircDevice(rc):
	for path in sorted(glob(f"/sys/class/rc/{rc}/lirc*")):
		return join("/dev", basename(path))
	raise OSError(f"{rc} has no LIRC device.")


def loadDecoders():
	for name in DECODERS:
		run(["modprobe", f"ir-{name}-decoder"], capture_output=True)


def loadKeymap(path):
	# Adds the taught keys to the table of the box
	rc = rcDevice()
	loadDecoders()
	result = run(["ir-keytable", "-s", rc, "-w", path], capture_output=True, text=True)
	if result.returncode:
		raise OSError(f"The taught remote control cannot be loaded: {(result.stderr or result.stdout).strip()[:200]}")
	# ir-keytable leaves only the protocols of the file on
	with open(f"/sys/class/rc/{rc}/protocols", "w") as sink:
		sink.write("+nec")


def keymapText(learned):
	"""learned: {scancode: (key, rc_proto)} -> ir-keytable TOML, one table per protocol."""
	groups = {}
	for scan, (key, proto) in learned.items():
		groups.setdefault(RC_PROTOCOLS.get(proto, ("nec", None)), []).append((scan, key))
	lines = ["# Taught on the box: Recovery > Remote control", ""]
	for (protocol, variant), keys in sorted(groups.items(), key=lambda x: (x[0][0], x[0][1] or "")):
		lines += ["[[protocols]]", 'name = "wetek_user"', f'protocol = "{protocol}"']
		if variant:
			lines.append(f'variant = "{variant}"')
		lines += ["", "[protocols.scancodes]"]
		lines += [f'0x{scan:x} = "{key}"' for scan, key in sorted(keys)]
		lines.append("")
	return "\n".join(lines)


def necFrame(scan, variant):
	"""32-bit frame of the IR decoder: address, its inverse or a second address
	byte (necx), command, inverse command; least significant byte first."""
	if variant == "nec32":
		return int.from_bytes(scan.to_bytes(4, "big"), "little")
	command = scan & 0xff
	if variant == "nec":
		address, second = scan >> 8 & 0xff, ~(scan >> 8) & 0xff
	else:
		address, second = scan >> 16 & 0xff, scan >> 8 & 0xff
	return (~command & 0xff) << 24 | command << 16 | second << 8 | address


def menuKeys(text):
	"""The keys of the boot menu (rckeys), up to six NEC frames; "" without any."""
	frames, variant = {}, None
	for line in text.splitlines():
		if line.startswith("[[protocols]]"):
			variant = None
		elif line.startswith("variant = "):
			variant = line.split('"')[1]
		elif line.startswith("0x") and variant in ("nec", "necx", "nec32"):
			scan, key = line.split(" = ")
			frames[key.strip('"')] = f"{necFrame(int(scan, 16), variant):x}"
	keys = [frames.get(x, "0") for x in ("KEY_UP", "KEY_DOWN", "KEY_LEFT", "KEY_RIGHT", "KEY_OK", "KEY_EXIT")]
	return ",".join(keys) if any(x != "0" for x in keys) else ""


def readText(path):
	try:
		with open(path) as source:
			return source.read()
	except OSError:
		return ""


def menuKeysSaved(directory, value):
	return [x[7:] for x in readText(join(directory, "settings.txt")).splitlines() if x.startswith("rckeys=")] == ([value] if value else [])


def saveMenuKeys(directory, value):
	"""rckeys= in settings.txt, which the boot scripts import; "" removes it."""
	path = join(directory, "settings.txt")
	lines = [x for x in readText(path).splitlines() if not x.startswith("rckeys=")]
	if value:
		lines.append(f"rckeys={value}")
	with open(path + ".new", "w") as sink:
		sink.write("\n".join(lines) + "\n")
		sink.flush()
		fsync(sink.fileno())
	rename(path + ".new", path)


def saveKeymap(directory, text):
	path = join(directory, KEYMAP)
	with open(path + ".new", "w") as sink:
		sink.write(text)
		sink.flush()
		fsync(sink.fileno())
	rename(path + ".new", path)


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
			print(f"LIRC mode2 not available: {error}", flush=True)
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


def teach(draw, tick, reader=None):
	"""Teaches one key after the other: {scancode: (key, rc_proto)}, skipped labels.
	draw(line, body) shows the current step."""
	if reader is None:
		rc = rcDevice()
		loadDecoders()
		run(["ir-keytable", "-s", rc, "-p", "all"], capture_output=True)
		reader = LircReader(lircDevice(rc), tick)
	learned, skipped, skippedInRow = {}, [], 0
	last = "Point the remote control at the box. Press each key once."
	# The key just taught: its own retransmissions are not the next key.
	ignoreScan, ignoreUntil, finishUntil, finished = None, 0.0, 0.0, False
	okScan = exitScan = None
	try:
		for number, (key, label) in enumerate(RCU_KEYS, 1):
			note = ""
			deadline = monotonic() + RCU_WAIT
			while True:
				left = deadline - monotonic()
				if left <= 0:
					skippedInRow += 1
					skipped.append(label)
					last = f"{label}: skipped"
					break
				draw(f"{number} / {len(RCU_KEYS)}:  {label}",
					f"Press {label}.   Skipped in {int(left + 0.99)} s.\n{last}{note}\n"
					f"Taught {len(learned)}, skipped {len(skipped)}. OK skips this key, BACK or EXIT twice finishes.")
				pressed = reader.next(min(1.0, left))
				if pressed is None:
					continue
				now = monotonic()
				if pressed[0] == "lost":
					note = f"\nSignal received but not recognized. Press {label} again."
					deadline = now + RCU_WAIT
					continue
				_, scan, proto = pressed
				if scan == ignoreScan and now < ignoreUntil:
					ignoreUntil = now + 0.3
					continue
				ignoreScan, ignoreUntil = scan, now + 0.3
				box = BOX_REMOTES.get(scan >> 8) if proto in (9, 10) else None
				if scan == okScan or box and scan & 0xff == box[0]:
					skipped.append(label)
					skippedInRow = 0
					last = f"{label}: skipped with OK"
					break
				if scan == exitScan or box and scan & 0xff == box[1]:
					if now < finishUntil:
						finished = True
						break
					finishUntil = now + RCU_FINISH_WINDOW
					note = f"\nPress it again to finish teaching, or press {label}."
					continue
				if box:
					note = f"\nThat is the remote of the box, it works already. Press {label} on the other one."
					deadline = now + RCU_WAIT
					continue
				if scan in learned:
					note = f"\nThat key is already {learned[scan][0][4:]}. Press {label}."
					deadline = now + RCU_WAIT
					continue
				learned[scan] = (key, proto)
				if key == "KEY_EXIT":
					exitScan = scan
				elif key == "KEY_OK":
					okScan = scan
				skippedInRow = 0
				last = f"OK: {label} taught  ({protocolName(proto)} 0x{scan:x})"
				break
			if finished or skippedInRow >= RCU_SKIPS_TO_FINISH:
				break
	finally:
		reader.close()
	return learned, skipped
