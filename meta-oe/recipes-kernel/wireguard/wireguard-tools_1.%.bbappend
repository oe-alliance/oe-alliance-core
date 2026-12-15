PR = "r3"
PR:wetek-gxbb = "r4"
PACKAGE_ARCH = "${MACHINE_ARCH}"

RRECOMMENDS:${PN} += "${@bb.utils.contains_any("MACHINE", "gtcombo gtxcombo osmini4k osmio4k osmio4kplus u5pvr", "kernel-module-wireguard", "wireguard-module", d)} \
                      openresolv \
"
# Amlogic linux-gtx driver stack (SM1, SC2): WireGuard is built into the kernel tree.
RRECOMMENDS:${PN}:remove:gtmedia-combo = "wireguard-module"
RRECOMMENDS:${PN}:append:gtmedia-combo = " kernel-module-wireguard"

# Use the existing kernel module instead of the legacy backport on WeTek GXBB.
RRECOMMENDS:${PN}:remove:wetek-gxbb = "wireguard-module"
