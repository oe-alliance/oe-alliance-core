# Interim fixes until they are merged into github.com/oe-alliance-kernels/gtx-media-modules.
FILESEXTRAPATHS:prepend := "${THISDIR}/gtx-media-modules:"
# All boxes: 8-bit interlaced HEVC below 4K (e.g. on 16E) restarted the box, the swap
# ucode was copied to NULL. Found on amlx3sd, reported on GT Combo; same code in the
# 5.15.196 branch of the GTX Combo.
SRC_URI += "file://0001-vh265-reallocate-swap-ucode-buffer.patch"
PR:append:gtcombo = ".1"
PR:append:gtxcombo = ".1"

# Decoder firmware local until amlx3sd-vdec-tee has loaded the box's own through the TEE.
SRC_URI:append:amlsd = " file://amlx3sd-video-firmware.conf"
do_install:append:amlsd() {
    install -Dm0644 ${UNPACKDIR}/amlx3sd-video-firmware.conf ${D}${sysconfdir}/modprobe.d/amlx3sd-video-firmware.conf
}
FILES:${PN}-video-firmware:append:amlsd = " ${sysconfdir}/modprobe.d/amlx3sd-video-firmware.conf"

# S905X4 (SC2): AV1 is the decoder that sets it apart from S905X3 boxes. Video only for
# frame-based players (gtx-player-video, dvbvideosink --with-av1).
EXTRA_OEMAKE:append:amlx4sd = " CONFIG_AMLOGIC_MEDIA_VDEC_AV1=m"
KERNEL_MODULE_AUTOLOAD:append:amlx4sd = " amvdec_av1"
# The AV1 microcode the TEE loads comes from the box's Android firmware package and
# predates the driver's efficiency mode: with it on, the driver leaves the stream start
# code at a test value and the microcode never finds a sequence header (status 0x25).
KERNEL_MODULE_PROBECONF:append:amlx4sd = " amvdec_av1"
module_conf_amvdec_av1:amlx4sd = "options amvdec_av1 efficiency_mode=0"
do_compile:append:amlx4sd() {
    test -s "${S}/drivers/frame_provider/decoder/vav1/amvdec_av1.ko" || bbfatal "Kbuild did not produce amvdec_av1.ko"
}

# SC2 (S905X4): aml_hardware_dmx is the SM1 demux. It finds no hardware there and
# registers the same driver name as the kernel's SC2 demux, which takes its place.
KERNEL_MODULE_AUTOLOAD:remove:amlogic-sc2 = "aml_hardware_dmx"
RDEPENDS:${PN}:remove:amlogic-sc2 = "kernel-module-aml-hardware-dmx"
# The module class makes ${PN} depend on every module it installs: do not install it.
do_install:append:amlogic-sc2() {
    rm -f ${D}${nonarch_base_libdir}/modules/${KERNEL_VERSION}/extra/stream_input/parser/hw_demux/aml_hardware_dmx.ko
}
# media_sync takes demux_get_pcr from the demux; on SC2 the kernel's SC2 demux has it.
# The dependency comes from modinfo during the module split, so correct it afterwards.
PACKAGESPLITFUNCS:append:amlogic-sc2 = " gtx_media_sc2_demux_rdepends"
python gtx_media_sc2_demux_rdepends() {
    kv = d.getVar("KERNEL_VERSION")
    for pkg in (d.getVar("PACKAGES") or "").split():
        rdepends = bb.utils.explode_dep_versions2(d.getVar("RDEPENDS:" + pkg) or "")
        if rdepends.pop("kernel-module-aml-hardware-dmx-" + kv, None) is not None:
            rdepends["kernel-module-amlogic-dvb-demux-" + kv] = []
            d.setVar("RDEPENDS:" + pkg, bb.utils.join_deps(rdepends, commasep=False))
}
