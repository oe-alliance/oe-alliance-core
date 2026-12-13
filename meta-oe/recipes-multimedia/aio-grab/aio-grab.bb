DESCRIPTION = "AiO screenshot grabber"
MAINTAINER = "PLi team"
LICENSE = "GPL-2.0-only"
LIC_FILES_CHKSUM = "file://LICENSE;md5=751419260aa954499f7abaabaa882bbe"

DEPENDS = "jpeg libpng zlib"

inherit gitpkgv

TARGET_CC_ARCH:remove = "-D_FILE_OFFSET_BITS=64 -D_TIME_BITS=64"
INSANE_SKIP = "32bit-time"

PV = "2.0+git"
PKGV = "2.0+git${GITPKGV}"

SRC_URI = "git://github.com/oe-alliance/aio-grab.git;protocol=https;branch=master"
SRC_URI:append:openbh = " file://0001-Grab-the-framebuffer-when-Enigma2-refuses-the-e2egl-.patch"
SRC_URI:append:openvix = " file://0001-Grab-the-framebuffer-when-Enigma2-refuses-the-e2egl-.patch"

inherit autotools pkgconfig
