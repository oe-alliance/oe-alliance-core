SUMMARY = "Deep standby of Enigma2 as suspend to RAM on WeTek boxes"
DESCRIPTION = "enigma2.sh runs enigma2-deepstandby (this script) instead of /sbin/halt. The box sleeps until the RTC alarm the kernel sets from /proc/stb/fp/wakeup_time or the power key of the remote wakes it, then init starts Enigma2 again."
LICENSE = "MIT"
LIC_FILES_CHKSUM = "file://${COMMON_LICENSE_DIR}/MIT;md5=0835ade698e0bcf8506ecda2f7b4f302"

COMPATIBLE_MACHINE = "^wetekplay2$"
PACKAGE_ARCH = "${MACHINE_ARCH}"
INHIBIT_DEFAULT_DEPS = "1"
PR = "r1"

SRC_URI = "file://wetek-deepstandby"
S = "${UNPACKDIR}"

do_install() {
    install -d ${D}${bindir}
    install -m 0755 ${S}/wetek-deepstandby ${D}${bindir}/wetek-deepstandby
    # the name enigma2.sh looks for; without it deep standby was a power off
    ln -sf wetek-deepstandby ${D}${bindir}/enigma2-deepstandby
}

FILES:${PN} = "${bindir}/wetek-deepstandby ${bindir}/enigma2-deepstandby"
# the RTC whose alarm wakes the box, the /proc/stb/fp entries that set it
RRECOMMENDS:${PN} = "kernel-module-rtc-meson-vrtc kernel-module-ledtrig-stbfp"
