#!/usr/bin/python3
# SPDX-License-Identifier: GPL-3.0-only
"""Kernel log of a slot start, written to the data partition batch by batch.

If the box resets before Enigma2 runs, the vendor U-Boot starts Android and the kernel
log is gone. The boot menu adds this file to its diagnostics: it shows how far the
start came. init.sh opens the files, because /dev and the data partition leave the
initramfs at switch_root: fd 3 is the log file, fd 4 is /dev/kmsg, fd 5 a FIFO on
which this script reports that it no longer needs files of the initramfs.
"""
from os import close, fsync, read, set_blocking, write
from select import POLLIN, poll
from sys import argv
from time import monotonic

TARGET = 3
KMSG = 4
READY = 5


def line(record):
	"""'priority,sequence,microseconds,flags;text' (plus dictionary lines) -> '[s.us] text'."""
	header, _, text = record.partition(b";")
	fields = header.split(b",")
	try:
		stamp = int(fields[2])
	except (IndexError, ValueError):
		stamp = 0
	return b"[%5d.%06d] %s\n" % (stamp // 1000000, stamp % 1000000, text.split(b"\n")[0])


def main():
	seconds = float(argv[1]) if len(argv) > 1 else 240
	set_blocking(KMSG, False)
	waiter = poll()
	waiter.register(KMSG, POLLIN)
	end = monotonic() + seconds
	write(READY, b"ready\n")
	close(READY)
	try:
		while monotonic() < end:
			waiter.poll(500)
			lines = []
			while True:
				try:
					record = read(KMSG, 8192)
				except BlockingIOError:
					break
				except BrokenPipeError:  # records overwritten: the next read continues after them
					continue
				if not record:
					break
				lines.append(line(record))
			if lines:
				write(TARGET, b"".join(lines))
				fsync(TARGET)
	except OSError:
		pass  # read-only remount, full disk: stop quietly
	finally:
		close(TARGET)
		close(KMSG)


if __name__ == "__main__":
	main()
