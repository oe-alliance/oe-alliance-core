SUMMARY = "update.zip for the Android recovery of the Xsarius Q8: sets up Enigma2 next to Android"
COMPATIBLE_MACHINE = "^xsariusq8$"
require hisi-setup.inc

# The receiver has no button, so there is one package for every purpose, see AUTOMATIC in setup.c.
SETUP_BOARD = "BOARD_XSARIUSQ8"
SETUP_FILES = "q8-"
setup_packages() {
    setup_package setup "Xsarius Q8   Enigma2 setup" "" ${SETUP_IMAGES}
    setup_package setup-test "Xsarius Q8   Test, nothing is written" -DDRY_RUN ${SETUP_IMAGES}
    setup_package setup-back "Xsarius Q8   Back to Android" -DBACK
}
