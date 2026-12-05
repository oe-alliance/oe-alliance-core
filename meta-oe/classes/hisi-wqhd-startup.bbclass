# Expand the vendor defaults only for Linux. HiSilicon registers a second
# CMA zone if mmz= is appended to bootargs_common instead of replacing it.
hisi_wqhd_startup() {
    if [ "${@bb.utils.contains('MACHINE_FEATURES', 'skins1440', '1', '0', d)}" != "1" ]; then
        return 0
    fi

    local ram common memory
    case "${MACHINEBUILD}" in
        ax61|pulse4k|novaler4kpro|zgemmah102h|zgemmah102s|zgemmah10combo) ram=2G ;;
        *) ram=1G ;;
    esac

    # Use the installed eMMC environment, not the rescue environment.
    common=$(tr '\000' '\n' < "$1" | sed -n 's/^bootargs=//p')
    memory=$(tr '\000' '\n' < "$1" | sed -n "s/^bootargs_$ram=//p")
    case "$common" in
        "console=ttyAMA0,115200 blkdevparts=mmcblk0:"*) ;;
        *) bbfatal "Missing eMMC partition layout in $1" ;;
    esac

    # Three 2560x1440 ARGB buffers require the driver's 84 MiB MMZ profile.
    memory=$(echo "$memory" | sed -nE 's/^(mem=[0-9]+M) mmz=ddr,0,0,(44|56|60)M (vmalloc=[0-9]+M)$/\1 mmz=ddr,0,0,84M \3/p')
    [ -n "$memory" ] || bbfatal "Unexpected bootargs_$ram in $1"
    sed -i -e 's/ $(bootargs_common)//' -e "/^bootargs=/s|$| $common $memory|" \
        ${WORKDIR}/STARTUP ${WORKDIR}/STARTUP_LINUX_[1-4]
}
