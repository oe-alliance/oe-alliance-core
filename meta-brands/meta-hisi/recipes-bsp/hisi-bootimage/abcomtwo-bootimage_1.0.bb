SUMMARY = "Boot image of the AB-COM Two for the eMMC partition exrootfs"
COMPATIBLE_MACHINE = "^abcomtwo$"
require hisi-bootimage.inc

SRC_URI[boot.sha256sum] = "84780a2c616b1d6db1397e0c4cdbb26297b9430e8bcc97bf5d8856f190d0bf71"
BOOT_VERSION = "1.5"
