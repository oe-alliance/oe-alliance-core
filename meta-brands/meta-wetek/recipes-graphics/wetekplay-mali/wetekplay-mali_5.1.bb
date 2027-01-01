SUMMARY = "Mali EGL and OpenGL ES 2.0 of the first WeTek Play and WeTek Core"
DESCRIPTION = "The library of ARM for the Mali-400 MP2 of the AML8726-MX or the \
Mali-450 of the S812, release r5p1 for the framebuffer, from LibreELEC 9.0. It fits the mali module \
of the kernel. Programs draw into /dev/fb0."
require conf/license/license-close.inc
COMPATIBLE_MACHINE = "^wetek-linux310$"
PACKAGE_ARCH = "${MACHINE_ARCH}"
PR = "r2"

DEPENDS = "patchelf-native"
PROVIDES += "virtual/egl virtual/libgles1 virtual/libgles2"
RPROVIDES:${PN} += "libegl libegl1 libgles1 libglesv1-cm1 libgles2 libglesv2-2 virtual-egl virtual-libgles1 virtual-libgles2"
RDEPENDS:${PN} += "kernel-module-mali"

LIB = "opengl-meson-6-r5p1-02rel0-armhf"
LIB:wetek-meson8 = "opengl-meson-8-r5p1-02rel0-armhf"
LIB_SHA256 = "de38a1fa23191bd5de5c85c66627d4537775ee4634b71baa8d0e241b8b9d4ba2"
LIB_SHA256:wetek-meson8 = "717739c9f65f6782e3185aad09d01f228873315f70f9a58c0526b9e63a6e386f"
# the headers and pkg-config files that come with the library are too old for
# Kodi. Those of the later boxes fit, without GLES3, which the GPU does not have
GPU_REV = "8bfb8ebe38f615907852ada7ff375a04f53f3e81"
SRC_URI = "https://sources.libreelec.tv/mirror/opengl-meson/${LIB}.tar.xz;name=lib \
    ${AMLOGIC_SOURCE_MIRROR}/opengl-meson-${GPU_REV}.tar.gz;name=headers \
"
SRC_URI[lib.sha256sum] = "${LIB_SHA256}"
SRC_URI[headers.sha256sum] = "9468dad254ef7b2486f738f594c5a78fbb1926a6661923ae10054d9960978ec7"
S = "${UNPACKDIR}"

do_configure[noexec] = True
do_compile[noexec] = True

do_install() {
    install -d ${D}${includedir} ${D}${libdir}/pkgconfig ${D}${sysconfdir}/udev/rules.d
    for api in EGL GLES GLES2 KHR; do
        cp -R --no-preserve=ownership ${S}/opengl-meson-${GPU_REV}/include/$api ${D}${includedir}/
    done
    install -m 0644 ${S}/opengl-meson-${GPU_REV}/include/EGL_platform/platform_fbdev/*.h ${D}${includedir}/EGL/
    install -m 0644 ${S}/opengl-meson-${GPU_REV}/lib/pkgconfig/egl.pc \
        ${S}/opengl-meson-${GPU_REV}/lib/pkgconfig/glesv2.pc ${D}${libdir}/pkgconfig/

    # it has no SONAME: programs would ask for the path they were linked with
    install -m 0755 ${S}/${LIB}/usr/lib/libMali.so ${D}${libdir}/
    patchelf --set-soname libMali.so ${D}${libdir}/libMali.so
    # it does not need the executable stack its assembler parts ask for, and
    # glibc refuses to load such a library later on (Chromium)
    patchelf --clear-execstack ${D}${libdir}/libMali.so
    for lib in libEGL.so.1 libGLESv1_CM.so.1 libGLESv2.so.2; do
        ln -s libMali.so ${D}${libdir}/$lib
        ln -s $lib ${D}${libdir}/${lib%.*}
    done

    echo 'KERNEL=="mali", MODE="0660", GROUP="video"' > ${D}${sysconfdir}/udev/rules.d/50-mali.rules
}

# libMali loads libGLESv2.so and libGLESv1_CM.so by these names for a context
FILES:${PN} = "${libdir}/*.so ${libdir}/*.so.* ${sysconfdir}/udev"
FILES:${PN}-dev = "${includedir} ${libdir}/pkgconfig"

INHIBIT_PACKAGE_STRIP = True
INHIBIT_PACKAGE_DEBUG_SPLIT = True
INSANE_SKIP:${PN} += "already-stripped dev-so ldflags 32bit-time textrel"
