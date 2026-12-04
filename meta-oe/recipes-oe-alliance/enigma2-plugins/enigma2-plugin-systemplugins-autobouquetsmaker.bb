SUMMARY = "Automatically build and update bouquets from the DVB stream."
DESCRIPTION = "Automatically build and update bouquets from the DVB stream."
MAINTAINER = "oe-alliance team"
LICENSE = "LicenseRef-Proprietary"
LIC_FILES_CHKSUM = "file://AutoBouquetsMaker/src/LICENSE;md5=0016b062a4165b52a1e49b925027de00"
require conf/python/python3-compileall.inc

inherit allarch gittag

# allarch sets INHIBIT_DEFAULT_DEPS, so "inherit gettext" adds nothing: ask for msgfmt directly
DEPENDS += "gettext-native"

SRCREV = "${AUTOREV}"
PV = "git"
PKGV = "${GITPKGVTAG}"
PR = "r1"

SRC_URI = "git://github.com/oe-alliance/AutoBouquetsMaker.git;protocol=https;branch=master"

pluginpath = "${libdir}/enigma2/python/Plugins/SystemPlugins/AutoBouquetsMaker"

do_compile() {
	for po in ${S}/AutoBouquetsMaker/po/*.po; do
		msgfmt -o ${B}/$(basename $po .po).mo $po
	done
}

do_install() {
	src=${S}/AutoBouquetsMaker
	install -d ${D}${pluginpath}/scanner ${D}${pluginpath}/images ${D}${pluginpath}/providers ${D}${pluginpath}/custom
	install -m 0644 $src/src/*.py $src/src/LICENSE $src/src/LICENSE.GPLv2 $src/src/README.txt ${D}${pluginpath}/
	install -m 0644 $src/src/scanner/*.py ${D}${pluginpath}/scanner/
	install -m 0644 $src/images/*.png ${D}${pluginpath}/images/
	install -m 0644 $src/providers/*.xml ${D}${pluginpath}/providers/
	install -m 0644 $src/custom/*.xml ${D}${pluginpath}/custom/
	for po in $src/po/*.po; do
		lang=$(basename $po .po)
		install -D -m 0644 ${B}/$lang.mo ${D}${pluginpath}/locale/$lang/LC_MESSAGES/AutoBouquetsMaker.mo
	done
}

RDEPENDS:${PN} = "dvbreader"

FILES:${PN} = "${pluginpath}/"

pkg_preinst:${PN}:prepend() {
#!/bin/sh
echo "Checking for an ABM cache file"

if [ -f /usr/lib/enigma2/python/Plugins/SystemPlugins/AutoBouquetsMaker/providers/providers.cache ]; then
	rm -f /usr/lib/enigma2/python/Plugins/SystemPlugins/AutoBouquetsMaker/providers/providers.cache > /dev/null 2>&1
	echo "Cache file has been removed"
else
	echo "No cache file found, continuing."
fi
}

pkg_prerm:${PN}() {
#!/bin/sh
echo " Deleting ABM's providers.cache file because it will not be removed when uninstalling the plugin. It was not created by opkg."

rm -f /usr/lib/enigma2/python/Plugins/SystemPlugins/AutoBouquetsMaker/providers/providers.cache

}
