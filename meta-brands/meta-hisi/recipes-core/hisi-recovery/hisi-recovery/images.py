# SPDX-License-Identifier: GPL-3.0-only
"""Enigma2 images: search, download, install into a slot, backup of a slot.

An image is a ZIP with MODEL/rootfs.tar.bz2, MODEL/kernel.bin (the boot image) and MODEL/imageversion, as
hisi-sdimage.bbclass and the image backup of Enigma2 make it. A backup of this recovery is one, too.
"""

from csv import reader as csvReader
from json import loads
from os import fsync, listdir, makedirs, remove, rename
from os.path import basename, exists, isdir, isfile, islink, join
from re import compile as regex, sub
from subprocess import DEVNULL, PIPE, Popen, run
from tempfile import TemporaryFile
from threading import Thread
from time import localtime, strftime
from urllib.error import HTTPError
from urllib.parse import parse_qs, unquote, urlsplit
from urllib.request import Request, urlopen
from zipfile import ZIP_STORED, BadZipFile, ZipFile, ZipInfo

from config import BOOT_LIMIT, IMAGE_LIST, MODEL
from disks import WRITABLE, RecoveryError, blkid, bootPartition, bootVersion, checkBootImage, enigmaInfo, freeBytes, \
	installedBootVersion, mounted, readDirect, readText, size, sizeText, slotInfo, startupLine, trimBootImage, usbPartitions, versionKey, \
	writeBootImage, writeFile
from slots import ready, selectSlot, slotName

FOLDERS = ("", "images", "downloaded_images", "imagebackups")
UNPACK = {"bz2": ["pbzip2", "-dc"], "gz": ["gzip", "-dc"], "xz": ["xz", "-dc"]}
ROOTFS = regex(rf"^(?:.*/)?{MODEL}/rootfs\.tar\.(bz2|gz|xz)$")
KERNEL = regex(rf"^(?:.*/)?{MODEL}/kernel\.bin$")
# not the images for a whole card, stick or eMMC
SLOT_IMAGE = regex(r"(?i)(_mmc|multiboot)\.zip$")
# a bz2 rootfs grows to about four times its size
GROWTH = 4.5
SPARE = 100 << 20
AGENT = {"User-Agent": "hisi-recovery"}


# --- search ------------------------------------------------------------------

def inspect(path):
	"""What an image has inside, RecoveryError if it is none of this receiver."""
	try:
		with ZipFile(path) as archive:
			rootfs = kernel = None
			for entry in archive.infolist():
				if ROOTFS.match(entry.filename):
					rootfs = entry
				elif KERNEL.match(entry.filename):
					kernel = entry
			if not rootfs:
				raise RecoveryError(f"This is no image for this receiver ({MODEL}/rootfs.tar.bz2 is missing).")
			version = ""
			if kernel:
				with archive.open(kernel) as source:
					version = bootVersion(source.read(32768))
			return {"rootfs": rootfs.filename, "size": rootfs.file_size, "kernel": kernel.filename if kernel else "", "boot": version}
	except (BadZipFile, EOFError, NotImplementedError) as error:
		raise RecoveryError("The ZIP file is damaged.") from error


def findImages(progress=None):
	"""USB partitions and the images on them."""
	storage, images = [], []
	for name in usbPartitions():
		values = blkid(name)
		kind = values.get("TYPE", "")
		entry = {"device": name, "label": values.get("LABEL", ""), "type": kind, "size": size(name), "free": 0, "writable": kind in WRITABLE, "error": ""}
		storage.append(entry)
		if progress:
			progress(f"Looking for images on {name}", None)
		try:
			with mounted(name) as medium:
				entry["free"] = freeBytes(medium)
				for folder in FOLDERS:
					directory = join(medium, folder)
					for file in sorted(listdir(directory)) if isdir(directory) else ():
						if not file.lower().endswith(".zip") or file.startswith(".") or not isfile(join(directory, file)):
							continue
						try:
							details = inspect(join(directory, file))
						except (RecoveryError, OSError):
							continue
						images.append({"device": name, "path": join(folder, file), "name": file, "size": details["size"], "boot": details["boot"]})
		except (RecoveryError, OSError) as error:
			entry["error"], entry["writable"] = str(error), False
	return storage, images


