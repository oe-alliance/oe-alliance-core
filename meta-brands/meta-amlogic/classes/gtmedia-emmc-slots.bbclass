# Shared on-disk slot records and FAT image helpers for the GTMedia receivers.
gtx_image_slots() {
    local dir=$1 uuid=$2 kernelDevice=$3 ormPart=$4 firstTitle=$5 s record extra label
    cp "$menu/bootmenu.bin" "$menu/bootmenu.scr" "$dir/gtx/"
    if [ -n "$6" ]; then cp "$6" "$dir/gtx/"; fi
    echo 'GTX raw kernel v1' > "$dir/gtx/raw-kernel-v1"
    printf 'default=0\ntimeout=5\n' > "$dir/bootconfig.txt"
    for s in 1 2 3 4 5 6 7 8; do
        extra=' extra=true'; label=Enigma2
        if [ "$s" = 1 ]; then extra=''; label=$firstTitle; fi
        record="root=UUID=$uuid rootsubdir=linuxrootfs$s kernel=$kernelDevice kernelpolicy=slot1 rootfstype=ext4 rw rootwait$extra"
        echo "$record" > "$dir/STARTUP_$s"
        printf '\n[%s]\ncmd=%s\n' "$label" "$record" >> "$dir/bootconfig.txt"
    done
    cp "$dir/STARTUP_1" "$dir/STARTUP"
    echo "bootcmd=orm recovery gtx.orm=$ormPart gtx.system=UUID=$uuid" > "$dir/STARTUP_RECOVERY"
}

gtx_image_fat() {
    local image=$1 size=$2 bits=$3 label=$4 dir=$5
    truncate -s "$size" "$image"
    mkfs.vfat -F "$bits" -n "$label" "$image"
    mcopy -spi "$image" "$dir"/* ::/
    fsck.fat -n "$image"
}

gtx_image_write_partition() {
    dd if="$2" of="$1" bs=1M seek="$3" conv=notrunc,sparse status=none
}
