SUMMARY = "TrueHD passthrough for Vu+ 4K receivers with dvb_base.ko"
DESCRIPTION = "Kernel module with the device /dev/truehd_hbr, to which a player \
writes TrueHD and Dolby Atmos for HDMI, as IEC 61937 bursts. \
It works on top of the vendor's driver, whose files stay unchanged, and refuses \
to load on a driver it does not know. vuplus-platform-util loads it."
SECTION = "kernel/modules"
LICENSE = "GPL-2.0-only"
LIC_FILES_CHKSUM = "file://${COMMON_LICENSE_DIR}/GPL-2.0-only;md5=801f80980d171dd6425610833a22dbe6"

PR = "r1"

COMPATIBLE_MACHINE = "^(vusolo4k|vuuno4k|vuuno4kse|vuzero4k|vuultimo4k|vuduo4k|vuduo4kse)$"
PACKAGE_ARCH = "${MACHINE_ARCH}"

SRC_URI = "file://truehd_hbr.c file://Makefile"
S = "${UNPACKDIR}"

inherit module

MAKE_TARGETS = "modules"
EXTRA_OEMAKE += "-C ${STAGING_KERNEL_DIR} M=${S}"
