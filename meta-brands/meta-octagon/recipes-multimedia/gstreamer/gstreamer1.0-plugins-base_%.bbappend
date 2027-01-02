# kmssink allocates its scanout buffers through the DRM dumb allocator
# in libgstallocators, which is only built when libdrm is available.
PACKAGECONFIG:append:sf8008 = " drm"
PACKAGECONFIG[drm] = "-Ddrm=enabled,-Ddrm=disabled,libdrm"
