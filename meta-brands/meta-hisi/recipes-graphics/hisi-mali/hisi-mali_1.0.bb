SUMMARY = "EGL and OpenGL ES for the GPU of the Hi3798CV200 (Mali-T720) and the Hi3798MV200 (Mali-450)"
DESCRIPTION = "Closed library of ARM for the framebuffer: r12p1 with OpenGL ES 3.1 for the Mali-T720, r7p0 with \
OpenGL ES 2.0 for the Mali-450. It belongs to the GPU driver of hisi-msp, both are parts of the same SDK."
SECTION = "libs"
require recipes-kernel/hisi-msp/hisi-sdk.inc
LICENSE = "LicenseRef-Proprietary"
LIC_FILES_CHKSUM = "file://source/msp/api/gpu/LICENCE;md5=89ef7e82fd66c8bfe704bd38ad013455"
SRC_URI:remove = "file://make-config.sh"
SRC_URI += "file://hisi-egl.c"
COMPATIBLE_MACHINE = "^(abcomtwo|xsariusq8)$"

DEPENDS = "patchelf-native"
PROVIDES = "virtual/egl virtual/libgles1 virtual/libgles2"
RPROVIDES:${PN} = "virtual-egl virtual-libgles1 virtual-libgles2 libMali.so libmali.so \
    libEGL.so libEGL.so.1 libEGL.so.1.4 libGLESv1_CM.so libGLESv1_CM.so.1 libGLESv1_CM.so.1.1 \
    libGLESv2.so libGLESv2.so.2 libGLESv2.so.2.0"
RDEPENDS:${PN} = "hisi-msp"

GPU = "${S}/source/msp/api/gpu"

MALI:hisi3798cv200 = "mali700"
MALI_LIBRARY:hisi3798cv200 = "libmali.so"
MALI_NAME:hisi3798cv200 = "Mali-T720"
MALI_GLES2:hisi3798cv200 = "3.1"
MALI_HEADERS:hisi3798cv200 = "EGL GLES GLES2 GLES3 KHR"

MALI:hisi3798mv200 = "mali450"
MALI_LIBRARY:hisi3798mv200 = "libMali.so"
MALI_NAME:hisi3798mv200 = "Mali-450"
MALI_GLES2:hisi3798mv200 = "2.0"
MALI_HEADERS:hisi3798mv200 = "EGL GLES GLES2 KHR"

do_configure[noexec] = True

# libEGL.so.1: a window for programs that ask for the native window 0, see hisi-egl.c
do_compile() {
    install -d ${B}/egl
    install -m 0755 ${GPU}/lib/platform_fbdev/arm-histbv320-linux/${MALI}/${MALI_LIBRARY} ${B}/egl/libMali.so
    # the library has no name of its own, programs would then ask for the path it had at build time
    patchelf --set-soname libMali.so ${B}/egl/libMali.so
    # eglplatform.h of the framebuffer, before the one of the SDK
    install -d ${B}/egl/include/EGL
    cp ${GPU}/include/EGL/platform_fbdev/EGL/${MALI}/*.h ${B}/egl/include/EGL/
    ${CC} ${CFLAGS} ${LDFLAGS} -DEGL_FBDEV -I${B}/egl/include -I${GPU}/include \
        -fPIC -shared -fvisibility=hidden -Wl,-soname,libEGL.so.1 \
        -o ${B}/egl/libEGL.so.1.4 ${UNPACKDIR}/hisi-egl.c -L${B}/egl -Wl,--no-as-needed \
        -Wl,--unresolved-symbols=ignore-in-shared-libs -lMali -ldl
}

do_install() {
    install -d ${D}${libdir}
    install -m 0755 ${B}/egl/libMali.so ${B}/egl/libEGL.so.1.4 ${D}${libdir}/
    ln -s libEGL.so.1.4 ${D}${libdir}/libEGL.so.1
    # one library for all interfaces, the names are those of the other HiSilicon receivers.
    # Programs are linked with it directly, libEGL.so.1 is for those that load EGL by name.
    for link in libmali.so libEGL.so libGLESv1_CM.so.1.1 libGLESv1_CM.so.1 \
        libGLESv1_CM.so libGLESv2.so.2.0 libGLESv2.so.2 libGLESv2.so; do
        ln -s libMali.so ${D}${libdir}/$link
    done

    for dir in ${MALI_HEADERS}; do
        install -d ${D}${includedir}/$dir
        install -m 0644 ${GPU}/include/$dir/*.h ${D}${includedir}/$dir/
    done
    # eglplatform.h of the framebuffer: the native window is a struct fbdev_window
    install -m 0644 ${GPU}/include/EGL/platform_fbdev/EGL/${MALI}/*.h ${D}${includedir}/EGL/

    install -d ${D}${libdir}/pkgconfig
    for lib in "egl EGL 1.4" "glesv1_cm GLESv1_CM 1.1" "glesv2 GLESv2 ${MALI_GLES2}"; do
        set -- $lib
        printf "prefix=%s\nlibdir=%s\nincludedir=%s\n\nName: %s\nDescription: %s of the ${MALI_NAME}\nVersion: %s\nLibs: -L\${libdir} -l%s\nCflags: -I\${includedir}\n" \
            "${prefix}" "${libdir}" "${includedir}" "$1" "$2" "$3" "$2" > ${D}${libdir}/pkgconfig/$1.pc
    done
}

SOLIBS = ".so"
FILES_SOLIBSDEV = ""
FILES:${PN} = "${libdir}/*.so*"
FILES:${PN}-dev = "${includedir} ${libdir}/pkgconfig"

# prebuilt, needs no newer C library than 2.7
EXCLUDE_FROM_SHLIBS = "1"
INHIBIT_PACKAGE_STRIP = True
INHIBIT_PACKAGE_DEBUG_SPLIT = True
INHIBIT_SYSROOT_STRIP = True
INSANE_SKIP:${PN} += "already-stripped dev-so ldflags file-rdeps textrel 32bit-time"
