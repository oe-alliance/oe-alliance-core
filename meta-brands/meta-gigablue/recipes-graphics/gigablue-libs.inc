DESCRIPTION = "shared lib for ${MACHINE}"
SECTION = "base"
PRIORITY = "required"
require conf/license/license-close.inc

PACKAGE_ARCH = "${MACHINE_ARCH}"

RDEPENDS:${PN} = "curl"

PV = "${SRCDATE}"
PR = "r1"

inherit lib_package

INHIBIT_PACKAGE_STRIP = True
INHIBIT_PACKAGE_DEBUG_SPLIT = True
SOLIBS = ".so"
FILES_SOLIBSDEV = ""

SRC_URI = "https://source.mynonpublic.com/gigablue/mv200/${MACHINE}-hilib-${SRCDATE}.tar.gz"

S = "${UNPACKDIR}/hilib"

do_configure() {
}

do_compile() {
}

do_install() {
	install -d ${D}${libdir}
	install -m 0755 ${S}/*.so ${D}${libdir}/
}

do_package_qa() {
}

FILES:${PN} += "${libdir}/*"

INSANE_SKIP:${PN} = "already-stripped dev-so"
