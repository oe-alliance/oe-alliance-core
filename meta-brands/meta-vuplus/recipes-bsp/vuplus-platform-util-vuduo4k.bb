require vuplus-platform-util.inc

VUPLUS_KERNEL = "4.1.45-1.17"
VUPLUS_CHIP = "7278"
# The Duo 4K needs the eMMC devices and its firmware helper before the proxy.
VUPLUS_EARLY_INIT = "S38vuproxy"

COMPATIBLE_MACHINE = "^(vuduo4k)$"

RDEPENDS:${PN} += "mmc-utils"

PV = "18.1"
SRCDATE = "20191218"
SRCDATE_PR = "r0"
PR:append = ".4"

SRC_URI += "file://bp3flash.py"

do_install:append() {
	install -m 0755 ${UNPACKDIR}/bp3flash.py ${D}${bindir}
}

S = "${UNPACKDIR}/platform-util-vuduo4k"

SRC_URI[md5sum] = "f8f1aa29d4c89c5ec02f99ab3a0ce198"
SRC_URI[sha256sum] = "8a66977b1dc948414acde064447d5e372bc77a4ed0741a4d6c8dd1ae6f6413bb"
