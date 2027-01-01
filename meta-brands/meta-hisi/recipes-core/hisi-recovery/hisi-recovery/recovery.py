#!/usr/bin/python3
# SPDX-License-Identifier: GPL-3.0-only
#
# Recovery of the HiSilicon receivers, runs from RAM without the SD card.
#
#   recovery.py   menus on the TV and on the front display (this file)
#   web.py        the same in the browser
#   actions.py    what both can do, jobs.py: one at a time with its progress
#   disks.py      SD card, USB disks, boot image    emmc.py    Enigma2 in the eMMC, emmctable.py: its partitions
#   slots.py      slots of both                     images.py  search, install, back up
#   android.py    backup of Android
#
# The screens are those of OpenRecoveryManager (libhisi-recovery-ui.so of hisi-bootmenu), the structure follows
# wetek-recovery of meta-wetek.

from ctypes import CDLL, POINTER, c_char_p, c_int
from fcntl import ioctl
from glob import glob
from os import O_NONBLOCK, O_RDONLY, close, open as osOpen, read
from select import select
from struct import Struct
from time import monotonic, sleep

import disks
from actions import Actions, address, information
from android import FOLDER
from config import NAME
from disks import RecoveryError, sizeText
from images import newerBoot
from slots import slotName, slotText
from web import Access, serve

START, INSTALL, BACKUP, STORAGE, BROWSER, SYSTEM, POWER = range(7)
# name, character of the icon font (UI_ICON_* of ui.h), text
SECTIONS = (
	("Start", "\uf5fd", "Start one of the slots or Android."),
	("Install image", "\uf2db", "Install an Enigma2 image into a slot, from a USB stick, from the image server or from the browser."),
	("Back up", "\uf1cd", "Save a slot as an image to a USB stick, or the partitions of Android."),
	("Storage", "\uf1de", "Set up an SD card or the internal memory for Enigma2, or empty a slot."),
	("Browser access", "\uf12e", "Use this recovery with a PC, tablet or phone."),
	("System information", "\uf15c", "Receiver, network, slots and USB disks."),
	("Power", "\uf2f9", "Restart the receiver or switch it off."),
)
KEY_UP, KEY_DOWN, KEY_OK, KEY_BACK = 103, 108, 352, 158
SAME = {28: KEY_OK, 96: KEY_OK, 353: KEY_OK, 106: KEY_OK, 399: KEY_OK, 1: KEY_BACK, 174: KEY_BACK, 105: KEY_BACK, 402: KEY_UP, 403: KEY_DOWN}
FRONT_KEYS = "Hisi Front Panel Button Controls"
KEY_POWER = 116
LONG_PRESS = 0.8
EVIOCGNAME, EVIOCGKEY = 0x80404506, 0x80604518
KEYS_HOME = "ARROWS: Select   OK: Open"
KEYS_MENU = "ARROWS: Select   OK: Choose   BACK: Return"


class Home(Exception):
	"""Something was changed in the browser, the open menu may be out of date."""


