# OSCam latest, without libdvbcsa (no Stream Relay)
# Installs as /usr/softcams/oscam-latest-nodvbcsa, so it can sit
# alongside enigma2-plugin-softcams-oscam-latest.
CAMNAME = "oscam-latest-nodvbcsa"
OSCAM_DVBCSA = "0"

include oscam-latest.inc
include oscam-ipv6.inc

SUMMARY:${PN} = "OSCam-latest ${PKGV} (no libdvbcsa)"
