PR = "r3"
PR:wetek-gxbb = "r4"
PACKAGE_ARCH = "${MACHINE_ARCH}"

RRECOMMENDS:${PN} += "${@bb.utils.contains_any("MACHINE", "gtcombo gtxcombo osmini4k osmio4k osmio4kplus u5pvr", "kernel-module-wireguard", "wireguard-module", d)} \
                      openresolv \
"
# Amlogic SM1 driver stack (linux-gtx): WireGuard is built into the kernel tree.
RRECOMMENDS:${PN}:remove:amlogic-sm1 = "wireguard-module"
RRECOMMENDS:${PN}:append:amlogic-sm1 = " kernel-module-wireguard"

# Use the existing kernel module instead of the legacy backport on WeTek GXBB.
RRECOMMENDS:${PN}:remove:wetek-gxbb = "wireguard-module"
