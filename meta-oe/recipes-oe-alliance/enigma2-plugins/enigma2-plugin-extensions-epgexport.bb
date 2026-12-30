DESCRIPTION = "Exports the EPG of the box as XMLTV files"
HOMEPAGE = "https://github.com/oe-alliance-plugins/EPGExport"
LICENSE = "GPL-3.0-or-later"
LIC_FILES_CHKSUM = "file://../LICENSE.txt;md5=1ebbd3e34237af26da5dc08a4e440464"

require conf/python/python3-compileall.inc

RDEPENDS:${PN} = "python3-compression python3-twisted-web python3-xml"

inherit gittag

S = "${UNPACKDIR}/${BP}/src"

SRCREV = "${AUTOREV}"
PV = "git"
PKGV = "V${GITPKGVTAG}"

inherit setuptools3-openplugins

SRC_URI = "git://github.com/oe-alliance-plugins/EPGExport.git;protocol=https;branch=main"
