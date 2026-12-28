DESCRIPTION = "SpecialJump - Fast manual skipping of commercials, and more..."
require conf/license/license-gplv2.inc
require conf/python/python3-compileall.inc

inherit gittag

S = "${UNPACKDIR}/${BP}/src"

SRCREV = "${AUTOREV}"
PV = "git"
PKGV = "V${GITPKGVTAG}"

inherit setuptools3-openplugins

SRC_URI = "git://github.com/oe-alliance-plugins/SpecialJump.git;protocol=https;branch=main"

CONFFILES:${PN} = "${libdir}/enigma2/python/Plugins/Extensions/SpecialJump/keymap_user.xml"

pkg_postrm:${PN}() {
#!/bin/sh
[ -n "$D" ] && exit 0
[ "$1" = "upgrade" ] && exit 0
rm -rf ${libdir}/enigma2/python/Plugins/Extensions/SpecialJump
exit 0
}