class Keys:
	"""Remote control, USB keyboard and the only key at the receiver: short is down, long is OK."""

	event = Struct("@llHHi")

	def __init__(self):
		self.devices = {}
		self.pressed = 0.0

	def open(self):
		for path in glob("/dev/input/event*"):
			if path not in self.devices:
				try:
					fd = osOpen(path, O_RDONLY | O_NONBLOCK)
				except OSError:
					continue
				try:
					name = ioctl(fd, EVIOCGNAME, bytes(64)).split(b"\0")[0].decode(errors="replace")
				except OSError:
					name = ""
				self.devices[path] = fd, name == FRONT_KEYS

	def get(self, timeout):
		self.open()
		if self.pressed and monotonic() - self.pressed > LONG_PRESS:
			self.pressed = 0.0
			return KEY_OK
		fds = {fd: (path, front) for path, (fd, front) in self.devices.items()}
		for fd in select(list(fds), [], [], timeout)[0]:
			path, front = fds[fd]
			try:
				data = read(fd, self.event.size)
				if len(data) != self.event.size:
					raise OSError
			except OSError:
				close(self.devices.pop(path)[0])
				continue
			_, _, kind, code, value = self.event.unpack(data)
			if kind != 1:
				continue
			if front:
				if code == KEY_POWER and value == 1:
					self.pressed = monotonic()
				elif code == KEY_POWER and value == 0 and self.pressed:
					self.pressed = 0.0
					return KEY_DOWN
				continue
			code = SAME.get(code, code)
			if value == 1 or (value == 2 and code in (KEY_UP, KEY_DOWN)):
				return code
		return None

	def released(self, seconds=2.0, limit=30.0):
		"""Before a restart: with OK, Home or the key at the receiver the loader starts the recovery of Android,
		which resets Android to its factory settings without a question."""
		start = since = monotonic()
		while monotonic() - since < seconds and monotonic() - start < limit:
			for path in glob("/dev/input/event*"):
				try:
					fd = osOpen(path, O_RDONLY | O_NONBLOCK)
				except OSError:
					continue
				try:
					if any(ioctl(fd, EVIOCGKEY, bytes(96))):
						since = monotonic()
				except OSError:
					pass
				finally:
					close(fd)
			sleep(0.05)


