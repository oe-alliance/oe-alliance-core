# OSCam latest

include oscam-latest.inc
include oscam-ipv6.inc

RPROVIDES:${PN} += "enigma2-plugin-softcams-oscam-latest-nodvbcsa"
RREPLACES:${PN} += "enigma2-plugin-softcams-oscam-latest-nodvbcsa"
RCONFLICTS:${PN} += "enigma2-plugin-softcams-oscam-latest-nodvbcsa"
