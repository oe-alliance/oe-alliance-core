SUMMARY = "Linux 3.10 of LibreELEC for the WeTek Play (Amlogic AML8726-MX)"
DESCRIPTION = "The Amlogic kernel LibreELEC 9.0 used for the first WeTek \
Play, with its patches and what Enigma2 needs on top. Mainline has no video \
output and no video decoder for the Meson6 and dropped the SoC since."
LICENSE = "GPL-2.0-only"
LIC_FILES_CHKSUM = "file://COPYING;md5=d7810fab7487fb0aad327b76f1be7cd7"

inherit kernel kernel-fixups

COMPATIBLE_MACHINE = "^wetekplay$"
PR = "r15"

# packages/linux/package.mk of LibreELEC 9.0, LINUX="amlogic-3.10"
LE_REV = "95ba9d626c0fce672caa296f5911ab9190881642"
# github.com/LibreELEC/linux-amlogic, branch amlogic-3.10.y, from their mirror
SRC_URI = "https://sources.libreelec.tv/mirror/linux/linux-amlogic-3.10-${LE_REV}.tar.gz \
    file://libreelec-wetek-play.config \
    file://wetekplay.cfg \
    ${KERNEL_PATCH_FIX_HEADER} \
    ${KERNEL_PATCH_FIX_CONSTEXPR} \
    ${KERNEL_PATCH_FIX_MODULE_ATTRIBUTES} \
    ${KERNEL_PATCH_BINUTILS241_V2} \
    ${KERNEL_PATCH_MISC_FIX_LINKER} \
    "
SRC_URI[sha256sum] = "df34b086993fd3552efae92d84d28990a61a1ca79a8703a4b64241ab80e3b6db"

# LibreELEC patches (projects/WeTek_Play), then the meta-wetek patches
require linux-wetekplay-patches.inc

S = "${UNPACKDIR}/linux-amlogic-${LE_REV}"
B = "${WORKDIR}/build"

LINUX_VERSION = "${PV}"
KERNEL_IMAGETYPE = "zImage"

# The vendor code is older than the errors of today's compilers
export KCFLAGS = "-std=gnu17 -w -Wno-error=incompatible-pointer-types -Wno-error=int-conversion \
-Wno-error=implicit-function-declaration -Wno-error=implicit-int -Wno-error=return-mismatch"

# The initramfs that starts the slot is part of the kernel image: the vendor
# U-Boot loads one file, kernel.img (wetekplay-kernel-bin)
INITRAMFS_IMAGE = "wetekplay-slot-initramfs"
INITRAMFS_IMAGE_BUNDLE = "1"

WETEKPLAY_DTS = "arch/arm/boot/dts/amlogic/wetekplay.dts"

do_configure:prepend() {
    install -m 0644 ${UNPACKDIR}/libreelec-wetek-play.config ${B}/.config
    ${S}/scripts/kconfig/merge_config.sh -m -O ${B} ${B}/.config ${UNPACKDIR}/wetekplay.cfg
}

# Plain device tree source: the make rules of the vendor for its .dtd files
# are not used
do_compile:append() {
    ${B}/scripts/dtc/dtc -I dts -O dtb -o ${B}/wetekplay.dtb ${S}/${WETEKPLAY_DTS}
}

do_deploy:append() {
    install -m 0644 ${B}/wetekplay.dtb ${DEPLOYDIR}/wetekplay.dtb
}

# Objects without source for modules of the vendor, not for the package
do_install:append() {
    rm -f ${D}${nonarch_base_libdir}/modules/${KERNEL_VERSION}/build ${D}${nonarch_base_libdir}/modules/${KERNEL_VERSION}/source
}

do_rm_work() {
}
