SRCDATE = "20250326.r0"

require vuplus-v3ddriver.inc

SRC_URI[md5sum] = "5a1caaadaf1dd6842200d86de406dab0"
SRC_URI[sha256sum] = "1b2ce9d5457292f2c704020bad1427dba15774c879e83365b9af3cdcb461ba15"
COMPATIBLE_MACHINE = "^(vuduo4klite)$"

inherit e2egl-gles
E2EGL_GLES_TYPE = "v3d"
