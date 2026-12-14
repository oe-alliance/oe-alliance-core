# Amlogic SM1 driver stack: wait for as many internal tuners as the device tree
# lists (dvb-extern fe_num), not for the two of the GT/GTX Combo. Without it a box
# with fewer internal tuners never gets its USB or network tuners (vtuner).
FILESEXTRAPATHS:prepend:amlogic-sm1 := "${THISDIR}/${PN}:"
SRC_URI:append:amlogic-sm1 = " file://0001-wait-only-for-the-internal-tuners-the-board-has.patch"

# The stream of a USB or network tuner never passes the hardware descrambler:
# each virtual input gets a caN of its own and descrambles CSA in software, with
# the CSA code of dmxcsa (csa_kernel.c and libdvbcsa, a git submodule) built
# into the module gtx_vtuner_csa. The patch builds it from dmxcsa/src.
SRC_URI:append:amlogic-sm1 = " \
    file://0002-add-a-ca-device-with-software-csa-to-each-virtual-input.patch \
    gitsm://github.com/oe-alliance-kernels/dmxcsa-modules.git;protocol=https;branch=master;name=dmxcsa;destsuffix=${BB_GIT_DEFAULT_DESTSUFFIX}/dmxcsa \
"
SRCREV_dmxcsa = "b951d637b4f80b7b46bd9b7f60765eeb2c1c508a"
SRCREV_FORMAT:amlogic-sm1 = "default_dmxcsa"
LICENSE:amlogic-sm1 = "GPL-2.0-only AND GPL-2.0-or-later"
LIC_FILES_CHKSUM:append:amlogic-sm1 = " file://dmxcsa/LICENSE;md5=570a9b3749dd0463a1778803b12a6dce"

# New revision with the patches, so that boxes replace the module from the feed.
PR:append:amlogic-sm1 = ".2"
