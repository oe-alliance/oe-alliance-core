SUMMARY = "Automatically build and update a terrestrial bouquet from the DVB stream."
DESCRIPTION = "Automatically build and update a terrestrial bouquet from the DVB stream."
MAINTAINER = "Huevos"
LICENSE = "LicenseRef-Proprietary"
LIC_FILES_CHKSUM = "file://TerrestrialScan/src/LICENSE;md5=2d68760e47651c4ad167e612e2136dab"
require conf/python/python3-compileall.inc

inherit allarch gitpkgv

# allarch sets INHIBIT_DEFAULT_DEPS, so "inherit gettext" adds nothing: ask for msgfmt directly
DEPENDS += "gettext-native"

SRCREV = "${AUTOREV}"
PV = "${IMAGE_VERSION}+git"
PKGV = "${IMAGE_VERSION}+git${GITPKGV}"
PR = "r2"

SRC_URI = "git://github.com/oe-alliance/TerrestrialScan.git;protocol=https;branch=master"

pluginpath = "${libdir}/enigma2/python/Plugins/SystemPlugins/TerrestrialScan"

do_compile() {
	for po in ${S}/TerrestrialScan/po/*.po; do
		msgfmt -o ${B}/$(basename $po .po).mo $po
	done
}

do_install() {
	src=${S}/TerrestrialScan
	install -d ${D}${pluginpath}
	install -m 0644 $src/src/*.py $src/src/LICENSE $src/src/LICENSE.GPLv2 $src/src/README.txt ${D}${pluginpath}/
	for po in $src/po/*.po; do
		lang=$(basename $po .po)
		install -D -m 0644 ${B}/$lang.mo ${D}${pluginpath}/locale/$lang/LC_MESSAGES/TerrestrialScan.mo
	done
}

RDEPENDS:${PN} = "dvbreader"

FILES:${PN} = "${pluginpath}/"
