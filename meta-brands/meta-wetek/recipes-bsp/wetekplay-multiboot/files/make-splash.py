# Splash of the WeTek Play from the splash artwork of the distribution: the
# bare pixels of the frame buffer (1280x720, blue green red alpha), which the
# kernel copies to the screen as soon as there is one (osd_main.c).
from argparse import ArgumentParser

from PIL.Image import Resampling, open as openImage

WIDTH, HEIGHT = 1280, 720


if __name__ == "__main__":
	parser = ArgumentParser(description="Build the splash of the WeTek Play.")
	parser.add_argument("artwork")
	parser.add_argument("output")
	args = parser.parse_args()
	with openImage(args.artwork) as image:
		frame = image.convert("RGB")
	if frame.size != (WIDTH, HEIGHT):
		frame = frame.resize((WIDTH, HEIGHT), Resampling.LANCZOS)
	frame.putalpha(255)
	with open(args.output, "wb") as target:
		target.write(frame.tobytes("raw", "BGRA"))
