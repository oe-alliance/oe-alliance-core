SUMMARY = "Utilities for transponder & dvb-s/c blindscan"
SECTION = "base"
PRIORITY = "optional"
RDEPENDS:${PN} = "ncurses"

PACKAGE_ARCH = "${MACHINE_ARCH}"

require conf/license/license-close.inc

PACKAGES = "ceryon-blindscan-dvbs-utils ceryon-blindscan-dvbc-utils"

SRC_URI = "file://ceryon_blindscan file://tda1002x"

PV = "1.0"
PR = "r1"

S = "${UNPACKDIR}"

FILES:ceryon-blindscan-dvbs-utils = "${bindir}/ceryon_blindscan"
FILES:ceryon-blindscan-dvbc-utils = "${bindir}/tda1002x"

do_install() {
    install -d ${D}/${bindir}/
    install -m 0755 "${S}/tda1002x" "${D}/${bindir}"
    install -m 0755 "${S}/ceryon_blindscan" "${D}/${bindir}"
}

do_prepare_recipe_sysroot[noexec] = True
INHIBIT_PACKAGE_STRIP = True
INHIBIT_PACKAGE_DEBUG_SPLIT = True
do_compile[noexec] = True
deltask do_populate_sysroot
INSANE_SKIP:ceryon-blindscan-dvbc-utils = "file-rdeps"
INSANE_SKIP:ceryon-blindscan-dvbs-utils = "file-rdeps"
INSANE_SKIP = "32bit-time"
