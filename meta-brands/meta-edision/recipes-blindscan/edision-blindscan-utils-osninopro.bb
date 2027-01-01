SUMMARY = "Utilities for transponder & dvb-s/c blindscan"
SECTION = "base"
PRIORITY = "optional"
RDEPENDS:${PN} = "ncurses"

COMPATIBLE_MACHINE = "osninopro"

PACKAGE_ARCH = "${MACHINE_ARCH}"

require conf/license/license-close.inc

PACKAGES = "edision-blindscan-dvbs-utils-osninopro edision-blindscan-dvbc-utils-osninopro"

PV = "20190805"

SRC_URI = "https://source.mynonpublic.com/edision/edision-blindscan-utils-${MACHINEBUILD}-${PV}.zip"

S = "${UNPACKDIR}"

FILES:edision-blindscan-dvbs-utils-osninopro = "${bindir}/blindscan"
FILES:edision-blindscan-dvbc-utils-osninopro = "${bindir}/tda1002x"

do_install() {
	install -d ${D}${bindir}
	install -m 0755 ${S}/tda1002x ${D}${bindir}
	install -m 0755 ${S}/blindscan ${D}${bindir}
}

SRC_URI[md5sum] = "3bec04811dac24f181cfeaf412af9a44"
SRC_URI[sha256sum] = "5715eb813ab203859955491678b982d858815861f15291840bba01379628726d"

do_prepare_recipe_sysroot[noexec] = True
INHIBIT_PACKAGE_STRIP = True
INHIBIT_PACKAGE_DEBUG_SPLIT = True
do_compile[noexec] = True
deltask do_populate_sysroot
INSANE_SKIP:edision-blindscan-dvbs-utils-osninopro = "file-rdeps already-stripped"
INSANE_SKIP:edision-blindscan-dvbc-utils-osninopro = "file-rdeps already-stripped"
INSANE_SKIP = "32bit-time"
