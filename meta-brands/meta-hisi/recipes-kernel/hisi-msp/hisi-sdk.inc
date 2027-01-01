# The part of the SDK used here (base.mak, configs, scripts, source/common, source/msp and
# source/component) as made by tools/pack-sdk.sh.
SRC_URI = "${HISI_SOURCE_MIRROR}/hisi-sdk-spc050-msp.tar.xz;name=sdk \
    file://make-config.sh \
"
SRC_URI[sdk.sha256sum] = "fc9ed38c83c9c8a12c4962cb9c2b626de1fa54163085a189c179aafce8a94056"

S = "${UNPACKDIR}/hisi-sdk-spc050-msp"
B = "${WORKDIR}/build"
# hi3798cv200, hi3798mv200
SOC_FAMILY_SDK = "${@d.getVar('SOC_FAMILY').replace('hisi', 'hi')}"
HISI_SDK_CFG = "configs/${SOC_FAMILY_SDK}/${MACHINE}_cfg.mak"

LICENSE = "GPL-2.0-only"
LIC_FILES_CHKSUM = "file://${COMMON_LICENSE_DIR}/GPL-2.0-only;md5=801f80980d171dd6425610833a22dbe6"
COMPATIBLE_MACHINE = "^(abcomtwo|xsariusq8)$"
PACKAGE_ARCH = "${MACHINE_ARCH}"
