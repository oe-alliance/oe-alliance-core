SUMMARY = "Multiboot support for WeTek receivers: slot initramfs init and slot detection"
DESCRIPTION = "wetek-slot-init is the /init of the slot initramfs in kernel.bin: \
it mounts the root partition and starts the slot directory (rootsubdir). \
wetek-multiboot tells Enigma2 the running slot (cmdline.txt) on the boot partition. \
wetek-bootsync copies the boot files of an eMMC installation into the raw \
eMMC boot area that U-Boot reads."
LICENSE = "MIT"
LIC_FILES_CHKSUM = "file://${COMMON_LICENSE_DIR}/MIT;md5=0835ade698e0bcf8506ecda2f7b4f302"
COMPATIBLE_MACHINE = "^wetek-gxbb$"
PACKAGE_ARCH = "${MACHINE_ARCH}"
PR = "r4"

SRC_URI = "file://slot-init.sh file://wetek-multiboot file://wetek-bootsync file://wetek-bootsync.init"
S = "${UNPACKDIR}"

inherit update-rc.d

PACKAGES =+ "wetek-slot-init wetek-bootsync"

do_configure[noexec] = True
do_compile[noexec] = True

do_install() {
    install -D -m 0755 ${S}/slot-init.sh ${D}/init
    install -D -m 0755 ${S}/wetek-multiboot ${D}${sysconfdir}/init.d/wetek-multiboot
    install -D -m 0755 ${S}/wetek-bootsync ${D}${sbindir}/wetek-bootsync
    install -D -m 0755 ${S}/wetek-bootsync.init ${D}${sysconfdir}/init.d/wetek-bootsync
}

FILES:wetek-slot-init = "/init"
RDEPENDS:wetek-slot-init = "busybox"
FILES:wetek-bootsync = "${sbindir}/wetek-bootsync ${sysconfdir}/init.d/wetek-bootsync"
RDEPENDS:${PN} = "util-linux-blkid wetek-bootsync"
RDEPENDS:wetek-bootsync = "python3-core util-linux-blkid"

INITSCRIPT_PACKAGES = "${PN} wetek-bootsync"
INITSCRIPT_NAME:${PN} = "wetek-multiboot"
# after the root resize (S37 wetek-resizerootfs is in the same level) and
# before Enigma2 reads the slots
INITSCRIPT_PARAMS:${PN} = "start 41 S ."
# after wetek-multiboot (cmdline.txt, bootconfig.txt); at reboot and power
# off before the filesystems are unmounted
INITSCRIPT_NAME:wetek-bootsync = "wetek-bootsync"
INITSCRIPT_PARAMS:wetek-bootsync = "start 42 S ."
