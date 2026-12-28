DESCRIPTION = "Plays Blu-ray discs, folders and ISO images"
require conf/license/license-gplv2.inc
require conf/python/python3-compileall.inc

DEPENDS = "libbluray libudfread"
RDEPENDS:${PN} = "libbluray libaacs python3-html"

inherit gittag

S = "${UNPACKDIR}/${BP}/src"

SRCREV = "${AUTOREV}"
PV = "git"
PKGV = "V${GITPKGVTAG}"

inherit setuptools3-openplugins

SRC_URI = "git://github.com/oe-alliance-plugins/BlurayPlayer.git;protocol=https;branch=main \
    file://aacs/README.openatv \
"

do_install:append() {
	install -d ${D}${sysconfdir}/xdg/aacs
	install -m 0644 ${UNPACKDIR}/aacs/README.openatv ${D}${sysconfdir}/xdg/aacs/README.openatv
}

FILES:${PN} += "${sysconfdir}/xdg/aacs/README.openatv"