def listEntries(text):
	"""(name, address) of the lines "Name","URL" or Name URL of the image list."""
	entries = []
	for line in text.splitlines():
		line = line.strip()
		if not line or line.startswith("#"):
			continue
		if line.startswith('"'):
			fields = [x.strip() for x in next(csvReader([line]), [])]
		else:
			fields = line.rsplit(None, 1)
			fields[0] = fields[0].replace("_", " ")
		if len(fields) >= 2 and urlsplit(fields[1]).scheme in ("http", "https") and urlsplit(fields[1]).hostname:
			entries.append((fields[0], fields[1]))
	return entries


def openAtvFeed(url):
	"""The JSON list and the version behind .../openatv/8.0/current.php?open=<box>, the one Enigma2 reads, else None."""
	address = urlsplit(url)
	parts = address.path.strip("/").split("/")
	box = parse_qs(address.query).get("open", [""])[0]
	if len(parts) != 3 or parts[2] != "current.php" or not box or "/" in box:
		return None
	return f"{address.scheme}://{address.netloc}/{parts[0]}/json/{box}", parts[1]


def readUrl(url, limit):
	with urlopen(Request(url, headers=AGENT), timeout=20) as response:
		content = response.read(limit + 1)
	if len(content) > limit:
		raise RecoveryError("The list of images is too long.")
	return content.decode("utf-8-sig", errors="replace")


def onlineImages(progress):
	"""The images for a slot, by way of the list <box>/images in oe-alliance/bootmenu as on the Amlogic receivers.
	Empty as long as nobody has made one for this receiver."""
	progress("Reading the list of images", None)
	try:
		entries = listEntries(readUrl(IMAGE_LIST, 64 << 10))
	except HTTPError as error:
		if error.code == 404:
			return []
		raise
	images = []
	for distribution, url in entries:
		progress(f"Reading the images of {distribution}", None)
		feed = openAtvFeed(url)
		if not feed:  # one image
			images.append({"name": basename(unquote(urlsplit(url).path)) or distribution, "url": url, "category": distribution, "size": 0, "date": 0})
			continue
		try:
			content = loads(readUrl(feed[0], 8 << 20))
		except (OSError, ValueError) as error:  # the other distributions are still there
			print(f"{feed[0]}: {error}", flush=True)
			continue
		for category, files in content.items() if isinstance(content, dict) else ():
			if not str(category).startswith(feed[1]) or not isinstance(files, dict):
				continue
			for entry in files.values():
				name, link = basename(str(entry.get("name") or "")), str(entry.get("link") or "")
				if SLOT_IMAGE.search(name) and urlsplit(link).scheme in ("http", "https"):
					images.append({"name": name, "url": link, "category": distribution, "size": entry.get("size") or 0, "date": entry.get("date") or 0})
	return sorted(images, key=lambda x: (str(x.pop("date")), x["name"]), reverse=True)


def memoryFree():
	for line in readText("/proc/meminfo").splitlines():
		if line.startswith("MemAvailable:"):
			return int(line.split()[1]) << 10
	return 0


def checkMemory(needed):
	if memoryFree() < needed + (200 << 20):
		raise RecoveryError(f"Not enough memory for {sizeText(needed)}. Put the image on a USB stick.")


