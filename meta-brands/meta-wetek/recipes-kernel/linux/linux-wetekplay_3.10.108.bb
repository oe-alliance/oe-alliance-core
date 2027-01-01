SUMMARY = "Linux 3.10 of LibreELEC for the first WeTek Play and WeTek Core"
DESCRIPTION = "The Amlogic kernel LibreELEC 9.0 used for the first WeTek \
Play (AML8726-MX, Meson6) and the first WeTek Core (S812-H, Meson8m2), with its \
patches and what Enigma2 needs on top. Mainline has no video output and no \
video decoder for them and dropped the Meson6 since."
LICENSE = "GPL-2.0-only"
LIC_FILES_CHKSUM = "file://COPYING;md5=d7810fab7487fb0aad327b76f1be7cd7"

inherit kernel kernel-fixups

COMPATIBLE_MACHINE = "^wetek-linux310$"
PR = "r19"

# packages/linux/package.mk of LibreELEC 9.0, LINUX="amlogic-3.10"
LE_REV = "95ba9d626c0fce672caa296f5911ab9190881642"
# github.com/LibreELEC/linux-amlogic, branch amlogic-3.10.y, from their mirror
SRC_URI = "https://sources.libreelec.tv/mirror/linux/linux-amlogic-3.10-${LE_REV}.tar.gz \
    ${@' '.join('file://' + f for f in d.getVar('WETEK_KCONFIG').split())} \
    ${KERNEL_PATCH_FIX_HEADER} \
    ${KERNEL_PATCH_FIX_CONSTEXPR} \
    ${KERNEL_PATCH_FIX_MODULE_ATTRIBUTES} \
    ${KERNEL_PATCH_BINUTILS241_V2} \
    ${KERNEL_PATCH_MISC_FIX_LINKER} \
    "
SRC_URI[sha256sum] = "df34b086993fd3552efae92d84d28990a61a1ca79a8703a4b64241ab80e3b6db"

# LibreELEC patches (projects/WeTek_Play, WeTek_Core) and the meta-wetek patches
require linux-wetekplay-patches.inc

S = "${UNPACKDIR}/linux-amlogic-${LE_REV}"
B = "${WORKDIR}/build"

LINUX_VERSION = "${PV}"
# the bare Image for the boot image of the Core (wetekplay-kernel-bin)
KERNEL_IMAGETYPE = "${@'Image' if d.getVar('WETEK_KERNEL_FORMAT') == 'bootimg' else 'zImage'}"

# The vendor code is older than the errors of today's compilers
export KCFLAGS = "-std=gnu17 -w -Wno-error=incompatible-pointer-types -Wno-error=int-conversion \
-Wno-error=implicit-function-declaration -Wno-error=implicit-int -Wno-error=return-mismatch"

# The initramfs that starts the slot is part of the kernel image: the vendor
# U-Boot loads one file, kernel.img (wetekplay-kernel-bin)
INITRAMFS_IMAGE = "wetekplay-slot-initramfs"
INITRAMFS_IMAGE_BUNDLE = True

# the first file is the configuration of LibreELEC, the others go on top
do_configure:prepend() {
    set -- ${WETEK_KCONFIG}
    install -m 0644 ${UNPACKDIR}/$1 ${B}/.config
    shift
    for fragment in "$@"; do
        ${S}/scripts/kconfig/merge_config.sh -m -O ${B} ${B}/.config ${UNPACKDIR}/$fragment
    done
}

# Plain device tree source: the make rules of the vendor for its .dtd files
# are not used
do_compile:append() {
    ${B}/scripts/dtc/dtc -I dts -O dtb -o ${B}/${WETEK_DTS}.dtb ${S}/arch/arm/boot/dts/amlogic/${WETEK_DTS}.dts
}

do_deploy:append() {
    install -m 0644 ${B}/${WETEK_DTS}.dtb ${DEPLOYDIR}/${WETEK_DTS}.dtb
}

# Objects without source for modules of the vendor, not for the package
do_install:append() {
    rm -f ${D}${nonarch_base_libdir}/modules/${KERNEL_VERSION}/build ${D}${nonarch_base_libdir}/modules/${KERNEL_VERSION}/source
}

do_rm_work() {
}
