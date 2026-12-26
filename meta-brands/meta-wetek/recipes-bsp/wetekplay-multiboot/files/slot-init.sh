#!/bin/sh
# Initramfs in kernel.img of the first WeTek Play and WeTek Core.
#
# The vendor U-Boot loads kernel.img from the first FAT partition of the SD
# card and starts it with arguments of its own. Which slot to start stands in
# the STARTUP files next to it (WETEKBOOT), in the form of the Play2:
#   root=UUID=<ext4> rootsubdir=linuxrootfsN kernel=/dev/mmcblkXp2 ...
# STARTUP_ONCE goes before STARTUP and is used up. This mounts the root
# partition, makes the slot directory the new root and hands over to its init.
# The line used is left in /dev/.startup for wetekplay-multiboot.
#
# With images in more than one slot there is a menu before that (bootmenu): it
# starts the slot of STARTUP after a few seconds. Another choice is for this
# start only. With one image a key of a remote control brings the menu.
#
# The menu teaches remote controls as well: their keys go to remote.conf on the
# boot partition, and through /dev/.remote.conf to wetekplay-remote in the slot.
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
once=
boot=
mkdir -p /startup
if wait_device LABEL=WETEKBOOT; then
	boot=$dev
	mkdir -p /boot
	if mount -t vfat -o rw "$boot" /boot; then
		# a new kernel in the raw kernel partition
		raw=${boot%1}2
		if [ -b "$raw" ] && [ -f /boot/kernel.img ]; then
			have=$(dd if=/boot/kernel.img bs=64 count=1 2>/dev/null | hexdump -v -e '64/1 "%02x"')
			want=$(dd if="$raw" bs=64 count=1 2>/dev/null | hexdump -v -e '64/1 "%02x"')
			size=0
			case "$want" in
			27051956*)
				# uImage (Play): the size of the data is in the header
				size=$((0x$(echo "$want" | cut -c25-32) + 64))
				;;
			414e44524f494421*)
				# Android boot image (Core): header, kernel, ramdisk and
				# device tree, each in whole pages
				size=2048
				for at in 17 33 49; do
					part=$(echo "$want" | cut -c$at-$((at + 7)) | sed 's/\(..\)\(..\)\(..\)\(..\)/\4\3\2\1/')
					size=$((size + (0x$part + 2047) / 2048 * 2048))
				done
				;;
			esac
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
		fi
		if [ -s /boot/STARTUP_ONCE ]; then
			startup=$(tr -s ' \r\n' '   ' < /boot/STARTUP_ONCE)
			once=1
			rm -f /boot/STARTUP_ONCE
			sync
		elif [ -s /boot/STARTUP ]; then
			startup=$(tr -s ' \r\n' '   ' < /boot/STARTUP)
		fi
		cp /boot/STARTUP_[0-9]* /startup/ 2>/dev/null
		[ -s /boot/remote.conf ] && cp /boot/remote.conf /dev/.remote.conf
		umount /boot
	else
		log "cannot mount $boot"
	fi
else
	log "no boot partition WETEKBOOT"
fi

# the arguments of a STARTUP line
parse() {
	root=
	subdir=
	fstype=ext4
	mode=rw
	init=/sbin/init
	for arg in $1; do
		case "$arg" in
		root=*) root=${arg#root=} ;;
		rootsubdir=*) subdir=${arg#rootsubdir=} ;;
		rootfstype=*) fstype=${arg#rootfstype=} ;;
		ro) mode=ro ;;
		rw) mode=rw ;;
		init=*) init=${arg#init=} ;;
		esac
	done
}

mount_root() {
	wait_device "$root" || fail "root $root not found"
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
}

