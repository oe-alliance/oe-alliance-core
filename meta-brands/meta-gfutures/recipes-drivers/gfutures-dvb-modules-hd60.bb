KV = "4.4.176"
SRCDATE = "20261126"

RDEPENDS:${PN} = "libjpeg-turbo pulseaudio-lib-rtp"

require gfutures-dvb-modules.inc

SRC_URI:append = " file://suspend.sh"

SRC_URI[md5sum] = "fd9f7b00d03c1ebc6dff35fcd249301b"
SRC_URI[sha256sum] = "f533673275e129c92bf05f421670107d51f4b3653d10596784c8c9f682a0cae5"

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
