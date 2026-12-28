SUMMARY = "Configure the GTX HDMI framebuffer for Enigma2 and recovery"
LICENSE = "MIT"
LIC_FILES_CHKSUM = "file://${COMMON_LICENSE_DIR}/MIT;md5=0835ade698e0bcf8506ecda2f7b4f302"
COMPATIBLE_MACHINE = "^gtmedia-combo$"
PACKAGE_ARCH = "${MACHINE_ARCH}"
SRC_URI = "file://gtx-hdmimode.c file://gtx-bootfade"
S = "${UNPACKDIR}"
DEPENDS = "libdrm"
# SD boot (GT Combo C20, amlx3sd): U-Boot starts the video layer at 1080p.
CPPFLAGS:append:gtcombo = " -DSDBOOT_VIDEO_1080P"
CPPFLAGS:append:amlsd = " -DSDBOOT_VIDEO_1080P"
PR = "r1"
PR:gtcombo = "r2"
inherit pkgconfig update-rc.d

INITSCRIPT_NAME = "gtx-bootfade"
INITSCRIPT_PARAMS = "start 06 S ."

RREPLACES:${PN} = "gtx-fbconsole"
RCONFLICTS:${PN} = "gtx-fbconsole"
RPROVIDES:${PN} = "gtx-fbconsole"

do_compile() {
    ${CC} ${CPPFLAGS} ${CFLAGS} gtx-hdmimode.c -o gtx-hdmimode ${LDFLAGS} $(pkg-config --cflags --libs libdrm)
}

do_install() {
    install -Dm0755 gtx-hdmimode ${D}${sbindir}/gtx-hdmimode
    install -Dm0755 ${UNPACKDIR}/gtx-bootfade ${D}${sysconfdir}/init.d/gtx-bootfade
}
