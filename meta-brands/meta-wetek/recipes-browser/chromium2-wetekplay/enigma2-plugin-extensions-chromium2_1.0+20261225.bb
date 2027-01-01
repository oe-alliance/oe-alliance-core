SUMMARY = "Chromium2 framebuffer browser and YouTube TV for the first WeTek Play and WeTek Core"
DESCRIPTION = "Chromium 92 for 32-bit ARM (the build of the HiSilicon \
receivers: ozone platform egl on the framebuffer window of the Mali library, \
ARMv7 with VFPv3-D16). H.264 up to 1080 lines goes to the hardware decoder of \
the box, through the DVB video device, and lies below the page."
require conf/license/license-close.inc
COMPATIBLE_MACHINE = "^wetek-linux310$"
PACKAGE_ARCH = "${MACHINE_ARCH}"
PR = "r1"
require conf/python/python3-compileall.inc

# chromium2-clean-20261208 (target hisi) with the external video plane of the VU
# variant, the runtime files are those of the archive for the Dreamboxes. The
# library between Chromium and the video device is built here.
SRC_URI = "${AMLOGIC_SOURCE_MIRROR}/chromium2-fb-wetekplay-20261226.tar.gz \
           file://0001-wetekplay-hardware-video.patch \
           file://h264-only.js \
           file://chromium-dvb-video.c \
           file://chromium_bcm_media_bridge.h \
"
SRC_URI[sha256sum] = "980b0ba83c614607463b55d569084ec3277c2132ba86f0fbd86079cba8bd7826"
S = "${UNPACKDIR}"

RDEPENDS:${PN} = "wetekplay-mali nss nspr alsa-lib expat fontconfig \
    python3-core python3-netserver curl"
RPROVIDES:${PN} += "enigma2-plugin-extensions-chromium"
RCONFLICTS:${PN} += "enigma2-plugin-extensions-chromium enigma2-plugin-extensions-netflix"
RREPLACES:${PN} += "enigma2-plugin-extensions-chromium"

INHIBIT_PACKAGE_STRIP = True
INHIBIT_PACKAGE_DEBUG_SPLIT = True
# Chromium locates its private SwiftShader libraries relative to the binary.
INSANE_SKIP:${PN} += "already-stripped dev-so libdir ldflags 32bit-time textrel"
PRIVATE_LIBS = "libEGL.so libGLESv2.so"
FILES:${PN} += "/usr/share/netflix ${libdir}/enigma2/python/Plugins/Extensions/Chromium"

do_compile() {
    ${CC} ${CFLAGS} ${LDFLAGS} -std=gnu11 -Wall -fPIC -shared -o libchromium_dvb_video.so \
        ${UNPACKDIR}/chromium-dvb-video.c -lpthread
}

do_install() {
    install -d ${D}${bindir} ${D}/usr/share/netflix ${D}${libdir}/enigma2/python/Plugins/Extensions/Chromium
    cp -a --no-preserve=ownership ${S}/runtime/. ${D}/usr/share/netflix/
    cp -a --no-preserve=ownership ${S}/plugin/. ${D}${libdir}/enigma2/python/Plugins/Extensions/Chromium/
    ln -s /usr/share/netflix/bin ${D}${bindir}/netflix
    install -d ${D}/usr/share/netflix/dvb-video
    install -m 0755 ${B}/libchromium_dvb_video.so ${D}/usr/share/netflix/dvb-video/
    cat ${UNPACKDIR}/h264-only.js >> ${D}/usr/share/netflix/html/hisi_media_720p_cap.js
}
