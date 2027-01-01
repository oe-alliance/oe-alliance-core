SECTION = "base"
require conf/license/license-close.inc

PROVIDES += "vuplus-bluetooth-util"
RPROVIDES:${PN} += "vuplus-bluetooth-util"

PR = "${SRCDATE}.${SRCDATE_PR}"

SRC_URI = " \
    https://source.mynonpublic.com/vuplus/release/bt/vuplus-bluetooth-util-${MACHINEBUILD}-${PR}.tar.gz \
"

S = "${UNPACKDIR}"

do_package_qa() {
}

PACKAGE_ARCH := "${MACHINEBUILD}"
FILES:${PN} = "/"

do_install() {
	install -d ${D}${bindir}
	install -m 0755 ${UNPACKDIR}/vuplus-bluetooth-util-${MACHINEBUILD}/bsa_server ${D}${bindir}

	install -d ${D}/usr/local/modules
	install -m 0644 ${UNPACKDIR}/vuplus-bluetooth-util-${MACHINEBUILD}/btusb.ko ${D}/usr/local/modules/btusb.ko
	install -m 0644 ${UNPACKDIR}/vuplus-bluetooth-util-${MACHINEBUILD}/bthid.ko ${D}/usr/local/modules/bthid.ko

	if [ -n "${FIRMWARE_FILE}" ]; then
		install -d ${D}/lib/firmware/${FIRMWARE_PATH}
		install -m 0644 ${UNPACKDIR}/vuplus-bluetooth-util-${MACHINEBUILD}/${FIRMWARE_FILE} ${D}/lib/firmware/${FIRMWARE_PATH}
	fi
}
INHIBIT_PACKAGE_STRIP = True
INHIBIT_PACKAGE_DEBUG_SPLIT = True
INSANE_SKIP:${PN} = "already-stripped"
