SRCDATE = "20250217"

require airdigital-v3ddriver.inc

SRC_URI[md5sum] = "30fac066aaff6fb05adf81bb570a4f7a"
SRC_URI[sha256sum] = "fc06f47c9791c3aea0d696e1c04e2a2af950beca493bcfa563968b94d23d1a19"

COMPATIBLE_MACHINE = "h17"

inherit e2egl-gles
E2EGL_GLES_TYPE = "v3d"
E2EGL_GLES_HEADERS = "nexus"
