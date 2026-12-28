# OSCam emu

include oscam-emu.inc
include oscam-ipv6.inc

RPROVIDES:${PN} += "enigma2-plugin-softcams-oscam-emu-nodvbcsa"
RREPLACES:${PN} += "enigma2-plugin-softcams-oscam-emu-nodvbcsa"
RCONFLICTS:${PN} += "enigma2-plugin-softcams-oscam-emu-nodvbcsa"
