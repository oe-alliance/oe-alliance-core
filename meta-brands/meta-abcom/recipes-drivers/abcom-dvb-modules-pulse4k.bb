KV = "4.4.176"
SRCDATE = "20261126"

RDEPENDS:${PN} = "libjpeg-turbo pulseaudio-lib-rtp"

require abcom-dvb-modules.inc

SRC_URI:append = " file://suspend.sh"

SRC_URI[md5sum] = "76ad50433218121cb4e18303bb7ad0aa"
SRC_URI[sha256sum] = "7f5e5120f212785e230ff851ccf90abc31b558fb18e62248b8463945791b3f52"

INITSCRIPT_NAME = "suspend"
INITSCRIPT_PARAMS = "start 89 0 ."
inherit update-rc.d

do_install:append() {
	install -d ${D}${sysconfdir}/init.d
	install -d ${D}${bindir}
	install -m 0755 ${S}/suspend.sh ${D}${sysconfdir}/init.d/suspend
	install -m 0755 ${S}/turnoff_power ${D}${bindir}
}

do_package_qa() {
}

FILES:${PN} += " ${bindir} ${sysconfdir}/init.d"

INSANE_SKIP:${PN} += "already-stripped ldflags"

COMPATIBLE_MACHINE = "^(pulse4k)$"
