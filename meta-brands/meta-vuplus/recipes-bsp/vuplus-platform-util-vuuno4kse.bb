require vuplus-platform-util.inc

VUPLUS_KERNEL = "4.1.20-1.9"
VUPLUS_CHIP = "7252sse"
PR:append = ".2"

COMPATIBLE_MACHINE = "^(vuuno4kse)$"

PV = "17.1"
SRCDATE = "20210407"
SRCDATE_PR = "r0"

S = "${UNPACKDIR}/platform-util-vuuno4kse"

SRC_URI[md5sum] = "5da8dd238043644e21cf6d76fe88b252"
SRC_URI[sha256sum] = "a59d1146b7bca046c65705bde5707e488f07b5eec3a1fca70a334c473e502880"
