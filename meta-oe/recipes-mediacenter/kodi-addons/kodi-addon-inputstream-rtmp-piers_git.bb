SUMMARY = "kodi inputstream addon for rtmp"

LICENSE = "GPL-2.0-or-later"
require conf/license/license-gplv2.inc

inherit kodi-addon

DEPENDS += "expat openssl rtmpdump zlib"

# Track the Kodi 22 Piers branch.
SRCREV = "328959f1c427172f29775dbbf714dff0662ba509"

PV = "22.1.3+gitr"
PR = "r1"

KODIADDONBRANCH = "Piers"

SRC_URI = "git://github.com/xbmc/inputstream.rtmp.git;protocol=https;branch=${KODIADDONBRANCH}"

KODIADDONNAME = "inputstream.rtmp"
