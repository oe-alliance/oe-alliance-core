SUMMARY = "IR power key of amlx3sd boxes for the standby firmware"
DESCRIPTION = "amlx3sd_ir_wakeup.ko tells the standby firmware (BL30) one more \
infrared power key: the box then wakes from power off also with a remote taught \
on the box, not only with the original remote known to the bootloader. It binds \
to the device tree node coreelec,bl30_manager and offers \
/sys/devices/platform/bl30_manager/ir_power_key. On the S905Y5 and S905X5M it also sends the power \
keys of the original remote, which that firmware does not know. Nothing is written to \
the eMMC."
LICENSE = "GPL-2.0-only"
LIC_FILES_CHKSUM = "file://amlx3sd_ir_wakeup.c;beginline=1;endline=1;md5=fcab174c20ea2e2bc0be64b493708266"
COMPATIBLE_MACHINE = "^amlsd$"
PR = "r1"

SRC_URI = "file://amlx3sd_ir_wakeup.c file://Makefile"
S = "${UNPACKDIR}"

inherit module

MAKE_TARGETS = "modules"
EXTRA_OEMAKE += "-C ${STAGING_KERNEL_DIR} M=${S}"

# Kbuild leaves its module list next to the module, as in amlx3sd-dvb.
FILES:${PN} += "${nonarch_base_libdir}/modules/${KERNEL_VERSION}/extra/modules.order.*"
