# The first WeTek Play: Amlogic AML8726-MX (Meson6), two Cortex-A9, Mali-400,
# with up to two built-in tuners.

SOC_FAMILY = "m6"
MACHINEOVERRIDES =. "wetek-meson6:"
require conf/machine/include/wetek-linux310.inc

# Tuners (nimdetect finds AVL6211, CXD2837 and MN88436 modules)
MACHINE_EXTRA_RDEPENDS += "kernel-module-wetekplay"
KERNEL_MODULE_AUTOLOAD += "wetekplay"

WETEK_MESON6_FEATURES = "${WETEK_LINUX310_FEATURES} AV_JACK dvb-c blindscan-dvbs"
# Blind scan of the AVL6211 with the Edision tool
VIRTUAL-RUNTIME_blindscan_dvbs = "wetek-blindscan"

WETEKPLAY_KERNEL_LOADADDR = "0x80008000"
