# Boot splash for the WeTek vendor U-Boot from the distribution's splash
# artwork: 1920x1080 bottom-up RGB565 bitmap (BI_BITFIELDS), the format of the
# U-Boot frame buffer (display_bpp=16), as gtx-c21-assets/make-logo.py makes
# it for the GT Combo. The boot script shows it with "bmp display; bmp scale".
from argparse import ArgumentParser
from array import array
from struct import iter_unpack, pack
from sys import byteorder
from PIL.Image import Resampling, Transpose, open as openImage

WIDTH, HEIGHT = 1920, 1080


def splashBitmap(artwork):
	with openImage(artwork) as image:
		frame = image.convert("RGB").resize((WIDTH, HEIGHT), Resampling.LANCZOS).transpose(Transpose.FLIP_TOP_BOTTOM)
	colors = array("H", ((red >> 3) << 11 | (green >> 2) << 5 | (blue >> 3) for red, green, blue in iter_unpack("3B", frame.tobytes())))
	if byteorder != "little":
		colors.byteswap()
	pixels = colors.tobytes()
	offset = 14 + 40 + 12
	header = pack("<2sIHHI", b"BM", offset + len(pixels), 0, 0, offset)
	info = pack("<IiiHHIIiiII", 40, WIDTH, HEIGHT, 1, 16, 3, len(pixels), 2835, 2835, 0, 0)
	masks = pack("<III", 0xf800, 0x07e0, 0x001f)
	return header + info + masks + pixels


if __name__ == "__main__":
	parser = ArgumentParser(description="Build the WeTek U-Boot splash bitmap.")
	parser.add_argument("artwork")
	parser.add_argument("output")
	args = parser.parse_args()
	with open(args.output, "wb") as target:
		target.write(splashBitmap(args.artwork))
