KV = "4.4.176"
SRCDATE = "20261126"

RDEPENDS:${PN} = "libjpeg-turbo pulseaudio-lib-rtp"

require gfutures-dvb-modules.inc

SRC_URI:append = " file://suspend.sh"

SRC_URI[md5sum] = "375f9cdaf02679637db608710134ee58"
SRC_URI[sha256sum] = "86347956f36027f5355a1c1df4b0310253896b5a539de05d63ce6fa439a5b12f"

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
