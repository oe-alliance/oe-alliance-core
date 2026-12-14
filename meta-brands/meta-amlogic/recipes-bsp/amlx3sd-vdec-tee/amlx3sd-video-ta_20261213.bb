SUMMARY = "amlx3sd: newer trusted application for the video decoder firmware"
DESCRIPTION = "Amlogic signed trusted application (526fc4fc-7ee6-4a12-96e3-83da9565bce8) that loads the signed video decoder firmware package into the secure OS, taken from the Android of a Mecool KM1. Older BL32 builds (Octagon Spirit, TA v0.2) take this image's firmware package (v0.4) only with a warning and then fail on every HEVC picture. amlx3sd-vdec-tee tries this one first and falls back to the box's own one."
require conf/license/license-close.inc
COMPATIBLE_MACHINE = "^amlx3sd$"
PACKAGE_ARCH = "${MACHINE_ARCH}"

SRC_URI = "${AMLOGIC_SOURCE_MIRROR}/amlx3sd-video-ta-${PV}.tar.gz"
SRC_URI[sha256sum] = "109859836cb4b590ae0d329243e6102b191831c256198320eef226c70af86fd1"
S = "${UNPACKDIR}/amlx3sd-video-ta"

do_configure[noexec] = "1"
do_compile[noexec] = "1"

do_install() {
    install -Dm0644 ${S}/526fc4fc-7ee6-4a12-96e3-83da9565bce8.ta \
        ${D}${datadir}/amlx3sd-tee/526fc4fc-7ee6-4a12-96e3-83da9565bce8.ta
}

FILES:${PN} = "${datadir}/amlx3sd-tee"

# signed TEE binary, not for the host
INSANE_SKIP:${PN} = "arch"
