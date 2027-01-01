SUMMARY = "Deep standby of Enigma2 on WeTek boxes"
DESCRIPTION = "enigma2.sh runs enigma2-deepstandby (this script) instead of /sbin/halt. The box sleeps until the RTC alarm the kernel sets from /proc/stb/fp/wakeup_time or the power key of the remote wakes it, then init starts Enigma2 again."
LICENSE = "MIT"
LIC_FILES_CHKSUM = "file://${COMMON_LICENSE_DIR}/MIT;md5=0835ade698e0bcf8506ecda2f7b4f302"

COMPATIBLE_MACHINE = "^(wetek-gxbb|wetek-meson8)$"
PACKAGE_ARCH = "${MACHINE_ARCH}"
INHIBIT_DEFAULT_DEPS = True
PR = "r3"

SRC_URI = "file://wetek-deepstandby file://wetek-waitstandby file://wetekcore-deepstandby"

# The first Core cannot suspend to RAM like the others: /sbin/halt leaves it to
# its firmware
WETEK_DEEPSTANDBY = "wetek-deepstandby"
WETEK_DEEPSTANDBY:wetek-meson8 = "wetekcore-deepstandby"
S = "${UNPACKDIR}"

do_install() {
    install -d ${D}${bindir}
    install -m 0755 ${S}/${WETEK_DEEPSTANDBY} ${D}${bindir}/${WETEK_DEEPSTANDBY}
    install -m 0755 ${S}/wetek-waitstandby ${D}${bindir}/wetek-waitstandby
    # the name enigma2.sh looks for; without it deep standby was a power off
    ln -sf ${WETEK_DEEPSTANDBY} ${D}${bindir}/enigma2-deepstandby
}

FILES:${PN} = "${bindir}/${WETEK_DEEPSTANDBY} ${bindir}/wetek-waitstandby ${bindir}/enigma2-deepstandby"
# wetek-waitstandby: deep standby with a taught remote
RDEPENDS:${PN} = "python3-core"
# the RTC whose alarm wakes the box, the /proc/stb/fp entries that set it
RRECOMMENDS:${PN}:wetek-gxbb = "kernel-module-rtc-meson-vrtc kernel-module-ledtrig-stbfp"
