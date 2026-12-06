PV = "4.1.20"
KV = "${PV}-1.9"
SRCDATE = "20250706"
SRCDATE_PR = "r1"

require vuplus-dvb-proxy.inc

PR:append = ".1"
VENDOR_DRIVER_FIX_PROFILE = "vuplus4k"
require recipes-bsp/vendor-driver-fixes/vendor-driver-fixes.inc

SRC_URI[md5sum] = "a7b4ac6ecf943d8bd76141c6cfa8b541"
SRC_URI[sha256sum] = "4905361097b7ae8aa5a8d445747a8b1df19a74d8880aef7a7c53e366f116bc6b"