SUMMARY = "Mali Valhall (CSF) kernel driver for amlx4sd boxes with S905X5M / S905A"
DESCRIPTION = "The same driver source as gtx-mali, built for GPUs with the command stream \
frontend (Mali-G310 of the S7D). It is installed next to mali_kbase under its own name; the \
device tree decides which of the two stays loaded. The GPU firmware mali_csffw.bin comes from \
the box's own Android: the boot menu copies it (read only) to amlx3sd/tee/."
require gtx-mali_44.0.bb
COMPATIBLE_MACHINE = "^amlx4sd$"
PR = "r1"
FILESEXTRAPATHS:prepend := "${THISDIR}/gtx-mali:"

# No exports: nothing uses them, and they would clash with those of mali_kbase.
EXTRA_OEMAKE:remove = "CONFIG_MALI_CSF_SUPPORT=n KCFLAGS=-DCONFIG_MALI_LOW_MEM=0"
EXTRA_OEMAKE += "CONFIG_MALI_CSF_SUPPORT=y 'KCFLAGS=-DCONFIG_MALI_LOW_MEM=0 -D__DISABLE_EXPORTS'"
# Loaded by amlx4sd-gpu, only where this GPU is.
KERNEL_MODULE_AUTOLOAD:remove = "mali_kbase"

do_configure:prepend() {
    find ${S}/midgard -name Kbuild -exec sed -i -E \
        -e 's/^( *)mali_kbase-(y|\$)/\1mali_kbase_csf-\2/' \
        -e 's/\+= mali_kbase\.o$/+= mali_kbase_csf.o/' {} +
}

do_install:append() {
    install -d ${D}${nonarch_base_libdir}/firmware
    ln -s /run/amlx3sd-tee/mali_csffw.bin ${D}${nonarch_base_libdir}/firmware/mali_csffw.bin
}
FILES:${PN} += "${nonarch_base_libdir}/firmware"
RDEPENDS:${PN} += "kernel-module-mali-kbase-csf"
