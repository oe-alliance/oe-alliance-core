#!/usr/bin/env python3
"""
patch_nexus_truehd.py - TrueHD passthrough through the passthrough buffer of nxserver.

Problem: the audio DSP of the BCM7252S has no TrueHD decoder, so a TrueHD track
cannot go through the DVB audio device. The HDMI output of the driver can send
it (IEC 61937 high bit rate, the format DTS-HD MA goes out in): the playback
path below Nexus takes compressed data with 64 bits per sample for it. Nexus
never asks for that, it sets 16 bits for all compressed playback.

Fix, two instructions and the size of the buffer:
    NEXUS_AudioPlayback_Start: take the bits per sample of the caller for
    compressed data too            movne r2, #16  ->  ldrne r2, [rX, #8]
    nexus_simpleaudiodecoder_change_state_pb (the passthrough buffer of a simple
    audio decoder): 64 bits        mov r3, #16    ->  mov r3, #64
    NEXUS_AudioPlayback_Open without settings: a buffer of 512 KB. The default of
    128 KB lasts 43 ms at the 3 MB/s of this format, and the driver can keep a
    player waiting for longer than that: the sound then has gaps. The
    instructions for it take the place of those that write one channel and a
    threshold of 64 KB again: these defaults are in the settings already.

The only user of all three is the passthrough buffer, which exists when nxserver
is started with -enablePassthroughAudioPlayback. A player writes IEC 61937 bursts
to it. With the option and without
this patch the bursts would be played as noise, see truehd_passthrough in
vendor-driver-fixes.inc.

Usage:
    python3 patch_nexus_truehd.py nexus.ko            # changes the file
    python3 patch_nexus_truehd.py nexus.ko --check    # only report

Each place must be found exactly once with the instructions around it. Exit
status 3 means the driver is unsupported and nothing was written.
Pure Python 3 standard library.
"""
from argparse import ArgumentParser, RawDescriptionHelpFormatter
from hashlib import sha256
from struct import pack
from sys import exit

# For each place the instructions and what they become
DRIVERS = {
	'Vu+ Duo 4K Lite, GigaBlue UHD Quad 4K / UE 4K': (
		(
			(0xE5D53013, 0xE3530000, 0x05952008, 0x13A02010, 0xE3530000, 0xE58D2010),
			(0xE5D53013, 0xE3530000, 0x05952008, 0x15952008, 0xE3530000, 0xE58D2010),
		), (
			(0xE3A03010, 0xE58D3008, 0xE28DC014, 0xE5943E24),
			(0xE3A03040, 0xE58D3008, 0xE28DC014, 0xE5943E24),
		), (
			(0xE5963000, 0xE1A01005, 0xE28D2028, 0xE58D802C, 0xE58D3030, 0xE5963004, 0xE58D3034),
			(0xE5963000, 0xE1A01005, 0xE28D2028, 0xE28DC010, 0xE156000C, 0x03A03702, 0xE58D3030),
		),
	),
	'GigaBlue UHD Quad 4K Pro': (
		(
			(0xE5D73013, 0xE3530000, 0x05972008, 0x13A02010, 0xE3530000, 0xE58D2018),
			(0xE5D73013, 0xE3530000, 0x05972008, 0x15972008, 0xE3530000, 0xE58D2018),
		), (
			(0xE3A03010, 0xE58D3018, 0xE28DC024, 0xE5963E2C),
			(0xE3A03040, 0xE58D3018, 0xE28DC024, 0xE5963E2C),
		), (
			(0xE5963000, 0xE28D2030, 0xE1A01005, 0xE58D8034, 0xE58D3038, 0xE5963004, 0xE58D303C),
			(0xE5963000, 0xE28D2030, 0xE1A01005, 0xE28DC018, 0xE156000C, 0x03A03702, 0xE58D3038),
		),
	),
}


def code(words):
	return pack(f'<{len(words)}I', *words)


def main():
	parser = ArgumentParser(description=__doc__, formatter_class=RawDescriptionHelpFormatter)
	parser.add_argument('module')
	parser.add_argument('--check', action='store_true', help='report only, write nothing')
	args = parser.parse_args()

	with open(args.module, 'rb') as source:
		data = source.read()
	for name, sites in DRIVERS.items():
		sites = [(code(old), code(new)) for old, new in sites]
		found = [(data.count(old), data.count(new)) for old, new in sites]
		if found == [(0, 1)] * len(sites):
			print(f'{name}: already patched. Nothing to do.')
			return 0
		# an earlier version of this script changed only the first two
		if all(x in ((1, 0), (0, 1)) for x in found):
			break
	else:
		print('Unsupported driver: the instructions were not found, refusing to patch.')
		return 3
	print(f'{name}: patch can be applied.')
	if args.check:
		return 0
	print('sha256 before:', sha256(data).hexdigest())
	for old, new in sites:
		if old not in data:
			continue
		print(f'patched near file offset {data.index(old):#x}')
		data = data.replace(old, new)
	with open(args.module, 'wb') as destination:
		destination.write(data)
	print('sha256 after :', sha256(data).hexdigest())
	return 0


if __name__ == '__main__':
	exit(main())
