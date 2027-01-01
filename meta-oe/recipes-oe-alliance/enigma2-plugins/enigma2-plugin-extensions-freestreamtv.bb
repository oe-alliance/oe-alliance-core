DESCRIPTION = "Free internet TV channels from several services as bouquets with EPG"
require conf/license/license-gplv2.inc
require conf/python/python3-compileall.inc

LICENSE = "GPL-3.0-only"

RDEPENDS:${PN} = "python3-asyncio python3-compression python3-json python3-netclient python3-pillow python3-requests python3-twisted-core python3-xml"

inherit gittag

S = "${UNPACKDIR}/${BP}/src"

SRCREV = "${AUTOREV}"
PV = "git"
PKGV = "V${GITPKGVTAG}"

inherit setuptools3-openplugins

SRC_URI = "git://github.com/oe-alliance-plugins/FreeStreamTV.git;protocol=https;branch=main"

pkg_prerm:${PN}() {
#!/bin/sh
# Remove the bouquets and picons together with the plugin, keep them at an update.
if [ -z "$D" ] && [ "$1" = "remove" ]; then
    sh ${libdir}/enigma2/python/Plugins/Extensions/FreeStreamTV/uninstall.sh || true
fi
exit 0
}
