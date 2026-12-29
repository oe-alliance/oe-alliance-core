DESCRIPTION = "Music Player with Artist-Art Background"
require conf/license/license-gplv2.inc
require conf/python/python3-compileall.inc

RDEPENDS:${PN} = "python3-asyncio python3-json python3-mutagen python3-netclient python3-pillow python3-requests python3-sqlite3 python3-tinytag python3-twisted-core python3-xml"

inherit gittag

S = "${UNPACKDIR}/${BP}/src"

SRCREV = "${AUTOREV}"
PV = "git"
PKGV = "V${GITPKGVTAG}"

inherit setuptools3-openplugins

SRC_URI = "git://github.com/oe-alliance-plugins/YampMusicPlayer.git;protocol=https;branch=main"

do_install:append() {
    install -d ${D}${sysconfdir}/enigma2
    echo 1234567890abcdef7890123456789012 > ${D}${sysconfdir}/enigma2/YampFanarttvPersonalApi.key
}

CONFFILES:${PN} = "${sysconfdir}/enigma2/YampFanarttvPersonalApi.key"
