DESCRIPTION = "Creates bouquets, picons and the EPG import sources from the playlists of IPTV providers"
require conf/license/license-gplv2.inc
require conf/python/python3-compileall.inc

LICENSE = "GPL-3.0-only"

RDEPENDS:${PN} = "python3-compression python3-crypt python3-html python3-json python3-netclient python3-pillow python3-requests python3-threading python3-twisted-web python3-xml"

inherit gittag

S = "${UNPACKDIR}/${BP}/src"

SRCREV = "${AUTOREV}"
PV = "git"
PKGV = "V${GITPKGVTAG}"

inherit setuptools3-openplugins

SRC_URI = "git://github.com/oe-alliance-plugins/E2m3u2bouquet.git;protocol=https;branch=main"

pkg_postinst:${PN}() {
#!/bin/sh
# Take back the providers: postrm moves them to /var/tmp. The postrm of the
# versions before V0.12 does this at an update, too.
[ -n "$D" ] && exit 0
if [ -d /var/tmp/e2m3u2bouquet ] && [ ! -f /etc/enigma2/e2m3u2bouquet/config.xml ]; then
    mkdir -p /etc/enigma2/e2m3u2bouquet
    cp -a /var/tmp/e2m3u2bouquet/. /etc/enigma2/e2m3u2bouquet/ && rm -rf /var/tmp/e2m3u2bouquet
fi
exit 0
}

pkg_postrm:${PN}() {
#!/bin/sh
# Keep the bouquets and the providers at an update.
[ -n "$D" ] && exit 0
[ "$1" = "upgrade" ] && exit 0
if [ -f /etc/enigma2/bouquets.tv ]; then
    sed -i '/suls_iptv/d' /etc/enigma2/bouquets.tv
fi
rm -f /etc/enigma2/bouquets.tv.bak
find /etc/enigma2 -maxdepth 1 -type f -name '*suls_iptv*' -delete
if [ -d /etc/epgimport ]; then
    find /etc/epgimport -maxdepth 1 -type f -name '*suls_iptv*' -delete
fi
if [ -d /etc/enigma2/e2m3u2bouquet ]; then
    rm -rf /var/tmp/e2m3u2bouquet
    mv /etc/enigma2/e2m3u2bouquet /var/tmp/
fi
rm -rf ${libdir}/enigma2/python/Plugins/Extensions/E2m3u2bouquet
echo "The IPTV bouquets are removed, please restart the receiver."
exit 0
}
