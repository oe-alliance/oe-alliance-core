require vuplus-platform-util.inc

VUPLUS_KERNEL = "3.14.28-1.12"
VUPLUS_CHIP = "7252s"
PR:append = ".2"

COMPATIBLE_MACHINE = "^(vuuno4k)$"

PV = "17.1"
SRCDATE = "20190424"
SRCDATE_PR = "r0"

S = "${UNPACKDIR}/platform-util-vuuno4k"

SRC_URI[md5sum] = "36db7baeffa508488700e2f11fcbc19a"
SRC_URI[sha256sum] = "389d67dbcf263c1ef5672eb10d838e644e824904ca2f55b91ee28dba76a23224"
