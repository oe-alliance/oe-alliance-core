SUMMARY = "WiFi devices for Realtek 8812AU/8821AU chipsets."
inherit allarch

require conf/license/license-gplv2.inc

RRECOMMENDS:${PN} = " \
        rtl88xxau \
        rtl8821au \
"

PV = "1.0"
PR = "r1"

ALLOW_EMPTY:${PN} = "1"

do_populate_sysroot[noexec] = True
do_package_qa[noexec] = True
