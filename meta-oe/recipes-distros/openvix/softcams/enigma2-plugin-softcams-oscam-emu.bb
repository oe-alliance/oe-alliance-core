# OSCam emu, with libdvbcsa (Stream Relay)
OSCAM_DVBCSA = "1"

include oscam-emu.inc
include oscam-ipv6.inc

RPROVIDES:${PN} += "enigma2-plugin-softcams-oscam-openvix-emu"
RREPLACES:${PN} += "enigma2-plugin-softcams-oscam-openvix-emu"
RCONFLICTS:${PN} += "enigma2-plugin-softcams-oscam-openvix-emu"
