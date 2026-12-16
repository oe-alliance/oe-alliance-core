DESCRIPTION = "Jedi-EPG-XStream"
HOMEPAGE = "https://github.com/kiddac/Jedi-EPG-XStream"
MAINTAINER = "kiddac"
PRIORITY = "optional"
require conf/license/license-gplv2.inc

require conf/python/python3-compileall.inc

DEPENDS = "python3-backports-lzma"

SRCREV = "${AUTOREV}"
PV = "git"
PKGV = "${GITPKGVTAG}"
PR = "r4"

inherit gittag allarch

SRC_URI = "git://github.com/kiddac/Jedi-EPG-XStream.git;protocol=https;branch=main \
           file://0001-restore-missing-epg-directory-on-startup.patch \
"

S = "${UNPACKDIR}/${BP}/JediEPGXtream"

do_install () {
    install -d ${D}${libdir}
    cp -rf ${S}/usr/lib/* ${D}${libdir}/
    chmod -R a+rX ${D}${libdir}/
    install -d ${D}${sysconfdir}
    cp -rf ${S}/etc/* ${D}${sysconfdir}/
    install -m 0644 ${S}/etc/enigma2/jediepgxtream/epglist.txt \
        ${D}${libdir}/enigma2/python/Plugins/Extensions/JediEPGXtream/epglist.txt
}

FILES:${PN} = "${libdir} ${sysconfdir}"
CONFFILES:${PN} = "${sysconfdir}/enigma2/jediepgxtream/epglist.txt ${sysconfdir}/enigma2/jediepgxtream/epgdatalocation.txt"