class Recovery:
	def __init__(self, actions, access):
		self.actions, self.access = actions, access
		self.keys = Keys()
		self.section = 0
		self.status = ""
		self.seenJob = 0
		self.ui = CDLL("libhisi-recovery-ui.so")
		self.ui.recovery_open.argtypes = [c_char_p, POINTER(c_char_p), POINTER(c_char_p), c_int]
		self.ui.recovery_status.argtypes = [c_char_p]
		self.ui.recovery_home.argtypes = [c_int] + [c_char_p] * 4
		self.ui.recovery_menu.argtypes = [c_int, c_char_p, c_char_p, POINTER(c_char_p), c_int, c_int, c_char_p]
		self.ui.recovery_progress.argtypes = [c_int, c_char_p, c_char_p, c_int]
		mode = disks.readText("/run/hisi/videomode", "720p50")
		if not self.ui.recovery_open(mode.encode(), self.texts(x[0] for x in SECTIONS), self.texts(x[1] for x in SECTIONS), len(SECTIONS)):
			print("no picture on the TV", flush=True)

	@staticmethod
	def texts(items):
		items = [x.encode() for x in items]
		return (c_char_p * len(items))(*items)

	# --- screens ---------------------------------------------------------------

	def tick(self):
		self.ui.recovery_tick()
		status = f"{address() or 'No network'}\nPIN {self.access.pin}"
		if status != self.status:
			self.status = status
			self.ui.recovery_status(status.encode())
			return True
		return False

	def wait(self, timeout=0.2):
		"""A key, None without one, "draw" when the screen has to be drawn again."""
		changed = self.tick()
		job = self.actions.jobs.current
		if job and job.origin == "browser" and job.id != self.seenJob:
			self.watch(job)
			raise Home
		key = self.keys.get(timeout)
		return key or ("draw" if changed else None)

	def home(self):
		while True:
			name, _, text = SECTIONS[self.section]
			access = f"In the browser: http://{address()}   PIN: {self.access.pin}" if address() else "No network, connect a LAN cable to use a browser."
			self.ui.recovery_home(self.section, name.encode(), text.encode(), access.encode(), KEYS_HOME.encode())
			while (key := self.wait()) is None:
				pass
			if key in (KEY_UP, KEY_DOWN):
				self.section = (self.section + (1 if key == KEY_DOWN else -1)) % len(SECTIONS)
			elif key == KEY_OK:
				return self.section

	def choose(self, title, items, body="", initial=0):
		index = max(0, min(initial, len(items) - 1))
		options = self.texts(items)
		while True:
			self.ui.recovery_menu(self.section, title.encode(), body.encode(), options, len(items), index, KEYS_MENU.encode())
			while (key := self.wait()) is None:
				pass
			if key in (KEY_UP, KEY_DOWN):
				index = (index + (1 if key == KEY_DOWN else -1)) % len(items)
			elif key == KEY_OK:
				return index
			elif key == KEY_BACK:
				return None

	def confirm(self, title, action, body):
		return self.choose(title, ["Cancel", action], body) == 1

	def show(self, title, body, actions=()):
		return self.choose(title, ["Back", *actions], body)

	def watch(self, job):
		"""Until the end of a job. Those of the browser also show here how they ended."""
		self.seenJob = job.id
		drawn = None
		while not job.done:
			self.tick()
			self.keys.get(0.15)  # keys pressed meanwhile are not for the next menu
			title = job.title + ("  (browser)" if job.origin == "browser" else "")
			state = title, job.message, job.percent
			if state != drawn:
				drawn = state
				self.ui.recovery_progress(self.section, title.encode(), job.message.encode(), -1 if job.percent is None else min(100, job.percent))
		if job.origin == "browser" and (job.error or isinstance(job.result, str) and job.result):
			until = monotonic() + 20
			text = job.error or job.result
			self.ui.recovery_menu(self.section, job.title.encode(), text.encode(), self.texts(["Back"]), 1, 0, b"OK: Back")
			while monotonic() < until and self.keys.get(0.2) is None and self.actions.jobs.current is job:
				self.tick()

	def run(self, title, function, *args, **kwargs):
		job = self.actions.jobs.start(title, function, *args, **kwargs)
		self.watch(job)
		if job.error:
			raise RecoveryError(job.error)
		return job.result

	# --- sections --------------------------------------------------------------

	def refreshed(self):
		"""The state of the media, looked at again when a disk was plugged in or taken out."""
		if self.actions.changed():
			self.run(SECTIONS[self.section][0], self.actions.refresh)
		return self.actions.state

	def readySlots(self):
		"""The state with at least one medium that has slots, None if the user goes back."""
		state = self.refreshed()
		if state["slots"]:
			return state
		text = f"The SD card cannot be read: {state['cardError']}" if state["cardError"] else "There are no slots for Enigma2 yet."
		choices = self.setups(state)
		if not choices:
			raise RecoveryError(f"{text}\nInsert an SD card and try again.")
		index = self.show("Set up the storage first", text, [x[0] for x in choices])
		return self.actions.state if index and choices[index - 1][1]() else None

	def setups(self, state):
		"""(text, function) for every medium that can be set up"""
		choices = []
		if not state["emmc"]["problem"]:
			choices.append((f"Set up the internal memory ({'erases its slots' if state['emmc']['ready'] else 'beside Android'})", self.setUpEmmc))
		if state["card"]:
			choices.append(("Set up the SD card (erases it)", self.setUpCard))
		return choices

	@staticmethod
	def slotLine(slot):
		return f"{slotName(slot['medium'], slot['slot'])}: {slotText(slot)}" + ("   (selected)" if slot["selected"] else "")

	def start(self):
		state = self.refreshed()
		entries = [(self.slotLine(x), x) for x in state["slots"] if x["bootable"]]
		if state["android"]:
			entries.append(("Android, once", None))
		if not entries:
			raise RecoveryError("There is nothing to start yet. Install an image first.")
		initial = next((i for i, x in enumerate(entries) if x[1] and x[1]["selected"]), 0)
		index = self.choose("Start", [x[0] for x in entries], "The receiver restarts. A slot started here is also the one of the next starts.", initial)
		if index is None:
			return
		if slot := entries[index][1]:
			self.run("Start", self.actions.startSlot, slot["medium"], slot["slot"])
		else:
			self.run("Android", self.actions.startAndroid)

	def pickImage(self, state):
		"""source for actions.install(), name, version of the boot image"""
		entries = [(f"{x['name']}   ({x['device']}, {sizeText(x['size'])})", {"device": x["device"], "path": x["path"]}, x) for x in state["images"]]
		if state["upload"]:
			entries.insert(0, (f"{state['upload']['name']}   (from the browser)", {"upload": True}, state["upload"]))
		entries.append(("Image server ...", None, None))
		hint = "Put the ZIP file of the image on a USB stick with FAT32, or send it with the browser." if len(entries) == 1 else ""
		index = self.choose("Install image", [x[0] for x in entries], hint)
		if index is None:
			return None
		_, source, entry = entries[index]
		if source:
			return source, entry["name"], entry["boot"]
		text = self.run("Image server", self.actions.listOnline)
		if not self.actions.online:
			raise RecoveryError(text)
		index = self.choose("Image server", [f"{x['name']}   {sizeText(x['size']) if x['size'] else ''}" for x in self.actions.online])
		return None if index is None else ({"url": self.actions.online[index]["url"]}, self.actions.online[index]["name"], "")

	def install(self):
		state = self.readySlots()
		picked = self.pickImage(state) if state else None
		if not picked:
			return
		source, name, boot = picked
		likely = [i for i, x in enumerate(state["slots"]) if not x["used"]] + [i for i, x in enumerate(state["slots"]) if x["selected"]]
		index = self.choose("Into which slot?", [self.slotLine(x) for x in state["slots"]], name, likely[0] if likely else 0)
		if index is None:
			return
		slot = state["slots"][index]
		where = slot["medium"], slot["slot"]
		if slot["used"] and not self.confirm(f"Replace {slotName(*where)}?", "Replace", f"{slotText(slot)} with its settings is deleted.\nNew: {name}"):
			return
		newer = False
		if boot and newerBoot(boot):
			choice = self.choose("Newer boot image", [f"Keep {state['boot']}", f"Install {boot}"], "The image brings a newer boot image (kernel and boot menu) for the eMMC. All slots use it.")
			if choice is None:
				return
			newer = choice == 1
		text = self.run(f"Install into {slotName(*where)}", self.actions.install, source, *where, boot=newer)
		if self.choose("Image installed", ["Start it now", "Back"], text) == 0:
			self.run("Start", self.actions.startSlot, *where)

	def backup(self):
		state = self.refreshed()
		slots = [x for x in state["slots"] if x["bootable"]]
		if not slots and not state["androidSize"]:
			raise RecoveryError("There is nothing to save.")
		storage = [x for x in state["storage"] if x["writable"]]
		if not storage:
			raise RecoveryError("Plug in a USB stick with FAT32 or ext4 and try again.")
		entries = [self.slotLine(x) for x in slots]
		if state["androidSize"]:
			entries.append(f"Android without its apps and data   ({sizeText(state['androidSize'])})")
		index = self.choose("Back up", entries, "Install image writes a slot back. The backup of Android is only to keep, this recovery cannot write it back.")
		if index is None:
			return
		folder = "imagebackups" if index < len(slots) else FOLDER
		target = self.choose("Where to?", [f"{x['device']}   {x['label'] or x['type']}   {sizeText(x['free'])} free" for x in storage], f"The backup is written into the folder {folder}, nothing else changes.")
		if target is None:
			return
		if index == len(slots):
			self.show("Backup complete", self.run("Back up Android", self.actions.backupAndroid, storage[target]["device"]))
			return
		where = slots[index]["medium"], slots[index]["slot"]
		self.show("Backup complete", self.run(f"Back up {slotName(*where)}", self.actions.backup, *where, storage[target]["device"]))

	def storage(self):
		state = self.refreshed()
		card, internal = state["card"], state["emmc"]
		used = [x for x in state["slots"] if x["used"]]
		choices = self.setups(state)
		if not choices and not used:
			raise RecoveryError(f"{internal['problem']}\nThere is no SD card. Insert one and try again.")
		body = [internal["problem"] or f"Internal memory: {internal['error'] or (sizeText(internal['free']) + ' free' if internal['ready'] else 'not set up for Enigma2')}",
			"There is no SD card." if not card else f"SD card: {sizeText(card['size'])}, " + (f"{sizeText(card['free'])} free" if card["ready"] else state["cardError"] or "not set up for this receiver")]
		index = self.choose("Storage", [x[0] for x in choices] + [f"Empty {self.slotLine(x)}" for x in used], "\n".join(body))
		if index is None:
			return
		if index < len(choices):
			choices[index][1]()
			return
		slot = used[index - len(choices)]
		where = slot["medium"], slot["slot"]
		if self.confirm(f"Empty {slotName(*where)}?", "Delete", f"{slotText(slot)} with its settings is deleted. This cannot be undone."):
			self.show("Slot emptied", self.run(f"Empty {slotName(*where)}", self.actions.delete, *where))

	def loseSlots(self, medium, action):
		slots = [self.slotLine(x) for x in self.actions.state["slots"] if x["used"] and x["medium"] == medium]
		return not slots or self.confirm("Lose these slots?", action, "\n".join(slots))

	def setUpEmmc(self):
		internal = self.actions.state["emmc"]
		if internal["ready"]:
			text = "All slots in the internal memory are erased. Android and the SD card stay as they are."
		else:
			text = f"Enigma2 gets {sizeText(internal['size'])} of the internal memory, for four slots.\n" \
				"Android stays and can still be started, but it loses its apps, accounts and settings. It has 1 GB for them then.\n" \
				"The SD card is not touched. This cannot be undone here."
		if not self.confirm("Set up the internal memory?", "Erase and set up", text) or not self.loseSlots("emmc", "Erase the slots"):
			return False
		self.show("Internal memory set up", self.run("Set up the internal memory", self.actions.setUpEmmc))
		return True

	def setUpCard(self):
		state = self.actions.state
		card = state["card"]
		content = "\n".join(card["contents"]) or "The card has no partitions."
		if not self.confirm("Erase the SD card?", "Erase", f"SD card with {sizeText(card['size'])}:\n{content}\nEverything on it is deleted. This cannot be undone."):
			return False
		if not self.loseSlots("card", "Erase the SD card"):
			return False
		text = self.run("Set up the SD card", self.actions.setUpCard, card["id"])
		self.show("SD card set up", text)
		return True

	def browser(self):
		if not address():
			raise RecoveryError("There is no network. Connect the receiver with a LAN cable, the address appears here then.")
		self.show("Browser access", f"Open http://{address()}\n\nPIN: {self.access.pin}\n\nIt is valid until the recovery ends.")

	def system(self):
		self.refreshed()
		self.show("System information", information(self.actions.snapshot()))

	def power(self):
		index = self.choose("Power", ["Back", "Restart", "Switch off"])
		if index in (1, 2):
			self.run("Power", self.actions.power, index == 2)

	def loop(self):
		sections = (self.start, self.install, self.backup, self.storage, self.browser, self.system, self.power)
		while True:
			try:
				sections[self.home()]()
			except Home:
				continue
			except RecoveryError as error:
				try:
					self.show("Not possible", str(error))
				except Home:
					continue


def main():
	actions, access = Actions(), Access()
	recovery = Recovery(actions, access)
	actions.released = recovery.keys.released
	recovery.section = START
	try:
		serve(actions, access)
	except OSError as error:
		print(f"no browser access: {error}", flush=True)
	state = recovery.run(f"Recovery of the {NAME}", actions.refresh)
	# where most people want to go first
	if not any(x["bootable"] for x in state["slots"]):
		recovery.section = INSTALL if state["slots"] or state["card"] else STORAGE
	recovery.loop()


if __name__ == "__main__":
	main()
