DESCRIPTION = "Watch YouTube videos and manage your YouTube account"
require conf/license/license-gplv2.inc
require conf/python/python3-compileall.inc

RDEPENDS:${PN} = "python3-core python3-crypt python3-datetime python3-email python3-io python3-json python3-netclient python3-threading python3-twisted-core"

inherit gittag

S = "${UNPACKDIR}/${BP}/src"

SRCREV = "${AUTOREV}"
PV = "git"
PKGV = "V${GITPKGVTAG}"
# The versions before were "git<count>+<hash>", which opkg sorts above "V1.1".
PE = "1"

inherit setuptools3-openplugins

SRC_URI = "git://github.com/oe-alliance-plugins/YouTube.git;protocol=https;branch=main"

CONFFILES:${PN} = "${sysconfdir}/enigma2/YouTube.key"

do_install:append() {
    install -d ${D}${sysconfdir}/enigma2
    install -m 0644 ${S}/etc/YouTube.key ${D}${sysconfdir}/enigma2/YouTube.key
}

FILES:${PN} += "${sysconfdir}/enigma2/YouTube.key"
