# OSCam emu, without libdvbcsa (no Stream Relay)
# Installs as /usr/softcams/oscam-emu-nodvbcsa, so it can sit
# alongside enigma2-plugin-softcams-oscam-emu.
CAMNAME = "oscam-emu-nodvbcsa"
OSCAM_DVBCSA = "0"

include oscam-emu.inc
include oscam-ipv6.inc

SUMMARY:${PN} = "OSCam-emu ${PKGV} (no libdvbcsa)"
