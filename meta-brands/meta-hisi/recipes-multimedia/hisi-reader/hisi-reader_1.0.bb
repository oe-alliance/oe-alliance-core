SUMMARY = "Video and audio output of the HiSilicon receivers"
DESCRIPTION = "Controls display, HDMI, decoders and sound of the SDK for the DVB devices of hisi-dvb. \
Audio is decoded by FFmpeg."
SECTION = "multimedia"
LICENSE = "GPL-2.0-or-later"
LIC_FILES_CHKSUM = "file://${COMMON_LICENSE_DIR}/GPL-2.0-or-later;md5=fed54355545ffd980b814dab4a3b312c"
COMPATIBLE_MACHINE = "^(abcomtwo|xsariusq8)$"
PACKAGE_ARCH = "${MACHINE_ARCH}"
DEPENDS = "hisi-libs hisi-dvb ffmpeg alsa-lib"
RDEPENDS:${PN} = "hisi-dvb"
# sound for Bluetooth
RRECOMMENDS:${PN} = "kernel-module-snd-aloop"
inherit update-rc.d

# ".sh": the rc of OE-Alliance starts all other scripts of runlevel 3 at the same time. Enigma2 waits for these.
INITSCRIPT_NAME = "hisi-reader.sh"
# after hisi-dvb (21)
INITSCRIPT_PARAMS = "start 22 2 3 4 5 . stop 80 0 1 6 ."

SRC_URI = "file://src \
    file://libreader.sh \
    file://hisi-reader.init \
"
S = "${UNPACKDIR}/src"

EXTRA_OEMAKE = "HISI_INCLUDE=${STAGING_INCDIR}/hisi HISI_DVB_INCLUDE=${STAGING_INCDIR}/hisi-dvb"

do_compile() {
    oe_runmake
}

do_install() {
    # names as expected by the start scripts of the images
    install -Dm0755 libreader ${D}${libexecdir}/hisilicon/libreader
    install -Dm0755 ${UNPACKDIR}/libreader.sh ${D}${bindir}/libreader
    install -Dm0755 ${UNPACKDIR}/hisi-reader.init ${D}${sysconfdir}/init.d/hisi-reader.sh
    install -Dm0755 dvb-ts-play ${D}${bindir}/dvb-ts-play
    install -d ${D}${libdir}
    install -m 0755 libHA.AUDIO.*.so libHV.VIDEO.*.so ${D}${libdir}/
}

# test without tuner and Enigma2: dvb-ts-play FILE.ts
PACKAGES =+ "${PN}-tools"
FILES:${PN}-tools = "${bindir}/dvb-ts-play"

# loaded by name
FILES_SOLIBSDEV = ""
FILES:${PN} += "${libdir}/libHA.AUDIO.*.so ${libdir}/libHV.VIDEO.*.so"
