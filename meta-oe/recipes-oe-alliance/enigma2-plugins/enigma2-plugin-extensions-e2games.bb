SUMMARY = "E2games - games for Enigma2 receivers"
DESCRIPTION = "A collection of 44 board, card, puzzle, action and sport games for the remote control"
HOMEPAGE = "https://github.com/onni-k/e2games"
SECTION = "extra"
LICENSE = "GPL-3.0-or-later"
LIC_FILES_CHKSUM = "file://../LICENSE.txt;md5=1ebbd3e34237af26da5dc08a4e440464"

require conf/python/python3-compileall.inc

RDEPENDS:${PN} = "python3-compression python3-json python3-math python3-netclient python3-threading"

inherit allarch gittag

# allarch sets INHIBIT_DEFAULT_DEPS, so the gettext class (via setuptools3-openplugins) adds nothing: msgfmt is needed for the translations
DEPENDS += "gettext-native"

S = "${UNPACKDIR}/${BP}/src"

# The version of the package is the last release tag
SRCREV = "${AUTOREV}"
PV = "git"
PKGV = "${GITPKGVTAG}"

inherit setuptools3-openplugins

SRC_URI = "git://github.com/onni-k/e2games.git;protocol=https;branch=main"
