SUMMARY = "E2iPlayer"
DESCRIPTION = "Watch videos and live streams online - the oe-mirrors E2iPlayer, based on E2iPlayer by samsamsam"
HOMEPAGE = "https://github.com/oe-mirrors/e2iplayer"
MAINTAINER = "openATV team"
SECTION = "multimedia"
LICENSE = "GPL-3.0-only"
LIC_FILES_CHKSUM = "file://${COMMON_LICENSE_DIR}/GPL-3.0-only;md5=c79ff39f19dfec6d293b95dea7b07891"
require conf/python/python3-compileall.inc

SRC_URI = "git://github.com/oe-mirrors/e2iplayer.git;protocol=https;branch=python3"

inherit gittag
SRCREV = "${AUTOREV}"
PV = "git"
PKGV = "${GITPKGVTAG}"
PR = "r1"

inherit setuptools3-openplugins

DEPENDS += "gettext-native"
RDEPENDS:${PN} = " \
        python3-asyncio \
        python3-compression \
        python3-core \
        python3-crypt \
        python3-ctypes \
        python3-html \
        python3-json \
        python3-netclient \
        python3-netserver \
        python3-shell \
        python3-six \
        python3-threading \
        python3-twisted-web \
        python3-xml \
        "
RRECOMMENDS:${PN} = " \
        enigma2-plugin-extensions-e2iplayer-deps \
        python3-websocket-client \
        "

# only the .mo files belong on the box, the sources of the translations go to the -src package
RDEPENDS:${PN}-src = "${PN}"
FILES:${PN}-src += " \
        ${libdir}/enigma2/python/Plugins/Extensions/IPTVPlayer/locale/*.pot \
        ${libdir}/enigma2/python/Plugins/Extensions/IPTVPlayer/locale/*.sh \
        ${libdir}/enigma2/python/Plugins/Extensions/IPTVPlayer/locale/*/LC_MESSAGES/*.po \
        "
deltask package_qa
