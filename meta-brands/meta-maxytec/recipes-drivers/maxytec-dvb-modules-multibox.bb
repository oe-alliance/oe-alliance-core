KV = "4.4.176"
SRCDATE = "20261126"

RDEPENDS:${PN} = "libjpeg-turbo pulseaudio-lib-rtp"

require maxytec-dvb-modules.inc

SRC_URI:append = " file://suspend.sh"

SRC_URI[md5sum] = "5989d470f252778ed7eebe423b745af7"
SRC_URI[sha256sum] = "ab444417293f39ff2c23b98d1d8edb7298ba3072e3f34361475f335fc53f62e6"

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
