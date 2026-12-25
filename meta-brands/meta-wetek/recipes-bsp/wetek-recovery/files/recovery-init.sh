#!/bin/sh
# SPDX-License-Identifier: GPL-3.0-only
# /init of the WeTek recovery (recovery.img): the whole system runs from the
# initramfs in RAM, so every disk can be written.
export PATH=/sbin:/bin:/usr/sbin:/usr/bin LC_ALL=C PYTHONDONTWRITEBYTECODE=1 TZ=UTC0 HOME=/root

mount -t devtmpfs devtmpfs /dev 2>/dev/null
mkdir -p /dev/pts
mount -t devpts devpts /dev/pts
mount -t proc proc /proc
mount -t sysfs sysfs /sys
mount -t tmpfs -o mode=0755 tmpfs /run
mount -t tmpfs -o mode=1777 tmpfs /tmp
mkdir -p /run/media
echo 0 > /proc/sys/kernel/printk 2>/dev/null

# the framebuffer console off fb0, the recovery draws there
for vt in /sys/class/vtconsole/vtcon*; do
	case "$(cat "$vt/name" 2>/dev/null)" in *"frame buffer"*) echo 0 > "$vt/bind" ;; esac
done

# remote (meson-ir with the NEC decoder and the kernel keymap), storage
for module in meson-ir ir-nec-decoder rc-wetek-play2 rc-wetek-hub exfat; do
	modprobe "$module" 2>/dev/null
done
for protocols in /sys/class/rc/rc*/protocols; do
	[ -e "$protocols" ] && echo +nec > "$protocols" 2>/dev/null
done

/usr/sbin/wetek-recovery-network >/run/network.log 2>&1 &

# a shell on the serial console for service
if [ -c /dev/ttyAML0 ]; then
	(while :; do setsid sh -c 'exec sh </dev/ttyAML0 >/dev/ttyAML0 2>&1'; sleep 1; done) &
fi
# telnet for service, the recovery has no password
telnetd -l /bin/sh 2>/dev/null

while :; do
	python3 /usr/lib/wetek-recovery/wetek-recovery.py >>/run/recovery.log 2>&1
	sleep 2
done
