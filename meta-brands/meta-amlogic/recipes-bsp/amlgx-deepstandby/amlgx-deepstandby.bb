SUMMARY = "Deep standby of Enigma2 on the GX boxes, which the remote control cannot wake"
DESCRIPTION = "enigma2.sh runs enigma2-deepstandby instead of /sbin/halt. The boot firmware of the GX boxes (Mutant Legend, Mecool KII Pro and KIII Pro) wakes them neither by the remote control nor by the timer after a power off, so the system keeps running with the picture off until the power key of the remote control or the next timer, then init starts Enigma2 again, which tells a timer by its wakeup window (timer wakeup mode 1, amlgx.inc)."
LICENSE = "MIT"
LIC_FILES_CHKSUM = "file://${COMMON_LICENSE_DIR}/MIT;md5=0835ade698e0bcf8506ecda2f7b4f302"
PR = "r1"

COMPATIBLE_MACHINE = "^amlgx$"
PACKAGE_ARCH = "${MACHINE_ARCH}"
INHIBIT_DEFAULT_DEPS = True

SRC_URI = "file://enigma2-deepstandby"
S = "${UNPACKDIR}"

do_install() {
    install -d ${D}${bindir}
    install -m 0755 ${S}/enigma2-deepstandby ${D}${bindir}/enigma2-deepstandby
}

FILES:${PN} = "${bindir}/enigma2-deepstandby"
RDEPENDS:${PN} = "python3-core"
