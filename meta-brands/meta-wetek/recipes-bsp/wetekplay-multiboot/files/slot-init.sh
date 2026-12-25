#!/bin/sh
# Initramfs in kernel.img of the WeTek Play.
#
# The vendor U-Boot loads kernel.img from the first FAT partition of the SD
# card and starts it with arguments of its own. Which slot to start stands in
# the STARTUP files next to it (WETEKBOOT), in the form of the Play2:
#   root=UUID=<ext4> rootsubdir=linuxrootfsN kernel=/dev/mmcblkXp2 ...
# STARTUP_ONCE goes before STARTUP and is used up. This mounts the root
# partition, makes the slot directory the new root and hands over to its init.
# The line used is left in /dev/.startup for wetekplay-multiboot.
#
# An image is flashed to the raw kernel partition (p2). U-Boot cannot read
# it there, so a kernel in p2 that is not the one of kernel.img is copied over
# it here, and the box starts once more.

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
	log "no system to start, restarting in 20 s"
	sleep 20
	echo b > /proc/sysrq-trigger
	exec sh
}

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

wait_device() {
	tries=0
	while [ $tries -lt 100 ]; do
		dev=$(find_device "$1")
		[ -n "$dev" ] && break
		sleep 0.1
		tries=$((tries + 1))
	done
	[ -n "$dev" ]
}

# the picture on, whatever the U-Boot left
video_on() {
	[ -w /sys/class/display/mode ] || return
	mode=$(cat /sys/class/display/mode)
	case "$mode" in
	*p*|*i*) ;;
	*) echo 720p > /sys/class/display/mode ;;
	esac
	echo 0 > /sys/class/graphics/fb0/free_scale 2>/dev/null
	echo 1 > /sys/class/graphics/fb1/blank 2>/dev/null
	echo 0 > /sys/class/graphics/fb0/blank 2>/dev/null
}
video_on
# on the screen since the frame buffer came up
rm -f /splash.bgra

startup=
boot=
if wait_device LABEL=WETEKBOOT; then
	boot=$dev
	mkdir -p /boot
	if mount -t vfat -o rw "$boot" /boot; then
		# a new kernel in the raw kernel partition
		raw=${boot%1}2
		if [ -b "$raw" ] && [ -f /boot/kernel.img ]; then
			have=$(dd if=/boot/kernel.img bs=64 count=1 2>/dev/null | hexdump -v -e '64/1 "%02x"')
			want=$(dd if="$raw" bs=64 count=1 2>/dev/null | hexdump -v -e '64/1 "%02x"')
			case "$want" in
			27051956*)
				size=$((0x$(echo "$want" | cut -c25-32) + 64))
				if [ "$have" != "$want" ] && [ $size -gt 1048576 ] && [ $size -le 16777216 ]; then
					log "new kernel in $raw, $size bytes, going to kernel.img"
					head -c $size "$raw" > /boot/kernel.new && sync
					if head -c $size "$raw" | cmp -s - /boot/kernel.new; then
						mv /boot/kernel.img /boot/kernel.old
						mv /boot/kernel.new /boot/kernel.img
						sync
						# the start with the reset button
						[ -f /boot/recovery.img ] && cp /boot/kernel.img /boot/recovery.img
						sync
						umount /boot
						log "kernel.img updated, restarting"
						sleep 1
						echo b > /proc/sysrq-trigger
						sleep 10
					fi
					rm -f /boot/kernel.new
					log "copy of the kernel failed"
				fi
				;;
			esac
		fi
		if [ -s /boot/STARTUP_ONCE ]; then
			startup=$(tr -s ' \r\n' '   ' < /boot/STARTUP_ONCE)
			rm -f /boot/STARTUP_ONCE
			sync
		elif [ -s /boot/STARTUP ]; then
			startup=$(tr -s ' \r\n' '   ' < /boot/STARTUP)
		fi
		umount /boot
	else
		log "cannot mount $boot"
	fi
else
	log "no boot partition WETEKBOOT"
fi

root=
subdir=
fstype=ext4
mode=rw
init=/sbin/init
for arg in $startup; do
	case "$arg" in
	root=*) root=${arg#root=} ;;
	rootsubdir=*) subdir=${arg#rootsubdir=} ;;
	rootfstype=*) fstype=${arg#rootfstype=} ;;
	ro) mode=ro ;;
	rw) mode=rw ;;
	init=*) init=${arg#init=} ;;
	esac
done
if [ -z "$root" ]; then
	log "no STARTUP, starting the first slot"
	root=LABEL=WETEKROOT
	subdir=linuxrootfs1
fi

wait_device "$root" || fail "root $root not found"
mkdir -p /rootfs /newroot
# After a power loss ext4 repairs itself at the mount. When that was during the
# growth of the file system at the first start, this kernel goes on with the
# size from before the repair and crashes in the next resize: mount it for the
# repair (feature needs_recovery in the superblock) and then anew.
if [ "$fstype" = ext4 ] && [ "$mode" = rw ]; then
	flags=$(dd if="$dev" bs=1 skip=1120 count=1 2>/dev/null | hexdump -v -e '1/1 "%d"')
	if [ $((${flags:-0} & 4)) -ne 0 ] && mount -t ext4 "$dev" /rootfs; then
		umount /rootfs
		log "$dev repaired after a power loss"
	fi
fi
mount -t "$fstype" -o "$mode" "$dev" /rootfs || fail "cannot mount $dev"

dir=/rootfs
if [ -n "$subdir" ]; then
	dir=/rootfs/$subdir
	if [ ! -x "$dir$init" ] && [ ! -L "$dir$init" ]; then
		log "$subdir has no $init, starting linuxrootfs1"
		subdir=linuxrootfs1
		dir=/rootfs/linuxrootfs1
	fi
fi
[ -x "$dir$init" ] || [ -L "$dir$init" ] || fail "no $init in $dir"
echo "root=$root rootsubdir=$subdir" > /dev/.startup
log "starting $subdir on $dev"

if [ "$dir" = /rootfs ]; then
	mount --move /rootfs /newroot
else
	mount --bind "$dir" /newroot

	# slots 2 and up share the kernel of slot 1
	kver=$(uname -r)
	slot1=/rootfs/linuxrootfs1/lib/modules/$kver
	if [ "$subdir" != linuxrootfs1 ] && [ ! -d "/newroot/lib/modules/$kver" ] && [ -d "$slot1" ]; then
		mkdir -p "/newroot/lib/modules/$kver" && mount --bind "$slot1" "/newroot/lib/modules/$kver" &&
			log "modules of $kver bound in from linuxrootfs1"
	fi
	# the slot stays mounted without it
	umount /rootfs
fi

umount /sys
umount /proc
mount --move /dev /newroot/dev 2>/dev/null
exec switch_root /newroot "$init"
