SRCDATE = "20200723.r0"

require gb-v3ddriver.inc

SRC_URI[md5sum] = "da9130fa2b3523e3411e9e00b73e743c"
SRC_URI[sha256sum] = "ebe1dd749ee77af3895a2ea0707237d5ce04f3b67f1d779ede31c75d84bb84f4"
COMPATIBLE_MACHINE = "^(gbquad4k|gbue4k)$"

inherit e2egl-gles
E2EGL_GLES_TYPE = "v3d"
