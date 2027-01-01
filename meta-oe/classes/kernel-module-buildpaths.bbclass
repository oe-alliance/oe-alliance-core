# Out-of-tree kernel modules are built with absolute paths from WORKDIR,
# map them so the binaries do not reference the build directory.
# Only target recipes build kernel modules; keeping KCFLAGS target-only avoids
# STAGING_KERNEL_DIR (and therefore MACHINE) leaking into native task
# signatures, so native tools can be reused from sstate across machines.
KCFLAGS:append:class-target = " -ffile-prefix-map=${WORKDIR}=${TARGET_DBGSRC_DIR} -ffile-prefix-map=${STAGING_KERNEL_DIR}=${TARGET_DBGSRC_DIR}"
export KCFLAGS
