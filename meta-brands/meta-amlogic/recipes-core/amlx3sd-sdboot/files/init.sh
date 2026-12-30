#!/bin/sh
# SPDX-License-Identifier: GPL-3.0-only
# Initramfs of the generic S905X3 SD image (amlx3sd): boot menu, slots 1-4, recovery.
export PATH=/sbin:/bin:/usr/sbin:/usr/bin LC_ALL=C TZ=UTC0 PYTHONDONTWRITEBYTECODE=1

mount -t devtmpfs devtmpfs /dev 2>/dev/null
exec </dev/console >/dev/console 2>&1
mount -t proc proc /proc
mount -t sysfs sysfs /sys
# Kernel messages on the serial console keep interrupts off for milliseconds per
# line (115200 baud) and the IR receiver loses edges: from here on only warnings
# and errors go there, as for the slots too. dmesg still has all of them.
echo 4 > /proc/sys/kernel/printk
mount -t tmpfs -o mode=0755 tmpfs /run
mount -t tmpfs -o mode=1777 tmpfs /tmp
mkdir -p /run/amlx3sd
hostname amlx3sd

rescue() {
    echo "AMLX3SD: $*"
    while :; do setsid -c /bin/sh -i </dev/console >/dev/console 2>&1; sleep 1; done
}

# First of all: the internal eMMC (Android) becomes read-only.
/usr/bin/python3 /usr/lib/amlx3sd/amlx3sd.py protect

# The text console must not draw over the menu.
for vt in /sys/class/vtconsole/vtcon*; do
    case "$(cat "$vt/name" 2>/dev/null)" in *"frame buffer"*) echo 0 > "$vt/bind" ;; esac
done
# Vendor kernels: start the HDMI output and show the first frame. On the mainline kernel
# (amlgx) meson-drm drives HDMI and the OSD of /dev/fb0 copies what is drawn by itself.
[ -x /usr/sbin/gtx-hdmimode ] && (
    until [ -e /run/amlx3sd/frame-ready ]; do sleep .1; done
    pan=/sys/class/graphics/fb0/pan
    until /usr/sbin/gtx-hdmimode --start && read -r page < "$pan" && echo "$page" > "$pan"; do sleep 1; done
) >/run/amlx3sd/hdmi.log 2>&1 &

# The IR decoder measures each interval, but a NEC bit lasts 0.56 ms: when its interrupt
# waits longer, an edge is lost. On CPU 0 the video vsync, rdma, CEC and Ethernet
# interrupts delay it (measured on the KM1, as on GT Combo). The IR interrupt goes to
# CPU 3. CPU 3 also avoids slow idle states, should a kernel offer them (this one has
# no cpuidle). The vendor kernel names the interrupt after the device, mainline (amlgx)
# after the driver, meson_ir.
ir_low_latency() {
    cpu=3
    [ "$(cat /sys/devices/system/cpu/cpu$cpu/online 2>/dev/null)" = 1 ] || cpu=0
    controller=$(readlink -f "/sys/class/rc/$1/device") || return 0
    name=${controller##*/}
    irq=
    while read -r number rest; do
        case "$rest" in *" $name"|*" meson_ir") irq=${number%:}; break ;; esac
    done < /proc/interrupts
    [ -n "$irq" ] && echo "$cpu" > "/proc/irq/$irq/smp_affinity_list"
    for state in /sys/devices/system/cpu/cpu$cpu/cpuidle/state*; do
        [ -r "$state/latency" ] || continue
        [ "$(cat "$state/latency")" -gt 100 ] && echo 1 > "$state/disable"
    done
    echo "IR interrupt ${irq:-?} ($name) on CPU $cpu"
}

