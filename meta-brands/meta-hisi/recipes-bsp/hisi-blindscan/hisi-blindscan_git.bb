SUMMARY = "Blind scan helper for the DVB-S2 tuners of the HiSilicon receivers"
DESCRIPTION = "The blindscan tool of Edision (edision-open/blindscan). It drives the blind scan of \
a frontend through /proc/stb/frontend/<n>/bs_ctrl and bs_info, which hisi-dvb provides, and prints \
the carriers for the Enigma2 Blindscan plugin."
HOMEPAGE = "https://github.com/edision-open/blindscan"
SECTION = "console/utils"
LICENSE = "MIT"
LIC_FILES_CHKSUM = "file://LICENSE;md5=5a9126e7f56a0cf3247050de7f10d0f4"

PV = "1.0+git"
SRC_URI = "git://github.com/edision-open/blindscan.git;protocol=https;branch=master;destsuffix=${BP}"
SRCREV = "8db0b15c9acce24471836fc75a253e381dca0cfd"

S = "${UNPACKDIR}/${BP}"

COMPATIBLE_MACHINE = "^abcomtwo$"
PACKAGE_ARCH = "${MACHINE_ARCH}"

do_compile() {
    ${CC} ${CPPFLAGS} ${CFLAGS} ${S}/blindscan.c -o ${B}/blindscan ${LDFLAGS}
}

do_install() {
    install -d ${D}${bindir}
    install -m 0755 ${B}/blindscan ${D}${bindir}/blindscan
}
