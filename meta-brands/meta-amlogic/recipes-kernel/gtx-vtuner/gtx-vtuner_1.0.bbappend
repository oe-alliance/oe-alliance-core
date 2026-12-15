# Amlogic linux-gtx driver stack (SM1, SC2): wait for as many internal tuners as the DT
# lists (dvb-extern fe_num), not for the two of the GT/GTX Combo. Without it a box
# with fewer internal tuners never gets its USB or network tuners (vtuner).
FILESEXTRAPATHS:prepend:gtmedia-combo := "${THISDIR}/${PN}:"
SRC_URI:append:gtmedia-combo = " file://0001-wait-only-for-the-internal-tuners-the-board-has.patch"

# The stream of a USB or network tuner never passes the hardware descrambler:
# each virtual input gets a caN of its own and descrambles CSA in software, with
# the CSA code of dmxcsa (csa_kernel.c and libdvbcsa, a git submodule) built
# into the module gtx_vtuner_csa. The patch builds it from dmxcsa/src.
SRC_URI:append:gtmedia-combo = " \
    file://0002-add-a-ca-device-with-software-csa-to-each-virtual-input.patch \
    gitsm://github.com/oe-alliance-kernels/dmxcsa-modules.git;protocol=https;branch=master;name=dmxcsa;destsuffix=${BB_GIT_DEFAULT_DESTSUFFIX}/dmxcsa \
"
SRCREV_dmxcsa = "b951d637b4f80b7b46bd9b7f60765eeb2c1c508a"
SRCREV_FORMAT:gtmedia-combo = "default_dmxcsa"
LICENSE:gtmedia-combo = "GPL-2.0-only AND GPL-2.0-or-later"
LIC_FILES_CHKSUM:append:gtmedia-combo = " file://dmxcsa/LICENSE;md5=570a9b3749dd0463a1778803b12a6dce"

# New revision with the patches, so that boxes replace the module from the feed.
PR:append:gtmedia-combo = ".2"

# SC2 (S905X4): the DVB adapter comes from the kernel's SC2 demux (amlogic-dvb-demux);
# aml_hardware_dmx is the SM1 demux, finds no hardware there and is not installed.
# Both export aml_get_dvb_adapter: leave out the exports of aml_hardware_dmx so that
# gtx_vtuner binds to the SC2 demux.
EXTRA_OEMAKE:remove:amlogic-sc2 = "GTX_MEDIA_SYMBOLS=${STAGING_INCDIR}/gtx-media-modules/Module.symvers"
EXTRA_OEMAKE:append:amlogic-sc2 = " GTX_MEDIA_SYMBOLS=${WORKDIR}/gtx-media-sc2.symvers"
do_compile:prepend:amlogic-sc2() {
    grep -v -w aml_hardware_dmx ${STAGING_INCDIR}/gtx-media-modules/Module.symvers > ${WORKDIR}/gtx-media-sc2.symvers
}
