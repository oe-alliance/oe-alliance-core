#!/usr/bin/env python3
# Packs a boot script for the WeTek U-Boot of 2016 (Hub): its autoscr prints
# the whole script through a buffer of about 500 bytes before it runs it. A
# longer script overwrites the global data behind the stack, the first
# command ends in a synchronous abort and the box restarts for ever
# (25.12.2026, serial log and printf of that U-Boot).
#
# So the script image holds one short command. It imports the lines of the
# script as variables from the same file, OFFSET bytes behind its start in
# memory, and runs them one by one, as cfgload runs boot.ini on the Play2.
#
#   make-shortscript.py <script> <output> <image name> <address autoscr loads it to>
from binascii import crc32
from struct import pack
from sys import argv

OFFSET = 0x2000
IMPORT_SIZE = 0x10000
SHORT = 300


def variables(script):
	lines = [x for x in script.splitlines() if x.strip() and not x.lstrip().startswith("#")]
	if any("\\" in x or not x.isascii() for x in lines):
		raise ValueError("env import eats backslashes, the boot script has none so far")
	names = [f"wb{n:03d}" for n in range(1, len(lines) + 1)]
	return "".join(f"{n}={x}\n" for n, x in zip(names, lines)) + "wetek_boot=" + "; ".join(f"run {n}" for n in names) + "\n"


def scriptImage(command, name):
	# legacy uImage: Linux, arm64, script, not compressed; the data starts
	# with the list of the sizes
	data = pack(">II", len(command), 0) + command
	header = pack(">IIIIIIIBBBB32s", 0x27051956, 0, 0, len(data), 0, 0, crc32(data), 5, 22, 6, 0, name.encode()[:31])
	return header[:4] + pack(">I", crc32(header)) + header[8:] + data


def pack_script(script, name, address):
	command = f"env import -t 0x{address + OFFSET:x} 0x{IMPORT_SIZE:x}; run wetek_boot\n".encode()
	image = scriptImage(command, name)
	text = variables(script).encode()
	if len(command) > SHORT or len(image) > OFFSET or len(text) >= IMPORT_SIZE:
		raise ValueError("the boot script does not fit")
	# the import ends at the first NUL
	return image.ljust(OFFSET, b"\0") + text + bytes(4096 - len(text) % 4096)


if __name__ == "__main__":
	with open(argv[1]) as source:
		image = pack_script(source.read(), argv[3], int(argv[4], 0))
	with open(argv[2], "wb") as sink:
		sink.write(image)
