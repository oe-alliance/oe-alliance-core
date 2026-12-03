MAINTAINER = "oscam"
SUMMARY:${PN} = "OSCam-latest ${PKGV}"
DESCRIPTION:${PN} = "OSCam Open Source Softcam\n \
- latest trunk"

SRC_URI += "gitsm://github.com/oscam-mirror/oscam.git;protocol=https;branch=master"
SRC_URI:append:openvix = " file://oscam-latest-stale-ecm-info.patch"

CAMNAME ??= "oscam-latest"
OSCAM_CONFDIR = "oscam-latest"

EXTRA_OECMAKE += "\
	-DHAVE_PCSC=0 \
"

require oscam-common.inc

inherit gittag

SRCREV = "${AUTOREV}"

PKGV = "${GITPKGVTAG}"
PR = "r7"
