# Linux with up to four slots (linuxrootfs1..4) on an SD card, or in the partition "enigma2" of the eMMC that the
# recovery sets up. The image itself never writes the other partitions of the eMMC.
IMAGE_CLASSES += "hisi-sdimage"
IMAGE_FSTYPES = "tar.bz2"
# the partition with the slots in the eMMC, ofgwrite never writes the others: they belong to Android
OFGWRITE_SLOTS_PARTITION = "enigma2"
# never offer the internal eMMC and the boot card for recordings
MTD_BLACK = "mmcblk"

# LAN and SSH also in the shell image.
MACHINE_ESSENTIAL_EXTRA_RDEPENDS += "dropbear init-ifupdown"
# name for the partition with the STARTUP files
MACHINE_ESSENTIAL_EXTRA_RDEPENDS += "hisi-multiboot"
# to enlarge the slot partition to the size of the card, see README.md
MACHINE_ESSENTIAL_EXTRA_RDEPENDS += "util-linux-sfdisk util-linux-partx e2fsprogs-resize2fs"
