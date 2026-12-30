# Patch only freshly installed vendor files; keep downloads and ${S} untouched.
inherit python3native

FILESEXTRAPATHS:prepend := "${THISDIR}/files:"
SRC_URI += " \
    file://patch_dvb_init.py \
    file://patch_dvb_acm.py \
    file://patch_dvb_gamma.py \
    file://patch_dvb_ir.py \
    file://patch_dvb_vtuner.py \
    file://patch_nexus_hlg.py \
    file://patch_nexus_truehd.py \
    file://patch_dvb_bcm7444_gamma.py \
    file://patch_dvb_vuplus4k_audio.py \
    file://patch_dvb_video_window.py \
    file://patch_dvb_recpump.py \
"

vendor_driver_apply_patch() {
    patch_script="$1"
    patch_target="$2"
    shift 2
    [ -f "${UNPACKDIR}/$patch_script" ] && [ -r "${UNPACKDIR}/$patch_script" ] || bbfatal "Missing vendor driver fix $patch_script for ${PN}"

    # Keep earlier fixes on the same driver if a later patcher rejects this build.
    patch_copy=$(mktemp "$patch_target.XXXXXX") || bbfatal "Cannot create temporary copy for $patch_target"
    if ! cp -p "$patch_target" "$patch_copy"; then
        rm -f "$patch_copy"
        bbfatal "Cannot copy $patch_target for $patch_script"
    fi
    # The argparse-based patchers reserve status 2 for command-line errors.
    case "$patch_script" in
        patch_nexus_hlg.py)
            refused=3
            set -- -o "$patch_copy"
            ;;
        patch_dvb_vuplus4k_audio.py|patch_nexus_truehd.py) refused=3 ;;
        *) refused=2 ;;
    esac
    if ${PYTHON} "${UNPACKDIR}/$patch_script" "$patch_copy" "$@"; then
        if ! mv -f "$patch_copy" "$patch_target"; then
            rm -f "$patch_copy"
            bbfatal "Cannot install $patch_target after $patch_script"
        fi
        # The init scripts start nxserver with the TrueHD passthrough buffer only
        # if this file is there: an unpatched driver would play noise from it.
        if [ "$patch_script" = patch_nexus_truehd.py ]; then
            touch "$(dirname "$patch_target")/truehd_passthrough"
        fi
    else
        status=$?
        rm -f "$patch_copy"
        if [ "$status" -eq "$refused" ]; then
            bbwarn "Skipping $patch_script for ${PN} ${PV} ($patch_target): unsupported driver build. Review the fix against the updated driver."
        else
            bbfatal "Vendor driver fix $patch_script failed for ${PN} (exit $status)"
        fi
    fi
}

do_install:append() {
    case "${VENDOR_DRIVER_FIX_PROFILE}" in
        gigablue)
            platform_dir="${D}/home/root/platform"
            bbnote "Vendor driver hashes before fixes (${PN})"
            sha256sum "$platform_dir/dvb_init" "$platform_dir/dvb.ko" "$platform_dir/nexus.ko"
            vendor_driver_apply_patch patch_dvb_init.py "$platform_dir/dvb_init"
            vendor_driver_apply_patch patch_dvb_acm.py "$platform_dir/dvb.ko"
            vendor_driver_apply_patch patch_dvb_gamma.py "$platform_dir/dvb.ko"
            vendor_driver_apply_patch patch_dvb_ir.py "$platform_dir/dvb.ko"
            vendor_driver_apply_patch patch_dvb_vtuner.py "$platform_dir/dvb.ko"
            vendor_driver_apply_patch patch_nexus_hlg.py "$platform_dir/nexus.ko"
            vendor_driver_apply_patch patch_nexus_truehd.py "$platform_dir/nexus.ko"
            bbnote "Vendor driver hashes after fixes (${PN})"
            sha256sum "$platform_dir/dvb_init" "$platform_dir/dvb.ko" "$platform_dir/nexus.ko"
            ;;
        gb7252)
            platform_dir="${D}/home/root/platform"
            bbnote "Vendor driver hash before fixes (${PN})"
            sha256sum "$platform_dir/nexus.ko"
            vendor_driver_apply_patch patch_nexus_truehd.py "$platform_dir/nexus.ko"
            bbnote "Vendor driver hash after fixes (${PN})"
            sha256sum "$platform_dir/nexus.ko"
            ;;
		vuduo4klite)
			platform_dir="${D}/home/root/platform"
            bbnote "Vendor driver hashes before fixes (${PN})"
            sha256sum "$platform_dir/dvb_init" "$platform_dir/dvb.ko" "$platform_dir/nexus.ko"
            vendor_driver_apply_patch patch_dvb_init.py "$platform_dir/dvb_init"
            vendor_driver_apply_patch patch_dvb_acm.py "$platform_dir/dvb.ko"
            vendor_driver_apply_patch patch_dvb_gamma.py "$platform_dir/dvb.ko"
            vendor_driver_apply_patch patch_nexus_hlg.py "$platform_dir/nexus.ko"
            vendor_driver_apply_patch patch_nexus_truehd.py "$platform_dir/nexus.ko"
            bbnote "Vendor driver hashes after fixes (${PN})"
            sha256sum "$platform_dir/dvb_init" "$platform_dir/dvb.ko" "$platform_dir/nexus.ko"
			;;
        ultimo4k|vuduo4kse)
            driver_file="${D}/lib/modules/${KV}/extra/dvb-bcm7444.ko"
            bbnote "Vendor driver hash before fixes (${PN})"
            sha256sum "$driver_file"
            vendor_driver_apply_patch patch_dvb_bcm7444_gamma.py "$driver_file"
            vendor_driver_apply_patch patch_dvb_vuplus4k_audio.py "$driver_file" --machine "${MACHINEBUILD}"
            vendor_driver_apply_patch patch_dvb_video_window.py "$driver_file"
            vendor_driver_apply_patch patch_dvb_recpump.py "$driver_file"
            bbnote "Vendor driver hash after fixes (${PN})"
            sha256sum "$driver_file"
            ;;
        vuplus4k)
            set -- ${D}/lib/modules/${KV}/extra/dvb-bcm*.ko
            [ $# -eq 1 ] && [ -f "$1" ] || bbfatal "Expected exactly one dvb-bcm*.ko for ${PN}, found: $*"
            driver_file="$1"
            bbnote "Vendor driver hash before fixes (${PN})"
            sha256sum "$driver_file"
            vendor_driver_apply_patch patch_dvb_video_window.py "$driver_file"
            vendor_driver_apply_patch patch_dvb_recpump.py "$driver_file"
            vendor_driver_apply_patch patch_dvb_vuplus4k_audio.py "$driver_file" --machine "${MACHINEBUILD}"
            bbnote "Vendor driver hash after fixes (${PN})"
            sha256sum "$driver_file"
            ;;
        *)
            bbfatal "Unsupported vendor driver fix profile: ${VENDOR_DRIVER_FIX_PROFILE}"
            ;;
    esac
}
