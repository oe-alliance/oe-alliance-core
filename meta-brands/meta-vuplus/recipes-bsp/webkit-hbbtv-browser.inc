DESCRIPTION = "Webkit browser for HbbTV"
SECTION = "base"
PRIORITY = "required"
require conf/license/license-close.inc

PV = "1.0"
PR = "${SRCDATE}"
SRC_URI = "https://source.mynonpublic.com/vuplus/release/support/webkit-hbbtv-browser_${MACHINEBUILD}_${SRCDATE}.tar.gz"

S = "${UNPACKDIR}"

RDEPENDS:${PN} = "webkit-gtk"

do_install:append() {
	install -d ${D}/usr/bin
	install -d ${D}/usr/lib/mozilla/plugins
	install -d ${D}/home/root

	install -m 0755 ${UNPACKDIR}/webkit-hbbtv-browser/none.html ${D}/home/root
	install -m 0755 ${UNPACKDIR}/webkit-hbbtv-browser/browser ${D}/usr/bin
	install -m 0755 ${UNPACKDIR}/webkit-hbbtv-browser/libhbbtvplugin.so ${D}/usr/lib/mozilla/plugins/
}

do_package_qa() {
}

PROVIDES += "webkit-hbbtv-browser"
RPROVIDES:${PN} += "webkit-hbbtv-browser"

PACKAGE_ARCH := "${MACHINEBUILD}"

FILES:${PN} = "/"

INHIBIT_PACKAGE_STRIP = True
INHIBIT_PACKAGE_DEBUG_SPLIT = True
INSANE_SKIP:${PN} = "already-stripped"