# "openATV 8.0.1 (25.12.2026)" from the enigma.info of an image
image_name() {
	displaydistro= imgversion= compiledate=
	if [ -f "$1/usr/lib/enigma.info" ]; then
		while IFS='=' read -r key value; do
			value=${value#[\'\"]}
			value=${value%[\'\"]}
			case "$key" in
			displaydistro) displaydistro=$value ;;
			imgversion) imgversion=$value ;;
			compiledate) compiledate=$value ;;
			esac
		done < "$1/usr/lib/enigma.info"
	fi
	name="${displaydistro:-Enigma2}${imgversion:+ $imgversion}"
	case "$compiledate" in
	[12][0-9][0-9][0-9][01][0-9][0-3][0-9])
		day=${compiledate#??????}
		month=${compiledate#????}
		name="$name ($day.${month%??}.${compiledate%????})"
		;;
	esac
}

# the taught remote control first, its keys count before those of the others
load_remotes() {
	[ -x /usr/bin/remoteload ] || return
	set -- /etc/amremote/wetek.conf /etc/amremote/wetek_play2.conf
	[ -s /dev/.remote.conf ] && set -- /dev/.remote.conf "$@"
	remoteload "$@"
}

# $1 goes to remote.conf on the boot partition, without it that one is deleted
save_remote() {
	[ -n "$boot" ] && mount -t vfat -o rw "$boot" /boot || return 1
	rc=0
	if [ -n "$1" ]; then
		cp "$1" /boot/remote.new && sync && cmp -s "$1" /boot/remote.new &&
			mv /boot/remote.new /boot/remote.conf || rc=1
	else
		rm -f /boot/remote.conf
	fi
	sync
	umount /boot
	return $rc
}

teach_remote() {
	rm -f /startup/remote.conf
	[ -s /dev/.remote.conf ] && cp /dev/.remote.conf /startup/remote.conf
	bootmenu -l /startup/remote.conf || return
	if save_remote /startup/remote.conf; then
		log "remote control taught"
	else
		log "cannot save the taught remote control"
	fi
	cp /startup/remote.conf /dev/.remote.conf
}

# Start from the SD card after every power on, for boxes whose U-Boot does not do
# that by itself (Amiko A3, amikoa3-sdboot): a command in its environment, that
# sdboot writes. The start command of the vendor stays behind it, so the box
# starts Android without the card.
sdboot_dev=/dev/$(sed -n 's/^\(mtd[0-9]*\):.*"ubootenv"$/\1/p' /proc/mtd 2>/dev/null)
sdboot_state() {
	[ -x /usr/bin/sdboot ] && [ -c "$sdboot_dev" ] &&
		sdboot "$sdboot_dev" status 2>/dev/null
}

# the box, by its environment as it came: the card may go from one to another
sdboot_box() {
	md5sum < "$sdboot_dev" | cut -c1-8
}

# a line on the screen until a key
sdboot_say() {
	printf 'ok\t%s\n' "$1" > /startup/say
	bootmenu -d ok -t 20 /startup/say > /dev/null
}

sdboot_switch() {
	if [ "$1" = off ]; then
		sdboot "$sdboot_dev" off && [ "$(sdboot_state)" = off ]
		rc=$?
	else
		mkdir -p /boot
		rc=1
		if mount -t vfat -o rw "$boot" /boot; then
			if [ -s /boot/openatv.scr ] && [ -s /boot/kernel.img ]; then
				sdboot "$sdboot_dev" on "/boot/ubootenv-$(sdboot_box).bin" &&
					[ "$(sdboot_state)" = on ]
				rc=$?
			else
				log "no openatv.scr on the card"
			fi
			sync
			umount /boot
		fi
	fi
	log "start from the SD card $1: result $rc"
	if [ $rc -ne 0 ]; then
		sdboot_say "That did not work, the box starts as before"
	elif [ "$1" = on ]; then
		sdboot_say "Done: with this card the box starts openATV"
	else
		sdboot_say "Done: the box starts Android again"
	fi
}

# $1 on or off, $2 options of the menu
sdboot_ask() {
	if [ "$1" = on ]; then
		printf 'no\tNot now\nyes\tYes, start openATV after every power on\n'
	else
		printf 'no\tBack, leave it\nyes\tYes, start Android after power on\n'
	fi > /startup/ask
	# shellcheck disable=SC2086
	[ "$(bootmenu $2 /startup/ask)" = yes ] && sdboot_switch "$1"
}

# at the first start of the card in this box, once
sdboot_first() {
	[ "$(sdboot_state)" = off ] && [ -n "$boot" ] || return
	mount -t vfat -o rw "$boot" /boot || return
	asked=1
	box=$(sdboot_box)
	[ -e "/boot/sdboot-asked-$box" ] || { asked=; : > "/boot/sdboot-asked-$box"; }
	sync
	umount /boot
	[ -n "$asked" ] && return
	sdboot_ask on "-d no -t 45"
}

# The slots with an image on the mounted partition. Sets startup and returns 0
# for another one than that of STARTUP.
choose_slot() {
	[ -z "$once" ] && [ -x /usr/bin/bootmenu ] || return 1
	usual_root=$root usual_dev=$dev usual_subdir=$subdir
	first= usual=
	slots=0
	: > /startup/slots
	for number in 1 2 3 4 5 6 7 8 9; do
		[ -s /startup/STARTUP_$number ] || continue
		parse "$(tr -s ' \r\n' '   ' < /startup/STARTUP_$number)"
		[ -n "$subdir" ] || continue
		[ "$root" = "$usual_root" ] || [ "$(find_device "$root")" = "$usual_dev" ] || continue
		[ -x "/rootfs/$subdir$init" ] || [ -L "/rootfs/$subdir$init" ] || continue
		image_name "/rootfs/$subdir"
		printf '%s\t%s - Slot %s\n' "$number" "$name" "$number" >> /startup/slots
		slots=$((slots + 1))
		first=${first:-$number}
		[ "$subdir" = "$usual_subdir" ] && usual=$number
	done
	parse "$startup"
	[ $slots -gt 0 ] || return 1
	load_remotes
	sdboot_first
	[ $slots -gt 1 ] || bootmenu -w 2 || return 1
	log "menu with $slots images"
	while :; do
		cp /startup/slots /startup/list
		[ -e /proc/device-tree/meson-remote/no-receiver ] ||
			printf 'teach\tTeach the remote control\n' >> /startup/list
		[ -s /dev/.remote.conf ] &&
			printf 'forget\tForget the taught remote control\n' >> /startup/list
		sd=$(sdboot_state)
		case "$sd" in
		on) printf 'sdboot\tStart from the SD card after power on: is on\n' ;;
		off) printf 'sdboot\tStart from the SD card after power on: is off\n' ;;
		esac >> /startup/list
		# without an image in the slot of STARTUP the first one gets the countdown
		number=$(bootmenu -d "${usual:-$first}" /startup/list) || return 1
		case "$number" in
		teach) teach_remote ;;
		sdboot)
			if [ "$sd" = on ]; then
				sdboot_ask off
			else
				sdboot_ask on
			fi
			;;
		forget)
			save_remote || log "cannot delete remote.conf"
			rm -f /dev/.remote.conf
			log "taught remote control forgotten"
			;;
		*) break ;;
		esac
		load_remotes
	done
	[ -s "/startup/STARTUP_$number" ] && [ "$number" != "$usual" ] || return 1
	log "slot $number chosen in the menu"
	startup=$(tr -s ' \r\n' '   ' < "/startup/STARTUP_$number")
}