# Infrared: all protocols, no keymap yet. amlx3sd.py loads the taught keymap from
# the boot partition (rc device name in ir-ready) and also reads USB keyboards.
(
    modprobe meson-ir || exit 1
    for decoder in nec rc5 rc6 sony jvc sanyo sharp rcmm xmp; do modprobe "ir-$decoder-decoder" 2>/dev/null; done
    for n in $(seq 1 50); do
        for rc in /sys/class/rc/rc*; do
            [ -e "$rc/protocols" ] || continue
            ir-keytable -s "${rc##*/}" -c -p all || continue
            ir_low_latency "${rc##*/}"
            echo "${rc##*/}" > /run/amlx3sd/ir-ready
            exit 0
        done
        sleep .1
    done
) >/run/amlx3sd/ir.log 2>&1 &
# Front display (FD650, e.g. Octagon Spirit / Spirit Pro Max): binds only where the device
# tree has it. Its shutdown blanks the panel, also on "Power off" in the boot menu.
modprobe amlx3sd_fd650 2>/dev/null
# S905X5M / S905A: Android compresses its vendor partition for the decompressor of this SoC,
# the standard erofs cannot read it. aml-erofs takes the place of erofs (read only).
grep -qa "amlogic, s7d" /proc/device-tree/compatible && modprobe aml-erofs
modprobe usb-storage 2>/dev/null
modprobe sd_mod 2>/dev/null

mode=boot
for arg in $(cat /proc/cmdline); do
    case "$arg" in amlx3sd.recovery=1) mode=recovery ;; esac
done

while :; do
    rm -f /run/amlx3sd/boot.env
    /usr/bin/python3 /usr/lib/amlx3sd/amlx3sd.py "$mode" >>/run/amlx3sd/menu.log 2>&1
    [ -f /run/amlx3sd/boot.env ] && break
    echo "AMLX3SD: menu ended without a choice, see /run/amlx3sd/menu.log"
    tail -n 20 /run/amlx3sd/menu.log
    mode=recovery
    sleep 2
done
. /run/amlx3sd/boot.env

mkdir -p /slotdata /newroot
mount -t ext4 -o rw,noatime "$DATA" /slotdata || rescue "cannot mount $DATA"
[ -e "/slotdata/$SLOT/sbin/init.sysvinit" ] || [ -L "/slotdata/$SLOT/sbin/init" ] || rescue "$SLOT has no /sbin/init"
mount -o bind "/slotdata/$SLOT" /newroot || rescue "bind $SLOT"
# Slots 2-4 run the kernel of slot 1, so they get its modules as well: those of another
# image have the same version in their path but are of another build, and none of them would
# load. Read only: an update in this slot must not change those of slot 1.
release=$(uname -r)
if [ "$SLOT" != linuxrootfs1 ] && [ -d "/slotdata/linuxrootfs1/lib/modules/$release" ]; then
    mkdir -p "/newroot/lib/modules/$release"
    mount -o bind "/slotdata/linuxrootfs1/lib/modules/$release" "/newroot/lib/modules/$release" &&
        mount -o remount,bind,ro none "/newroot/lib/modules/$release"
fi
# Kernel log of this start on the data partition, for 4 minutes: if the box resets
# before Enigma2 runs, U-Boot starts Android, and the boot menu's diagnostics show how
# far the start came. The shell opens both files: /dev and /slotdata leave at switch_root.
# Redirections of a { } group: if one fails, the group fails, while a failed "exec 3>..."
# would end this shell, i.e. PID 1 (this busybox has no "command" builtin).
# switch_root deletes the initramfs: wait until Python has loaded its modules (fd 5).
ready=/run/amlx3sd/bootlog-ready
if mkfifo "$ready"; then
    {
        setsid /usr/bin/python3 /usr/lib/amlx3sd/amlx3sd-bootlog.py 240 </dev/null >/dev/null 2>&1 &
        read -r -t 10 -u 5 state || echo "AMLX3SD: boot log not ready"
    } 3>/slotdata/amlx3sd-bootlog.txt 4</dev/kmsg 5<>"$ready" || echo "AMLX3SD: no boot log"
fi
umount /slotdata 2>/dev/null || umount -l /slotdata
# The boot card must not be offered as a recording disk.
card=$(readlink -f "/sys/class/block/${BOOT##*/}")
card=${card%/*}
mkdir -p /newroot/etc/udev/mount.ignorelist.d
echo "/dev/${card##*/}" > /newroot/etc/udev/mount.ignorelist.d/amlx3sd-system
for dir in dev proc sys; do
    mount -o move "/$dir" "/newroot/$dir" || rescue "move /$dir"
done
umount /run 2>/dev/null
echo "AMLX3SD: starting $SLOT from $DATA"
# The system inherits the environment of PID 1: no C locale (Python would write
# file names as ASCII, so a recording titled with an umlaut fails) and no UTC zone.
unset LC_ALL TZ PYTHONDONTWRITEBYTECODE
exec switch_root /newroot /sbin/init
