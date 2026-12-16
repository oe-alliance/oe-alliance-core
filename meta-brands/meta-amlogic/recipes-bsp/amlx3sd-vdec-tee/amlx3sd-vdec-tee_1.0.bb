SUMMARY = "amlx3sd: hands the box's signed video decoder firmware to the TEE"
DESCRIPTION = "The Amlogic BL32 of S905X3 and S905X4 Android boxes lets the video decoder run only after its trusted application has loaded the signed firmware package, as Android's tee_preload_fw does. The boot menu copies both from the box's own Android (read only); this starts tee-supplicant, loads the firmware and switches the decoder driver to the TEE."
LICENSE = "GPL-2.0-only AND GPL-3.0-only"
LIC_FILES_CHKSUM = "file://${COMMON_LICENSE_DIR}/GPL-2.0-only;md5=801f80980d171dd6425610833a22dbe6 \
                    file://${COMMON_LICENSE_DIR}/GPL-3.0-only;md5=c79ff39f19dfec6d293b95dea7b07891"
COMPATIBLE_MACHINE = "^amlsd$"
PACKAGE_ARCH = "${MACHINE_ARCH}"
PR = "r7"

SRC_URI = "file://amlx3sd-vdec-fw.c file://amlx3sd-vdec-tee"
S = "${UNPACKDIR}"

DEPENDS = "optee-client"

inherit update-rc.d
INITSCRIPT_NAME = "amlx3sd-vdec-tee"
# rcS, before S06bootlogo (same number, sorted by name), after S05modload
INITSCRIPT_PARAMS = "start 06 S ."

do_compile() {
    ${CC} ${CFLAGS} ${LDFLAGS} -Wall -o amlx3sd-vdec-fw ${S}/amlx3sd-vdec-fw.c -lteec
}

do_install() {
    install -Dm0755 ${B}/amlx3sd-vdec-fw ${D}${bindir}/amlx3sd-vdec-fw
    install -Dm0755 ${S}/amlx3sd-vdec-tee ${D}${sysconfdir}/init.d/amlx3sd-vdec-tee
}

# libteec is linked statically (optee-client builds it as a static library)
RDEPENDS:${PN} = "tee-supplicant util-linux-blkid"
# newer trusted application for the decoder firmware, see amlx3sd-video-ta
RRECOMMENDS:${PN} = "amlx3sd-video-ta"
