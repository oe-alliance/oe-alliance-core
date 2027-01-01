SUMMARY = "Hardware drivers for ${MACHINE}"
SECTION = "base"
PRIORITY = "required"
require conf/license/license-close.inc
PACKAGE_ARCH = "${MACHINE}"

PV = "${KV}+${SRCDATE}"
PR = "r2"

SRC_URI = "https://source.mynonpublic.com/octagon/${MACHINE}-drivers-${KV}-${GCCREV}-${SRCDATE}.zip"

S = "${UNPACKDIR}"

INHIBIT_PACKAGE_STRIP = True
INHIBIT_PACKAGE_DEBUG_SPLIT = True

do_compile() {
}
do_populate_sysroot() {
}

do_install() {
    install -d ${D}/lib/modules/${KV}/extra
    install -d ${D}/${sysconfdir}/modules-load.d
    install -m 0755 ${S}/linuxtv.ko ${D}/lib/modules/${KV}/extra/linuxtv-kodi.ko
    touch ${D}/${sysconfdir}/${MACHINE}-kodi
}

pkg_postinst:${PN}() {
#!/bin/sh
if [ -e /lib/modules/${KV}/extra/linuxtv-kodi.ko ]; then
 mv -f /lib/modules/${KV}/extra/linuxtv-kodi.ko /lib/modules/${KV}/extra/linuxtv.ko
fi
exit 0
}

FILES:${PN} += "${sysconfdir}/${MACHINE}-kodi /lib/modules/${KV}/extra"
