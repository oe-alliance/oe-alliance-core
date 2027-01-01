# SPDX-License-Identifier: GPL-3.0-only
"""What the recovery can do, the same for TV and browser."""

from glob import glob
from os import makedirs, uname
from os.path import exists, isfile, join
from subprocess import run
from tempfile import TemporaryDirectory
from threading import Lock

import android
import disks
import emmc
import images
import slots
from config import MODEL, NAME
from disks import EMMC, RecoveryError, mounted
from jobs import Jobs
from slots import slotName, slotText

UPLOADS = "/tmp/upload"


class Actions:
	def __init__(self):
		self.jobs = Jobs()
		self.jobs.finished = self.refresh
		self.state = {}
		self.stateLock = Lock()
		self.online = []
		self.released = lambda: None  # waits until no key is pressed, set by recovery.py
		self.version = disks.readText("/etc/hisi-recovery-version", "?")

	# --- state ---------------------------------------------------------------

	def devices(self):
		return sorted((path, disks.readText(f"{path}/size")) for path in glob("/sys/class/block/sd*") + glob("/sys/class/block/mmcblk*"))

	def refresh(self, progress=lambda message, percent=None: None):
		progress("Looking at the media")
		state = {"card": None, "cardError": "", "slots": []}
		with disks.lock:
			self.seen = self.devices()
			state["emmc"] = self.lookEmmc(state["slots"])
			disk = disks.sdDisk()
			if disk:
				state["card"] = {"id": disks.sdIdentity(disk), "size": disks.size(disk), "ready": False, "free": 0, "contents": disks.cardContents(disk)}
				try:
					found, state["card"]["free"], started = slots.look("card")
					# a card of a camera has a FAT, too
					state["card"]["ready"] = started or any(x["used"] for x in found)
					if state["card"]["ready"]:
						state["slots"] += found
				except (RecoveryError, OSError) as error:
					state["cardError"] = str(error)
			slots.selectOne(state["slots"], state["emmc"]["sdFirst"])
			state["storage"], state["images"] = images.findImages(progress)
			state["upload"] = self.uploaded()
			state["android"] = exists(EMMC) and run(["sh", EMMC, "android-possible"], capture_output=True).returncode == 0
			state["androidSize"] = android.needed()
			state["boot"] = disks.installedBootVersion()
		with self.stateLock:
			self.state = state
		return state

	def lookEmmc(self, found):
		state = {"ready": False, "problem": emmc.problem(), "error": "", "free": 0, "size": 0, "sdFirst": True}
		if not state["problem"]:
			state["size"] = disks.size(emmc.emmcDisk()) - emmc.EMMC_SLOTS[1] * emmc.SECTOR
			try:
				own, state["free"], _ = slots.look("emmc")
				state["ready"] = bool(own)
				found += own
				state["sdFirst"] = slots.sdFirst()
			except (RecoveryError, OSError) as error:
				state["error"] = str(error)
		return state

	def changed(self):
		return self.devices() != getattr(self, "seen", None)

	def snapshot(self):
		with self.stateLock:
			state = dict(self.state)
		state.update(receiver=NAME, version=self.version, address=address(), synchronised=exists("/run/network/synchronised"),
			online=self.online, job=self.jobs.current.state() if self.jobs.current else None)
		return state

	# --- images --------------------------------------------------------------

	def uploaded(self):
		path = join(UPLOADS, "image.zip")
		if not isfile(path):
			return None
		try:
			details = images.inspect(path)
		except (RecoveryError, OSError):
			return None
		return {"name": disks.readText(join(UPLOADS, "name"), "image.zip"), "size": details["size"], "boot": details["boot"]}

	def upload(self, source, length, name, progress):
		makedirs(UPLOADS, exist_ok=True)
		path = join(UPLOADS, "image.zip")
		images.erase(path)
		try:
			images.copyUpload(source, path, length, progress)
			images.inspect(path)
		except BaseException:
			images.erase(path)
			raise
		disks.writeFile(join(UPLOADS, "name"), name.encode("ascii", "replace").decode())
		return f"{name} is here. Choose a slot to install it."

	def listOnline(self, progress):
		self.online = images.onlineImages(progress)
		return f"{len(self.online)} images found." if self.online else f"The server has no images for the {NAME} yet."

	def install(self, source, medium, slot, progress, boot=False):
		"""source: {"device", "path"} on USB, {"url"} of the image list or {"upload"}"""
		if source.get("url"):
			if source["url"] not in [x["url"] for x in self.online]:
				raise RecoveryError("The image is not in the list of the image server. Search there again.")
			with TemporaryDirectory(dir="/tmp", prefix="image-") as folder:
				path = join(folder, "image.zip")
				images.download(source["url"], path, progress)
				return images.installImage(path, medium, slot, progress, boot=boot)
		if source.get("upload"):
			path = join(UPLOADS, "image.zip")
			text = images.installImage(path, medium, slot, progress, boot=boot)
			images.erase(path)
			return text
		known = next((x for x in self.state.get("images", ()) if x["device"] == source.get("device") and x["path"] == source.get("path")), None)
		if not known:
			raise RecoveryError("The image is not there any more.")
		with mounted(known["device"]) as stick:
			return images.installImage(join(stick, known["path"]), medium, slot, progress, boot=boot)

	def backup(self, medium, slot, device, progress):
		return images.backupSlot(medium, slot, device, progress)

	def backupAndroid(self, device, progress):
		return android.backup(device, progress)

	def delete(self, medium, slot, progress):
		return images.deleteSlot(medium, slot, progress)

	def setUpCard(self, identity, progress):
		return disks.setUpCard(identity, progress)

	def setUpEmmc(self, progress):
		return emmc.setUp(progress)

	# --- start ---------------------------------------------------------------

	def startSlot(self, medium, slot, progress):
		progress(f"Starting {slotName(medium, slot)}")
		with disks.lock:
			slots.selectSlot(medium, slot)
			self.released()
			restart()

	def startAndroid(self, progress):
		progress("Android is starting.\n\nDo not press any key until Android is on the screen.")
		with disks.lock:
			self.released()
			result = run(["sh", EMMC, "android"], capture_output=True, text=True)
		raise RecoveryError(result.stdout.strip() or "Android cannot be started.")

	def power(self, off, progress):
		progress("Switching off" if off else "Restarting")
		with disks.lock:
			self.released()
			restart(off)


def restart(off=False):
	run(["sync"], check=False)
	run(["busybox", "poweroff" if off else "reboot", "-f"], check=False)


def address():
	return disks.readText("/run/network/address")


def information(state):
	card, internal = state.get("card"), state.get("emmc") or {}
	lines = [f"{NAME} ({MODEL}), Linux {uname().release}", f"Recovery {state['version']}, boot image {state.get('boot') or 'unknown'}",
		f"Network: {state['address'] or 'no address, connect a LAN cable'}",
		f"SD card: {disks.sizeText(card['size']) + ', ' + ('ready, ' + disks.sizeText(card['free']) + ' free' if card['ready'] else 'not set up') if card else 'none'}",
		f"Internal memory: {'ready, ' + disks.sizeText(internal['free']) + ' free' if internal.get('ready') else internal.get('error') or 'not set up'}"]
	lines += [f"{slotName(x['medium'], x['slot'])}: {slotText(x)}" for x in state.get("slots", ()) if x["used"]]
	lines += [f"USB {x['device']}: {x['label'] or x['type'] or 'unknown'}, {disks.sizeText(x['size'])}" + (f" ({x['error']})" if x["error"] else "") for x in state.get("storage", ())]
	return "\n".join(lines)
