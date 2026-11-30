# OSCam latest, with libdvbcsa (Stream Relay)
OSCAM_DVBCSA = "1"

include oscam-latest.inc
include oscam-ipv6.inc

RPROVIDES:${PN} += "enigma2-plugin-softcams-oscam-latest"
RREPLACES:${PN} += "enigma2-plugin-softcams-oscam-latest"
RCONFLICTS:${PN} += "enigma2-plugin-softcams-oscam-latest"
