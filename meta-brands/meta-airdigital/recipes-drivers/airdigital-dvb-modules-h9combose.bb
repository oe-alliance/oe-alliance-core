KV = "4.4.176"
SRCDATE = "20261125"

RDEPENDS:${PN} = "libjpeg-turbo pulseaudio-lib-rtp"

require airdigital-dvb-himodules.inc

SRC_URI:append = " file://suspend.sh"

SRC_URI[md5sum] = "74deed1be5c928afe6a0589221f37f98"
SRC_URI[sha256sum] = "6b4bb3db60738e64bac20f983d615610e1d285892e51becdb0c3e4e3877fa173"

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