require vuplus-platform-util.inc

VUPLUS_KERNEL = "4.1.20-1.9"
VUPLUS_CHIP = "72604"
PR:append = ".1"

COMPATIBLE_MACHINE = "^(vuzero4k)$"

PV = "17.1"
SRCDATE = "20210407"
SRCDATE_PR = "r0"

S = "${UNPACKDIR}/platform-util-vuzero4k"

SRC_URI[md5sum] = "b93488f40e992a086498c86915fb4bdc"
SRC_URI[sha256sum] = "816908eef92dba45feda75f99d1374c2275955f027dde5a4770fd2385c9799ab"
