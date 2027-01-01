SUMMARY = "mediatek 7610u"
inherit oea-wifi-driver

# wifi_driver() picks the driver from this machine's kernel, so this is machine specific
PACKAGE_ARCH = "${MACHINE_ARCH}"

require conf/license/license-gplv2.inc

RRECOMMENDS:${PN} = " \
    ${@wifi_driver(d, 'mt76x0u', 'kernel-module-mt76x0u', 'mt7610u')} \
    gtx-mt7610u-firmware \
    "

PV = "1.0"
PR = "r2"

ALLOW_EMPTY:${PN} = "1"

do_populate_sysroot[noexec] = True
do_package_qa[noexec] = True
