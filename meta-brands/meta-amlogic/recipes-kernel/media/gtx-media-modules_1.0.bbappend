# amlx3sd: interim fixes until they are merged into
# github.com/oe-alliance-kernels/gtx-media-modules (they apply to GT Combo too).
FILESEXTRAPATHS:prepend:amlx3sd := "${THISDIR}/gtx-media-modules:"
SRC_URI:append:amlx3sd = " file://0001-vh265-reallocate-swap-ucode-buffer.patch"

# Decoder firmware local until amlx3sd-vdec-tee has loaded the box's own through the TEE.
SRC_URI:append:amlx3sd = " file://amlx3sd-video-firmware.conf"
do_install:append:amlx3sd() {
    install -Dm0644 ${UNPACKDIR}/amlx3sd-video-firmware.conf ${D}${sysconfdir}/modprobe.d/amlx3sd-video-firmware.conf
}
FILES:${PN}-video-firmware:append:amlx3sd = " ${sysconfdir}/modprobe.d/amlx3sd-video-firmware.conf"
