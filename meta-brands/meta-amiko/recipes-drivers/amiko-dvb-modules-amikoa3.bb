SUMMARY = "Drivers of the Amiko A3"
DESCRIPTION = "Nothing of the vendor: the drivers are part of the kernel the box \
shares with the first WeTek Play. This installs those that are modules, and \
its date is the one Enigma2 shows for the drivers."
LICENSE = "MIT"

COMPATIBLE_MACHINE = "^amikoa3$"
PACKAGE_ARCH = "${MACHINE_ARCH}"

SRCDATE = "20261226"
PV = "3.10.108+${SRCDATE}"

inherit packagegroup

# WLAN: RTL8188EUS
RDEPENDS:${PN} = "kernel-module-8188eu"
