FILESEXTRAPATHS:prepend := "${THISDIR}/files:"

SRC_URI += "file://0003-Allow-enable-DRI-without-DRI-drivers.patch"
# Mesa as the GL implementation (MESA_SOC_GL = "0") needs the GL entry
# points in eglGetProcAddress that 0003 drops
SRC_URI += "${@'file://0004-egl-look-up-GL-entry-points-for-Mesa-GL.patch' if d.getVar('MESA_SOC_GL') == '0' else ''}"

PACKAGECONFIG[dri-no-drivers] = "-Ddri=true -Ddri-drivers=${@strip_comma('${DRIDRIVERS}')}, -Ddri=false -Ddri-drivers='', xorgproto libdrm"

do_compile:prepend() {
    ln -sfr ${S}/src/gallium/frontends/dri/dri_util.h ${S}/src/egl/drivers/dri2/dri_util.h
}

do_configure:prepend() {
    install -d ${S}/src/mapi/new
    ln -sfr ${S}/src/mesa/glapi/new/genCommon.py ${S}/src/mapi/new/genCommon.py
}

# Most receivers take EGL, GLES and GBM from the SoC vendor. Machines whose
# GPU runs on Mesa itself (e.g. Lima on Amlogic) set MESA_SOC_GL = "0".
MESA_SOC_GL ??= "1"

do_install:append() {
    [ "${MESA_SOC_GL}" = "1" ] || return 0
    # Remove Mesa libraries (EGL, GLESv1, GLESv2, GBM)
    # provided by SOC
    rm -f ${D}${libdir}/libGLESv1_CM.*
    rm -f ${D}${libdir}/libEGL.so.*
    rm -f ${D}${libdir}/libEGL.so
    rm -f ${D}${libdir}/libgbm.so.*
    rm -f ${D}${libdir}/libgbm.so
    rm -f ${D}${libdir}/libGLESv1*.so.*
    rm -f ${D}${libdir}/libGLESv2.so.*
    rm -f ${D}${libdir}/libGLESv2.so
}

PROVIDES:remove = "${@'virtual/libgles1 virtual/libgles2 virtual/egl virtual/libgbm' if d.getVar('MESA_SOC_GL') == '1' else ''}"
PROVIDES += "virtual/egl-native virtual/nativesdk-egl"

# Match the runtime aliases used by libretro only when Mesa supplies the libraries.
RPROVIDES:libegl-mesa:append:class-target = "${@' virtual-egl' if d.getVar('MESA_SOC_GL') == '0' else ''}"
RPROVIDES:libgles2-mesa:append:class-target = "${@' virtual-libgles2' if d.getVar('MESA_SOC_GL') == '0' else ''}"

REQUIRED_DISTRO_FEATURES = ""
ANY_OF_DISTRO_FEATURES:class-target = ""

PACKAGECONFIG:class-target = "opengl egl gles gbm dri-no-drivers gallium zlib"

RREPLACES:${PN} = "airdigital-mali-utgard-headers airdigital-v3ddriver-headers hd-v3ddriver-headers gfutures-mali-utgard-headers ceryon-v3ddriver-headers xtrend-v3ddriver-headers skylake-v3ddriver-headers formuler-v3ddriver-headers ax-v3ddriver-headers"
RCONFLICTS:${PN} = "airdigital-mali-utgard-headers airdigital-v3ddriver-headers hd-v3ddriver-headers gfutures-mali-utgard-headers ceryon-v3ddriver-headers xtrend-v3ddriver-headers skylake-v3ddriver-headers formuler-v3ddriver-headers ax-v3ddriver-headers"

DRIDRIVERS ??= ""
DRIDRIVERS:append:x86:class-target = ",r100,r200,nouveau,i965"
DRIDRIVERS:append:x86-64:class-target = ",r100,r200,nouveau,i965"
