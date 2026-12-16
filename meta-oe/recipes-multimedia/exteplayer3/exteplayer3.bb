SUMMARY = "exteplayer3 - media player for E2"
DESCRIPTION = "Core of movie player for E2 based on the libeplayer using the ffmpeg solution"
SECTION = "multimedia"
LICENSE = "GPL-2.0-only"
LIC_FILES_CHKSUM = "file://${COMMON_LICENSE_DIR}/GPL-2.0-only;md5=801f80980d171dd6425610833a22dbe6"

inherit gitpkgv autotools pkgconfig upx-compress

# The shared player uses the image's FFmpeg. The shlib scanner adds the
# versioned dependencies for the libraries actually linked into the player.
DEPENDS = "ffmpeg"
SRC_URI = "git://github.com/oe-alliance/exteplayer3.git;branch=master;protocol=https"
SRC_URI:openbh = "git://github.com/BlackHole/exteplayer3.git;branch=master;protocol=https"
SRC_URI:openvix = "git://github.com/OpenViX/exteplayer3.git;branch=master;protocol=https"
SRCREV = "${AUTOREV}"
PV = "188+git"
PV:openbh = "190+git"
PV:openvix = "190+git"
PKGV = "${PV}${GITPKGV}"

PACKAGECONFIG ??= ""
PACKAGECONFIG:append:dreamone = " dreamnextgen"
PACKAGECONFIG:append:dreamtwo = " dreamnextgen"
PACKAGECONFIG:append:gtmedia-combo = " dreamnextgen"
PACKAGECONFIG[dreamnextgen] = "--enable-dreamnextgen,--disable-dreamnextgen,alsa-lib"

INSANE_SKIP:${PN} += "ldflags rpaths"
