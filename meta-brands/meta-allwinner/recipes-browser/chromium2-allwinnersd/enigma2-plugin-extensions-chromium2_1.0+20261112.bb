SUMMARY = "Chromium2 framebuffer browser and YouTube TV for the Allwinner SD image"
DESCRIPTION = "The Chromium2 build of the GTMedia Combo (ozone platform egl, \
made for the Mali fbdev driver) with a small EGL layer that runs it on Panfrost \
and Mesa: windows become pbuffers that Panfrost copies into the OSD pages of \
/dev/fb0 (dma-buf of the e2osd of sun4i-drm, kernel patch 0002). A copy of the \
amlgx recipe (meta-amlogic, chromium2-amlgx) and of the WeTek Play2 recipe \
(meta-wetek): keep them in step; the GT recipe (chromium2) stays as it is."
require conf/license/license-close.inc
LICENSE = "MIT AND LicenseRef-Proprietary"
LIC_FILES_CHKSUM += "file://${UNPACKDIR}/chromium2-egl-fbdev.c;beginline=1;endline=1;md5=6ec41034e04432ee375d0e14fba596f4"
COMPATIBLE_MACHINE = "^allwinnersd$"
PACKAGE_ARCH = "${MACHINE_ARCH}"
require conf/python/python3-compileall.inc

# the archive of the GT (meta-amlogic), from AMLOGIC_SOURCE_MIRROR
SRC_URI = "${AMLOGIC_SOURCE_MIRROR}/chromium2-fb-dream.tar.gz \
           file://chromium2-egl-fbdev.c \
"
SRC_URI[sha256sum] = "d1dd15e4ac58835232efdcf97efe794ef5f6a6dca69f36898b233aa696493b21"
S = "${UNPACKDIR}"

DEPENDS = "virtual/egl virtual/libgles2"
RDEPENDS:${PN} = "libegl-mesa libgles2-mesa libgallium kernel-module-panfrost \
    nss nspr alsa-lib expat fontconfig python3-core python3-netserver curl"
RPROVIDES:${PN} += "enigma2-plugin-extensions-chromium"
RCONFLICTS:${PN} += "enigma2-plugin-extensions-chromium enigma2-plugin-extensions-netflix"
RREPLACES:${PN} += "enigma2-plugin-extensions-chromium"

INHIBIT_PACKAGE_STRIP = True
INHIBIT_PACKAGE_DEBUG_SPLIT = True
# Chromium locates its private SwiftShader libraries relative to the binary.
INSANE_SKIP:${PN} += "already-stripped dev-so libdir ldflags"
# the EGL layer has the soname of Mesa's libEGL, for Chromium only
PRIVATE_LIBS = "libEGL.so.1"
FILES:${PN} += "/usr/share/netflix ${libdir}/enigma2/python/Plugins/Extensions/Chromium"

do_compile() {
    ${CC} ${CFLAGS} ${LDFLAGS} -fPIC -shared -Wl,-soname,libEGL.so.1 \
        -DREAL_EGL='"${libdir}/libEGL.so.1"' -DEGL_NO_X11 \
        -o ${B}/libEGL.so.1 ${S}/chromium2-egl-fbdev.c -ldl -lGLESv2
}

do_install() {
    install -d ${D}${bindir} ${D}/usr/share/netflix ${D}${libdir}/enigma2/python/Plugins/Extensions/Chromium
    cp -a --no-preserve=ownership ${S}/runtime/. ${D}/usr/share/netflix/
    cp -a --no-preserve=ownership ${S}/plugin/. ${D}${libdir}/enigma2/python/Plugins/Extensions/Chromium/
    ln -s /usr/share/netflix/bin ${D}${bindir}/netflix

    # found before Mesa's through the library path the plugin sets
    install -m 0755 ${B}/libEGL.so.1 ${D}/usr/share/netflix/libEGL.so.1
}
