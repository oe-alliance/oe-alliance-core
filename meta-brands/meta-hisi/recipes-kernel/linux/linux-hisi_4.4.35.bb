SUMMARY = "Linux kernel of the HiSilicon receivers with open drivers"
DESCRIPTION = "HiSilicon 4.4.35 as released for the Hi3798 receivers. The media drivers are built \
separately from the SDK (hisi-msp)."
SECTION = "kernel"
LICENSE = "GPL-2.0-only"
LIC_FILES_CHKSUM = "file://COPYING;md5=d7810fab7487fb0aad327b76f1be7cd7"
COMPATIBLE_MACHINE = "^(abcomtwo|xsariusq8)$"

inherit kernel machine_kernel_pr kernel-fixups kernel-devicetree
MACHINE_KERNEL_PR:append = ".0"

SRCDATE = "20180828"
SRC_URI = "https://source.mynonpublic.com/dinobot/dinobot-linux-${PV}-${SRCDATE}.tar.gz \
    file://defconfig \
    file://0001-ARM-hi3798cv2x-boot-secondary-cores-under-secure-OS.patch \
    file://0002-ARM-keep-modules-within-reach-of-the-kernel-text.patch \
    file://0004-makefile-disable-warnings.patch \
    file://0005-kallsyms-allow-bigger-ksym_name_len.patch \
    file://0006-dvb-core-demux-source-and-descrambler-mode.patch \
    file://0007-Bluetooth-btrtl-firmware-for-the-RTL8822B-and-RTL8822C.patch \
    file://0008-ARM-hi3798mv2x-boot-secondary-cores-under-secure-OS.patch \
    file://0009-media-dvbsky-give-the-bulk-stream-more-room.patch \
    file://0010-dvb-core-keep-adapter-0-for-the-receiver.patch \
    file://0011-dvb_frontend-report-the-lock-of-a-slow-frontend-when-it-comes.patch \
    file://0012-media-dvbsky-empty-the-control-endpoint-before-the-first-command.patch \
    ${KERNEL_PATCH_WIFI_EXTAUTH_44} \
    ${KERNEL_PATCH_WIFI_COMPAT} \
    ${KERNEL_PATCH_FIX_ATTRIBUTES_GCC9} \
    ${KERNEL_PATCH_FIX_LOG2} \
    ${KERNEL_PATCH_BINUTILS241_V3} \
    ${KERNEL_PATCH_WIFI_CFG80211} \
"
SRC_URI[sha256sum] = "32a8caabfba94d81b649de8dd62cc5b02e1d750cad8d2676e98e242a944273a3"

# hisi-reader plays the mixed sound to it, BTAudioConnect records it for Bluetooth
KERNEL_MODULE_AUTOLOAD += "snd-aloop"
KERNEL_MODULE_PROBECONF += "snd-aloop"
# card 0 is the HDMI and S/PDIF sound of hisi-msp
module_conf_snd-aloop = "options snd-aloop index=1 pcm_substreams=1"

S = "${UNPACKDIR}/linux-${PV}"
B = "${WORKDIR}/build"
export OS = "Linux"
KERNEL_OBJECT_SUFFIX = "ko"

# The media drivers are out of the tree, only a broken link is left of them.
do_patch:append() {
    import os
    link = d.expand("${S}/drivers/msp")
    if os.path.islink(link):
        os.unlink(link)
}

# for the boot menu in the initramfs, the driver of the remote control needs it
do_deploy:append() {
    install -m 0644 ${D}${nonarch_base_libdir}/modules/${KERNEL_VERSION}/kernel/drivers/media/rc/rc-core.ko ${DEPLOYDIR}/
}

# hisi-msp needs the prepared kernel tree
do_rm_work() {
}