def download(url, target, progress):
	if urlsplit(url).scheme not in ("http", "https") or not urlsplit(url).hostname:
		raise RecoveryError("The address has to start with http:// or https://.")
	if not readText("/run/network/address"):
		raise RecoveryError("There is no network. Connect the receiver with a LAN cable.")
	progress("Connecting", None)
	with urlopen(Request(url, headers=AGENT), timeout=30) as response, open(target, "wb") as sink:
		total = int(response.headers.get("Content-Length") or 0)
		checkMemory(total)
		done = 0
		while block := response.read(1 << 18):
			sink.write(block)
			done += len(block)
			if not total and done % (32 << 20) < len(block):
				checkMemory(0)
			progress(f"Downloading, {sizeText(done)}", done * 100 // total if total else None)
	if total and done != total:
		raise RecoveryError("The download ended early.")
	return basename(unquote(urlsplit(url).path)) or "image.zip"


# --- install -----------------------------------------------------------------

def unpack(archive, member, target, progress):
	total = archive.getinfo(member).file_size
	done = 0
	with archive.open(member) as source, TemporaryFile() as errors:
		packer = Popen(UNPACK[member.rsplit(".", 1)[1]], stdin=PIPE, stdout=PIPE, stderr=errors)
		# owners, modes and file capabilities
		tar = Popen(["tar", "--numeric-owner", "--xattrs", "--xattrs-include=*", "--warning=no-xattr-write", "-xpf", "-", "-C", target],
			stdin=packer.stdout, stdout=DEVNULL, stderr=errors)
		packer.stdout.close()
		try:
			while block := source.read(1 << 19):
				packer.stdin.write(block)
				done += len(block)
				progress("Unpacking the image", 5 + done * 85 // max(total, 1))
			packer.stdin.close()
		except BrokenPipeError:
			pass
		finally:
			for process in (packer, tar):
				if process.stdin and not process.stdin.closed:
					try:
						process.stdin.close()
					except OSError:
						pass
		if tar.wait() | packer.wait():
			errors.seek(0)
			lines = errors.read().decode(errors="replace").strip().splitlines()
			full = any("No space left" in line for line in lines)
			raise RecoveryError("There is not enough space for the image." if full else f"The image cannot be unpacked: {lines[-1][:200] if lines else 'damaged file'}")


def erase(path):
	if exists(path):
		result = run(["rm", "-rf", path], capture_output=True, text=True)
		if result.returncode or exists(path):
			raise RecoveryError(f"{basename(path)} cannot be deleted.")


def checkRootfs(path):
	if not isdir(path) or not (isfile(join(path, "sbin/init")) or islink(join(path, "sbin/init"))):
		raise RecoveryError("The image has no system inside.")
	built = enigmaInfo(path).get("machinebuild", MODEL)
	if built != MODEL:
		raise RecoveryError(f"The image was built for {built}, not for this receiver.")


def installImage(path, medium, slot, progress, boot=False, select=True):
	"""Unpacks beside the old content, which stays when something fails and there is enough space."""
	details = inspect(path)
	bootName, rootName = ready(medium, slot)
	bootData = None
	with ZipFile(path) as archive:
		if boot and details["kernel"]:
			with archive.open(details["kernel"]) as source:  # a backup of Enigma2 has the whole partition
				bootData = trimBootImage(source.read(BOOT_LIMIT))
			checkBootImage(bootData)
		with mounted(rootName, writable=True) as root:
			target = join(root, f"linuxrootfs{slot}")
			fresh, old = target + ".new", target + ".old"
			progress("Preparing the slot", 2)
			for rest in (fresh, old) if exists(target) else (fresh,):
				erase(rest)
			if exists(old):  # interrupted between the two renames
				rename(old, target)
			needed = int(details["size"] * GROWTH) + SPARE
			if freeBytes(root) < needed:
				progress(f"Clearing slot {slot}", 3)
				erase(target)
			makedirs(fresh)
			try:
				unpack(archive, details["rootfs"], fresh, progress)
				checkRootfs(fresh)
				progress("Writing the rest", 91)
				run(["sync"], check=False)
			except BaseException:
				erase(fresh)
				raise
			if exists(target):
				rename(target, old)
			rename(fresh, target)
			info = slotInfo(root, slot)
			if exists(old):
				progress("Deleting the old content", 94)
				erase(old)
	with mounted(bootName, writable=True) as start:
		if f"linuxrootfs{slot} " not in readText(join(start, f"STARTUP_{slot}")) + " ":
			writeFile(join(start, f"STARTUP_{slot}"), startupLine(medium, slot))
	if select:
		selectSlot(medium, slot)
	text = f"{info['name']} is installed in {slotName(medium, slot)}."
	if bootData:
		writeBootImage(bootData, progress)
		text += f"\nThe boot image is now {details['boot']}."
	if not info.get("kernel", True):
		text += "\nThe image needs another kernel. Some of its drivers may not work."
	return text


def newerBoot(version):
	"""Whether the boot image of a package is newer than the installed one."""
	return versionKey(version) > versionKey(installedBootVersion()) > ()


def deleteSlot(medium, slot, progress):
	with mounted(ready(medium, slot)[1], writable=True) as slots:
		progress(f"Emptying {slotName(medium, slot)}", None)
		erase(join(slots, f"linuxrootfs{slot}"))
		makedirs(join(slots, f"linuxrootfs{slot}"))
	return f"The {slotName(medium, slot)} is empty."


# --- backup ------------------------------------------------------------------

def backupSlot(medium, slot, device, progress):
	with mounted(ready(medium, slot)[1]) as slots, mounted(device, writable=True) as stick:
		source = join(slots, f"linuxrootfs{slot}")
		info = slotInfo(slots, slot)
		if not info["bootable"]:
			raise RecoveryError(f"The {slotName(medium, slot)} is empty.")
		progress("Measuring the slot", None)
		total = int(run(["du", "-sk", source], capture_output=True, text=True).stdout.split()[0]) << 10
		if freeBytes(stick) < total // 2 + SPARE:
			raise RecoveryError(f"About {sizeText(total // 2)} free are needed on {device}.")
		name = sub(r"[^A-Za-z0-9.]+", "-", info["name"].lower())
		name = f"{name}-{MODEL}-{strftime('%Y%m%d-%H%M', localtime())}_backup_{slotName(medium, slot).lower().replace(' ', '')}_mmc.zip"
		folder = join(stick, "imagebackups")
		makedirs(folder, exist_ok=True)
		target = join(folder, name)
		try:
			with ZipFile(target + ".part", "w", ZIP_STORED) as archive:
				archive.writestr(f"{MODEL}/imageversion", f"{info['name']} {info['date']} {slotName(medium, slot)}\n")
				boot = bootPartition()
				if boot and (data := bootImage(boot)):
					archive.writestr(f"{MODEL}/kernel.bin", data)
				with archive.open(ZipInfo(f"{MODEL}/rootfs.tar.bz2", localtime()[:6]), "w", force_zip64=True) as sink:
					packed = packSlot(source, total, sink, progress)
			with open(target + ".part", "rb") as written:
				fsync(written.fileno())
			progress("Reading the backup back", 96)
			with ZipFile(target + ".part") as archive:
				if archive.testzip():
					raise RecoveryError("The backup reads back something else. Use another USB stick.")
			rename(target + ".part", target)
		except OSError as error:
			if exists(target + ".part"):
				remove(target + ".part")
			raise RecoveryError(f"The backup cannot be written: {error.strerror or error}.") from error
		except BaseException:
			if exists(target + ".part"):
				remove(target + ".part")
			raise
	return f"The backup of {slotName(medium, slot)} is on {device}, {sizeText(packed)}:\nimagebackups/{name}"


def bootImage(name):
	"""The boot image in the eMMC without the unused rest of its partition."""
	head = readDirect(name, 32768)
	if not bootVersion(head):
		return b""
	data = trimBootImage(readDirect(name, BOOT_LIMIT))
	try:
		checkBootImage(data)
	except RecoveryError:
		return b""
	return data


def packSlot(source, total, sink, progress):
	with TemporaryFile() as errors:
		tar = Popen(["tar", "--numeric-owner", "--xattrs", "--xattrs-include=*", "--one-file-system", "--checkpoint=200",
			"--checkpoint-action=echo=%u", "-cf", "-", "-C", source, "."], stdout=PIPE, stderr=PIPE)
		packer = Popen(["pbzip2", "-c", "-5"], stdin=tar.stdout, stdout=PIPE, stderr=errors)
		tar.stdout.close()
		done, messages = [0], []

		def follow():  # records of 10 KiB
			for line in tar.stderr:
				text = line.decode(errors="replace").strip()
				number = text.rsplit(" ", 1)[-1]
				if number.isdigit():
					done[0] = int(number) * 10240
				else:
					messages.append(text)

		reader = Thread(target=follow, daemon=True)
		reader.start()
		packed = 0
		try:
			while block := packer.stdout.read(1 << 18):
				sink.write(block)
				packed += len(block)
				progress("Saving the slot", min(95, done[0] * 95 // max(total, 1)))
		except BaseException:
			tar.kill()
			packer.kill()
			raise
		finally:
			codes = tar.wait(), packer.wait()
			reader.join(5)
		# 1: a file changed while it was read, sockets
		if codes[0] > 1 or codes[1]:
			raise RecoveryError(f"The slot cannot be saved: {messages[-1][:200] if messages else 'pbzip2 failed'}")
	return packed


def copyUpload(source, target, length, progress):
	checkMemory(length)
	left = length
	with open(target, "wb") as sink:
		while left:
			block = source.read(min(left, 1 << 18))
			if not block:
				raise RecoveryError("The upload ended early.")
			sink.write(block)
			left -= len(block)
			progress("Receiving the image", (length - left) * 100 // length)
