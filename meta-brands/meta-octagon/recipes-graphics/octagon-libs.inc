DESCRIPTION = "shared lib for ${MACHINE}"
SECTION = "base"
PRIORITY = "required"
require conf/license/license-close.inc

PACKAGE_ARCH = "${MACHINEBUILD}"

RDEPENDS:${PN} = "curl"

PV = "${SRCDATE}"
PR = "r2"

inherit lib_package

INHIBIT_PACKAGE_STRIP = True
INHIBIT_PACKAGE_DEBUG_SPLIT = True
SOLIBS = ".so"
FILES_SOLIBSDEV = ""

SRC_URI = "https://source.mynonpublic.com/octagon/${MACHINEBUILD}-hilib-${SRCDATE}.tar.gz"

S = "${UNPACKDIR}/hilib"

do_configure() {
}

do_compile() {
}

do_install() {
	install -d ${D}${libdir}
	install -m 0755 ${S}/*.so ${D}${libdir}/

	# the FFPlayer of enigma2 (TrueHD passthrough) looks in ${libdir}/hisilicon,
	# where the other HiSilicon brands have these libraries
	install -d ${D}${libdir}/hisilicon
	for lib in libhi_common.so libhi_msp.so libHA.AUDIO.TRUEHDPASSTHROUGH.decode.so; do
		if [ -e ${D}${libdir}/$lib ]; then
			ln -sf ../$lib ${D}${libdir}/hisilicon/$lib
		fi
	done
}

do_package_qa() {
}

FILES:${PN} += "${libdir}/*"

INSANE_SKIP:${PN} = "already-stripped dev-so"
