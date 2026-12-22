require vuplus-platform-util.inc

VUPLUS_KERNEL = "3.14.28-1.12"
VUPLUS_CHIP = "7444"
PR:append = ".2"

COMPATIBLE_MACHINE = "^(vuultimo4k)$"

PV = "17.1"
SRCDATE = "20190424"
SRCDATE_PR = "r0"

S = "${UNPACKDIR}/platform-util-vuultimo4k"

SRC_URI[md5sum] = "14cf999a424df4717d8099fff9c5c8f6"
SRC_URI[sha256sum] = "db4f86f0ec0b873aa2d63c1e5d17bbb3d7d497c97269fbb4dd150bdfc0af0fa8"
