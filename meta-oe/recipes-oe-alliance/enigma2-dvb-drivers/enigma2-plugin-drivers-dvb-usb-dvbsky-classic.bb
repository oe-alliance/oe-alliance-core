SUMMARY = "USB DVB driver for DVB-SKY Family"

# RRECOMMENDS depend on the machine, so this is machine specific
PACKAGE_ARCH = "${MACHINE_ARCH}"

require conf/license/license-gplv2.inc

DVBSKYPROVIDER ?= "dvb-sky"

DVBSKYDVBUSBV2 = "${@bb.utils.contains_any("BRAND_OEM", "vuplus", "${DVBSKYPROVIDER}-module-dvb-usb-v2-media-tree" , "${DVBSKYPROVIDER}-module-dvb-usb-v2", d)}"

RRECOMMENDS:${PN} = " \
    ${@bb.utils.contains("MACHINE_FEATURES", "legacykernel", "", " \
    ${DVBSKYPROVIDER}-module-dvb-usb-dvbsky \
    ${DVBSKYDVBUSBV2} \
    ${DVBSKYPROVIDER}-module-m88ds3103 \
    ${DVBSKYPROVIDER}-module-dvbsky-m88ds3103 \
    ${DVBSKYPROVIDER}-module-dvbsky-m88rs6000 \
    ${DVBSKYPROVIDER}-module-sit2fe \
    ${DVBSKYPROVIDER}-module-si2168 \
    ${DVBSKYPROVIDER}-module-si2157 \
    ${DVBSKYPROVIDER}-module-ts2020 \
    ${DVBSKYPROVIDER}-module-m88ts2022 \
    ${DVBSKYPROVIDER}-module-sp2 \
    firmware-dvb-usb-s660 \
    firmware-dvb-fe-ds3000 \
    firmware-dvb-fe-ds3xxx \
    firmware-dvb-fe-si2168 \
    ", d)}"

PV = "2.0"
PR = "r3"

ALLOW_EMPTY:${PN} = "1"
