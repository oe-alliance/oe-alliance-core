SUMMARY = "Enigma2 MultiBoot on the generic Allwinner SD card"
LICENSE = "GPL-3.0-only"
LIC_FILES_CHKSUM = "file://${COMMON_LICENSE_DIR}/GPL-3.0-only;md5=c79ff39f19dfec6d293b95dea7b07891"
COMPATIBLE_MACHINE = "^allwinnersd$"
PACKAGE_ARCH = "${MACHINE_ARCH}"
SRC_URI = "file://allwinnersd-multiboot"
S = "${UNPACKDIR}"
# Flash online and image backup of Enigma2 write the slots and the shared kernel with it.
RDEPENDS:${PN} = "ofgwrite"

do_install() {
    install -Dm0755 ${S}/allwinnersd-multiboot ${D}${sysconfdir}/init.d/allwinnersd-multiboot
    install -d ${D}${sysconfdir}/rcS.d
    ln -s ../init.d/allwinnersd-multiboot ${D}${sysconfdir}/rcS.d/S41allwinnersd-multiboot
}
FILES:${PN} = "${sysconfdir}/init.d ${sysconfdir}/rcS.d"
