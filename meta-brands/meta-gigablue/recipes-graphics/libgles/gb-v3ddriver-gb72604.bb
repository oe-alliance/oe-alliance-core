SRCDATE = "20200723.r0"

require gb-v3ddriver.inc

SRC_URI[md5sum] = "93b06baa4dd3ec1c4025fbaf5b0ef4a8"
SRC_URI[sha256sum] = "030f342fda215b83691d307d9db90a129dd11fa328ec040a831c41050a0a0460"
COMPATIBLE_MACHINE = "^gbx34k$"

inherit e2egl-gles
E2EGL_GLES_TYPE = "v3d"
