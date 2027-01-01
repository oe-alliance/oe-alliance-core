SUMMARY = "update.zip for the Android recovery of the AB-COM Two: sets up Enigma2 next to Android"
COMPATIBLE_MACHINE = "^abcomtwo$"
require hisi-setup.inc

SETUP_BOARD = "BOARD_ABCOMTWO"
SETUP_FILES = "abcom-"
setup_packages() {
    setup_package setup "AB-COM Two   Enigma2 setup" "" ${SETUP_IMAGES}
    setup_package setup-test "AB-COM Two   Test, nothing is written" -DDRY_RUN ${SETUP_IMAGES}
}
