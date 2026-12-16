#!/bin/sh
# Slot initramfs of the WeTek multiboot kernel (kernel.bin).
#
# The boot script passes the STARTUP line of the chosen slot:
#   root=UUID=<ext4> rootsubdir=linuxrootfsN kernel=... rootfstype=ext4 rw rootwait
# This mounts the root partition, makes the slot directory the new root and
# hands over to its init. Slots 2 and up share the kernel of slot 1: when a
# slot has no modules for the running kernel, those of slot 1 are bound in.

PATH=/bin:/sbin:/usr/bin:/usr/sbin
export PATH

mount -t proc proc /proc
mount -t sysfs sysfs /sys
mount -t devtmpfs devtmpfs /dev 2>/dev/null

log() {
	echo "slot-init: $*" > /dev/kmsg
}

fail() {
	log "$*"
	log "no system to start, restarting in 10 s"
	sleep 10
	echo b > /proc/sysrq-trigger
	exec sh
}

root=
subdir=
fstype=ext4
mode=rw
init=/sbin/init
for arg in $(cat /proc/cmdline); do
	case "$arg" in
	root=*) root=${arg#root=} ;;
	rootsubdir=*) subdir=${arg#rootsubdir=} ;;
	rootfstype=*) fstype=${arg#rootfstype=} ;;
	ro) mode=ro ;;
	rw) mode=rw ;;
	init=*) init=${arg#init=} ;;
	esac
done
[ -n "$root" ] || fail "no root= on the command line"

# busybox has no findfs: resolve UUID=/LABEL= through blkid
find_device() {
	case "$1" in
	UUID=*) key=UUID; want=${1#UUID=} ;;
	LABEL=*) key=LABEL; want=${1#LABEL=} ;;
	*) [ -b "$1" ] && echo "$1"; return ;;
	esac
	blkid | while IFS= read -r line; do
		case "$line" in
		*" $key=\"$want\""*) echo "${line%%:*}"; break ;;
		esac
	done
}

dev=
tries=0
while [ $tries -lt 100 ]; do
	dev=$(find_device "$root")
	[ -n "$dev" ] && break
	sleep 0.1
	tries=$((tries + 1))
done
[ -n "$dev" ] || fail "root $root not found"

mkdir -p /rootfs /newroot
mount -t "$fstype" -o "$mode" "$dev" /rootfs || fail "cannot mount $dev"

dir=/rootfs
if [ -n "$subdir" ]; then
	dir=/rootfs/$subdir
	if [ ! -x "$dir$init" ] && [ ! -L "$dir$init" ]; then
		log "$subdir has no $init, starting linuxrootfs1"
		dir=/rootfs/linuxrootfs1
	fi
fi
[ -x "$dir$init" ] || [ -L "$dir$init" ] || fail "no $init in $dir"

kver=$(uname -r)
slot1=/rootfs/linuxrootfs1/lib/modules/$kver
if [ "$dir" != /rootfs/linuxrootfs1 ] && [ ! -d "$dir/lib/modules/$kver" ] && [ -d "$slot1" ]; then
	mkdir -p "$dir/lib/modules/$kver" && mount --bind "$slot1" "$dir/lib/modules/$kver" &&
		log "modules of $kver bound in from linuxrootfs1"
fi

if [ "$dir" = /rootfs ]; then
	mount --move /rootfs /newroot
else
	mount --bind "$dir" /newroot
fi

umount /sys
umount /proc
mount --move /dev /newroot/dev 2>/dev/null
exec switch_root /newroot "$init"
