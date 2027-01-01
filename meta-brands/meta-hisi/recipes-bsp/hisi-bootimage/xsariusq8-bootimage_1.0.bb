SUMMARY = "Boot image of the Xsarius Q8 for the eMMC partition exrootfs"
COMPATIBLE_MACHINE = "^xsariusq8$"
require hisi-bootimage.inc

SRC_URI[boot.sha256sum] = "a32f92018158d64c89e83e9f7f79bab79adaa3d6486bd65dd1a53eb4453d0d5a"
BOOT_VERSION = "1.1"
