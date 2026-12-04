SUMMARY = "Grab LCN bouquets from the DVB stream."
DESCRIPTION = "Grab LCN bouquets from the DVB stream."
MAINTAINER = "Huevos"
LICENSE = "LicenseRef-Proprietary"
LIC_FILES_CHKSUM = "file://SatScanLcn/src/LICENSE;md5=0016b062a4165b52a1e49b925027de00"
require conf/python/python3-compileall.inc

inherit allarch gitpkgv

# allarch sets INHIBIT_DEFAULT_DEPS, so "inherit gettext" adds nothing: ask for msgfmt directly
DEPENDS += "gettext-native"

SRCREV = "${AUTOREV}"
PV = "1.0+git"
PKGV = "1.0+git${GITPKGV}"
PR = "r1"

SRC_URI = "git://github.com/Huevos/SatScanLcn.git;protocol=https;branch=master"

pluginpath = "${libdir}/enigma2/python/Plugins/SystemPlugins/SatScanLcn"

do_compile() {
	for po in ${S}/SatScanLcn/po/*.po; do
		msgfmt -o ${B}/$(basename $po .po).mo $po
	done
}

do_install() {
	src=${S}/SatScanLcn
	install -d ${D}${pluginpath}
	install -m 0644 $src/src/*.py $src/src/LICENSE $src/src/LICENSE.GPLv2 ${D}${pluginpath}/
	for po in $src/po/*.po; do
		lang=$(basename $po .po)
		install -D -m 0644 ${B}/$lang.mo ${D}${pluginpath}/locale/$lang/LC_MESSAGES/SatScanLcn.mo
	done
}

RDEPENDS:${PN} = "dvbreader"

FILES:${PN} = "${pluginpath}/"
