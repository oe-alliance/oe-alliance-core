SUMMARY = "PLi FullNight WQHD skin for openATV images"
DESCRIPTION = "WQHD PLi FullNight skin and configuration plugin by stein17."
HOMEPAGE = "https://github.com/stein17/Skins-for-openATV"
MAINTAINER = "stein17"
SECTION = "skins"

require conf/license/license-gplv2.inc
require conf/python/python3-compileall.inc
require stein17-skin-plugin.inc

inherit allarch gitpkgv

COMPATIBLE_MACHINE = "^$"
COMPATIBLE_MACHINE:openatv = ".*"

SRCREV = "${AUTOREV}"
PV = "1.0+git"
PKGV = "1.0+git${GITPKGV}"
PR = "r1"

SRC_URI = "git://github.com/stein17/Skins-for-openATV.git;protocol=https;branch=python3"
S = "${UNPACKDIR}/${BP}/PLi-FullNight-WQHD-stein17-Mod"

RDEPENDS:${PN} += " \
    enigma2-plugin-extensions-oaweather \
    python3-pillow \
    python3-twisted \
"

SKIN_DIR = "${datadir}/enigma2/PLi-FullNight-WQHD-stein17-Mod"
PLUGIN_DIR = "${libdir}/enigma2/python/Plugins/Extensions/PLiFullNightWQHD"

FILES:${PN} = " \
    ${SKIN_DIR} \
    ${PLUGIN_DIR} \
    ${libdir}/enigma2/python/Components/Converter/PLiWQHDFullNight*.pyc \
    ${libdir}/enigma2/python/Components/Renderer/PLiWQHDFullNight*.pyc \
"

CONFFILES:${PN} = " \
    ${SKIN_DIR}/active_skinparts.xml \
    ${SKIN_DIR}/theme.xml \
    ${SKIN_DIR}/progress_theme.xml \
"

do_install() {
    install -d ${D}${libdir}/enigma2 ${D}${SKIN_DIR}
    cp -r --no-preserve=ownership ${S}/usr/lib/enigma2/. ${D}${libdir}/enigma2/
    cp -r --no-preserve=ownership ${S}${SKIN_DIR}/. ${D}${SKIN_DIR}/
    chmod -R a+rX ${D}${libdir}/enigma2 ${D}${SKIN_DIR}
}

pkg_postinst:${PN}() {
    # Older custom themes lack the keyboard key color.
    theme="$D${SKIN_DIR}/theme.xml"
    if [ -f "$theme" ] && ! grep -q 'name="FullNightKeyboardKey"' "$theme"; then
        sed -i '/<\/colors>/i\        <color name="FullNightKeyboardKey" value="#00293444" />' "$theme"
    fi
}