mkdir -p /rootfs /newroot
parse "$startup"
if [ -z "$root" ]; then
	log "no STARTUP, starting the first slot"
	startup="root=LABEL=WETEKROOT rootsubdir=linuxrootfs1"
	parse "$startup"
fi
mount_root
if choose_slot; then
	parse "$startup"
	if [ "$(find_device "$root")" != "$dev" ]; then
		umount /rootfs
		mount_root
	fi
fi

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

	# Slots 2 and up run the kernel of slot 1, so they get its modules as well:
	# those of another image have the same version in their path but are of
	# another build, and none of them would load.
	kver=$(uname -r)
	slot1=/rootfs/linuxrootfs1/lib/modules/$kver
	if [ "$subdir" != linuxrootfs1 ] && [ -d "$slot1" ]; then
		mkdir -p "/newroot/lib/modules/$kver" && mount --bind "$slot1" "/newroot/lib/modules/$kver" &&
			log "modules of $kver bound in from linuxrootfs1"
		# an update in this slot must not change those of slot 1
		mount -o remount,bind,ro none "/newroot/lib/modules/$kver"
	fi
	# the slot stays mounted without it
	umount /rootfs
fi

umount /sys
umount /proc
mount --move /dev /newroot/dev 2>/dev/null
exec switch_root /newroot "$init"
