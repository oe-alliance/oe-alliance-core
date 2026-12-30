# SPDX-License-Identifier: GPL-3.0-only
"""The partition table of the eMMC, a part of the kernel command line in the environment of the loader.

Without a valid environment the receiver does not start any more, not even the recovery of Android. So the change is
one write of one sector, and the CRC in another sector stays right: both states are valid, there is nothing between.
The new table is longer. Its place comes from bootargs_512M, a variable for receivers with 512 MB of RAM, and four
bytes in it keep the CRC.
"""

from struct import pack, unpack_from
from zlib import crc32

SECTOR = 512
ENV_SIZE = 0x10000
FACTORY = b"82M(eonuser),-(userdata) "
ENIGMA2 = b"82M(eonuser),1024M(userdata),-(enigma2) "
SPARE = b"\0bootargs_512M=mem=512M mmz=ddr,0,0,32M vmalloc=500M\0"
SPARE_NAME = b"\0spare="


def valid(env):
	return len(env) == ENV_SIZE and unpack_from("<I", env)[0] == crc32(env[4:])


def table(env):
	"""FACTORY, ENIGMA2 or None for something unknown. Nothing is ever written to an unknown one."""
	if not valid(env):
		return None
	found = [x for x in (FACTORY, ENIGMA2) if env.count(x) == 1]
	if len(found) != 1 or env.count(b"blkdevparts=mmcblk0:1M(fastboot),1M(bootargs),20M(recovery),") != 1:
		return None
	return found[0]


def bridge(after, wanted):
	"""For the CRC of data + four bytes + after to be the wanted one, the bytes are this number ^ the CRC of data."""
	codes = [crc32(bytes((i,)), 0xFFFFFFFF) ^ 0xFFFFFFFF for i in range(256)]
	back = {code >> 24: i for i, code in enumerate(codes)}

	def undo(state, data):
		for byte in reversed(data):
			i = back[state >> 24]
			state = (state ^ codes[i]) << 8 | i ^ byte
		return state

	return undo(undo(wanted ^ 0xFFFFFFFF, after), bytes(4)) ^ 0xFFFFFFFF


def forEnigma2(env):
	"""The environment with the partition enigma2, ValueError if it cannot be done in one sector."""
	if table(env) != FACTORY or env.count(SPARE) != 1:
		raise ValueError("The start settings are not those of the factory.")
	start, spare = env.index(FACTORY), env.index(SPARE)
	tail = env[start + len(FACTORY):spare]
	room = len(SPARE) - 1 - len(SPARE_NAME) - (len(ENIGMA2) - len(FACTORY)) - 4
	before, after = env[4:start] + ENIGMA2 + tail + SPARE_NAME, env[spare + len(SPARE) - 1:]
	target, crc = bridge(after, unpack_from("<I", env)[0]), crc32(before)
	for number in range(100000):
		fill = str(number).rjust(room, "-").encode()
		four = pack("<I", target ^ crc32(fill, crc))
		if all(32 < x < 127 for x in four):
			return checked(env, env[:4] + before + fill + four + after, ENIGMA2)
	raise ValueError("The new table does not fit into the start settings.")


def forFactory(env):
	"""The way back, every byte as before."""
	start, spare = env.find(ENIGMA2), env.find(SPARE_NAME)
	if table(env) != ENIGMA2 or spare < start:
		raise ValueError("The start settings are not those with Enigma2.")
	end = env.index(b"\0", spare + 1)
	return checked(env, env[:start] + FACTORY + env[start + len(ENIGMA2):spare] + SPARE + env[end + 1:], FACTORY)


def checked(old, new, wanted):
	if table(new) != wanted or new[:4] != old[:4] or len(changedSectors(old, new)) != 1:
		raise ValueError("The new start settings would not be valid.")
	return new


def changedSectors(old, new):
	"""Their numbers"""
	return [i // SECTOR for i in range(0, ENV_SIZE, SECTOR) if old[i:i + SECTOR] != new[i:i + SECTOR]]
