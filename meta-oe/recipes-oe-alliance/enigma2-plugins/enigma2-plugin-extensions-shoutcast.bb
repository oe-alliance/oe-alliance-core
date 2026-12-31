DESCRIPTION = "A client to listen and record SHOUTcast internet radio"
require conf/license/license-gplv2.inc
require conf/python/python3-compileall.inc

RDEPENDS:${PN} = "python3-html python3-requests python3-twisted-core python3-xml streamripper"

inherit gittag

S = "${UNPACKDIR}/${BP}/src"

SRCREV = "${AUTOREV}"
PV = "git"
PKGV = "V${GITPKGVTAG}"

inherit setuptools3-openplugins

SRC_URI = "git://github.com/oe-alliance-plugins/SHOUTcast.git;protocol=https;branch=main"
