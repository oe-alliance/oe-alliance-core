DESCRIPTION = "Client for Plex, Jellyfin and Emby"
require conf/license/license-gplv2.inc
require conf/python/python3-compileall.inc

RDEPENDS:${PN} = "gstreamer1.0-plugins-bad-hls libshowiframe0 python3-compile python3-ctypes python3-html"
RRECOMMENDS:${PN} = "ffmpeg"

# the skins are part of the plugin now
OLD_SKINS = " \
    dreamplex-skins-meta \
    enigma2-plugin-skinpacks-dreamplex-bluemod \
    enigma2-plugin-skinpacks-dreamplex-bluemod-fhd \
    enigma2-plugin-skinpacks-dreamplex-plex-experience \
    enigma2-plugin-skinpacks-dreamplex-youplex-blue \
    enigma2-plugin-skinpacks-dreamplex-youplex-green \
    enigma2-plugin-skinpacks-dreamplex-youplex-purple \
    enigma2-plugin-skinpacks-dreamplex-youplex-red \
    "
RPROVIDES:${PN} = "${OLD_SKINS}"
RREPLACES:${PN} = "${OLD_SKINS}"
RCONFLICTS:${PN} = "${OLD_SKINS}"

inherit gittag

S = "${UNPACKDIR}/${BP}/src"

SRCREV = "${AUTOREV}"
PV = "git"
PKGV = "V${GITPKGVTAG}"

inherit setuptools3-openplugins

SRC_URI = "git://github.com/oe-alliance-plugins/DreamPlex.git;protocol=https;branch=main"
