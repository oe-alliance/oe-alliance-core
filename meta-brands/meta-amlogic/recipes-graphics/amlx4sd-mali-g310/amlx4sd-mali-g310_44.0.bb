SUMMARY = "Mali-G310 EGL and OpenGL ES on the framebuffer for S905X5M / S905A"
DESCRIPTION = "Arm's Linux library for this GPU exists for GBM and Wayland only. libMali.so in \
/usr/lib/mali/valhall is a small layer over it that offers the fbdev interface of the Bifrost \
library, so Kodi, RetroArch and the other programs run unchanged (see amlx4sd-gpu)."
# The Arm library is closed; fbdev-egl.c is GPL-2.0-only.
require conf/license/license-close.inc
COMPATIBLE_MACHINE = "^amlx4sd$"
PACKAGE_ARCH = "${MACHINE_ARCH}"

GPU_REV = "2e7fc9325857953a3ced495b752d42e055bc9ddc"
SRC_URI = "file://fbdev-egl.c \
    https://raw.githubusercontent.com/CoreELEC/opengl-meson/${GPU_REV}/lib/arm64/valhall/r44p0/wayland/libMali_g310_dmaheap.so;name=mali;downloadfilename=libMali-g310-r44p0-wayland-drm.so"
SRC_URI[mali.sha256sum] = "bbcc35ca4cf902a80535a31f7c36e6dd417dd7452a43f7b5e4600fc4ace0f906"
S = "${UNPACKDIR}"

# EGL and OpenGL ES headers; the libraries the Arm library needs.
DEPENDS = "gtx-mali-fbdev libdrm wayland patchelf-native"
do_configure[noexec] = True

do_compile() {
    cp ${S}/libMali-g310-r44p0-wayland-drm.so ${B}/libMali-g310.so
    # Both files would be libMali.so to the loader.
    patchelf --set-soname libMali-g310.so ${B}/libMali-g310.so
    ${CC} ${CFLAGS} ${LDFLAGS} -Wall -Wextra -fPIC -fvisibility=hidden -shared -Wl,-soname,libMali.so \
        -Wl,--no-as-needed -Wl,--allow-shlib-undefined -Wl,-rpath,${libdir}/mali/valhall \
        -o ${B}/libMali.so ${S}/fbdev-egl.c -L${B} -l:libMali-g310.so -ldl -lpthread
}

do_install() {
    install -Dm0755 ${B}/libMali.so ${D}${libdir}/mali/valhall/libMali.so
    install -Dm0755 ${B}/libMali-g310.so ${D}${libdir}/mali/valhall/libMali-g310.so
}

FILES:${PN} = "${libdir}/mali"
# gtx-mali-fbdev provides libMali.so; these two are for the G310 only.
PRIVATE_LIBS = "libMali.so libMali-g310.so"
RDEPENDS:${PN} = "wayland libdrm libstdc++"
INSANE_SKIP:${PN} += "already-stripped ldflags useless-rpaths file-rdeps dev-so"
