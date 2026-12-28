#!/bin/sh
# SPDX-License-Identifier: GPL-3.0-only
# Initramfs of the generic Allwinner SD card (allwinnersd): boot menu, slots 1-4.
export PATH=/sbin:/bin:/usr/sbin:/usr/bin LC_ALL=C TZ=UTC0 PYTHONDONTWRITEBYTECODE=1

mount -t devtmpfs devtmpfs /dev 2>/dev/null
exec </dev/console >/dev/console 2>&1
mount -t proc proc /proc
mount -t sysfs sysfs /sys
# Only warnings and errors on the serial console (115200 baud keeps interrupts off for
# milliseconds per line); dmesg still has all of them.
echo 4 > /proc/sys/kernel/printk
mount -t tmpfs -o mode=0755 tmpfs /run
mount -t tmpfs -o mode=1777 tmpfs /tmp
mkdir -p /run/allwinnersd
hostname allwinnersd

rescue() {
    echo "ALLWINNERSD: $*"
    while :; do setsid -c /bin/sh -i </dev/console >/dev/console 2>&1; sleep 1; done
}

# First of all: the internal eMMC (Android) becomes read-only.
/usr/bin/python3 /usr/lib/allwinnersd/allwinnersd.py protect

# The text console must not draw over the menu (fbcon=map:9 keeps it off already).
for vt in /sys/class/vtconsole/vtcon*; do
    case "$(cat "$vt/name" 2>/dev/null)" in *"frame buffer"*) echo 0 > "$vt/bind" ;; esac
done

# Infrared: all protocols (the decoders are built into the kernel), no keymap yet.
# allwinnersd.py loads the taught keymap or the one of the box profile (rc name in
# ir-ready). allwinnersd_wakeup takes the power keys of a taught remote for crust.
(
    modprobe allwinnersd_wakeup 2>/dev/null
    modprobe sunxi-cir || exit 1
    for n in $(seq 1 50); do
        for rc in /sys/class/rc/rc*; do
            # The receiver of the box, not one of a USB tuner.
            [ -e "$rc/protocols" ] && [ "$(basename "$(readlink "$rc/device/driver")")" = sunxi-ir ] || continue
            ir-keytable -s "${rc##*/}" -c -p all || continue
            echo "${rc##*/}" > /run/allwinnersd/ir-ready
            exit 0
        done
        sleep .1
    done
) >/run/allwinnersd/ir.log 2>&1 &

mode=boot
for arg in $(cat /proc/cmdline); do
    case "$arg" in allwinnersd.menu=1) mode=menu ;; esac
done

tries=0
while :; do
    rm -f /run/allwinnersd/boot.env
    /usr/bin/python3 /usr/lib/allwinnersd/allwinnersd.py "$mode" >>/run/allwinnersd/menu.log 2>&1
    [ -f /run/allwinnersd/boot.env ] && break
    echo "ALLWINNERSD: menu ended without a choice, see /run/allwinnersd/menu.log"
    tail -n 20 /run/allwinnersd/menu.log
    # A menu that died leaves its mounts behind.
    umount /run/allwinnersd/data /run/allwinnersd/boot 2>/dev/null
    tries=$((tries + 1))
    if [ "$tries" -ge 3 ]; then
        # The menu fails again and again: start the default slot without it.
        data=$(blkid -l -t LABEL=AWSDDATA -o device)
        boot=$(blkid -l -t LABEL=AWSDBOOT -o device)
        slot=linuxrootfs1
        mkdir -p /run/allwinnersd/fallback
        if [ -n "$boot" ] && mount -t vfat -o ro "$boot" /run/allwinnersd/fallback; then
            s=$(sed -n 's/.*rootsubdir=\(linuxrootfs[1-4]\).*/\1/p' /run/allwinnersd/fallback/STARTUP)
            [ -n "$s" ] && slot=$s
            umount /run/allwinnersd/fallback
        fi
        if [ -n "$data" ]; then
            echo "ALLWINNERSD: starting $slot without the boot menu"
            printf 'SLOT=%s\nDATA=%s\n' "$slot" "$data" > /run/allwinnersd/boot.env
            break
        fi
    fi
    mode=menu
    sleep 2
done
. /run/allwinnersd/boot.env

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
umount /slotdata 2>/dev/null || umount -l /slotdata
for dir in dev proc sys; do
    mount -o move "/$dir" "/newroot/$dir" || rescue "move /$dir"
done
umount /run 2>/dev/null
umount /tmp 2>/dev/null
echo "ALLWINNERSD: starting $SLOT from $DATA"
# The system inherits the environment of PID 1: no C locale (Python would write file
# names as ASCII) and no UTC zone.
unset LC_ALL TZ PYTHONDONTWRITEBYTECODE
exec switch_root /newroot /sbin/init
