HOMEPAGE = "https://github.com/tbsdtv/linux_media"
SECTION = "kernel/modules"
LICENSE = "GPL-2.0-only"
LIC_FILES_CHKSUM = "file://${COREBASE}/meta/files/common-licenses/GPL-2.0-only;md5=801f80980d171dd6425610833a22dbe6"

inherit module

# Keep packages generated from these external modules distinct from modules
# emitted by the receiver kernel recipe.  This avoids package-feed and sstate
# collisions when a kernel also enables a module with the same basename.
KERNEL_MODULE_PACKAGE_PREFIX = "tbs-"

# kernel-module-split uses KERNEL_MODULE_PACKAGE_PREFIX for both the modules
# produced by this recipe and every dependency reported by modinfo.  The
# latter is wrong for common in-kernel modules: for example, dvb-usb is
# provided by kernel-module-dvb-usb-${KERNEL_VERSION}, not by a TBS package.
# Correct those dependencies after the module packages have been split while
# retaining the prefix for modules supplied by the TBS recipes themselves.
PACKAGESPLITFUNCS += "tbs_fix_kernel_module_rdepends"

python tbs_fix_kernel_module_rdepends () {
    tbs_prefix = d.getVar("KERNEL_MODULE_PACKAGE_PREFIX") or ""
    kernel_name = d.getVar("KERNEL_PACKAGE_NAME") or "kernel"
    suffix = d.getVar("KERNEL_MODULE_PACKAGE_SUFFIX") or ""
    tbs_module_prefix = "%s%s-module-" % (tbs_prefix, kernel_name)
    kernel_module_prefix = "%s-module-" % kernel_name

    # Module names installed by this recipe and by its declared TBS module
    # dependencies must keep the TBS package prefix.
    tbs_modules = {
        module.replace("_", "-")
        for module in (d.getVar("TBS_INSTALL_MODULES") or "").split()
    }
    recipe_prefixes = ("tbs-frontend-", "tbs-tuner-")
    for recipe in (d.getVar("TBS_MODULE_DEPENDS") or "").split():
        for recipe_prefix in recipe_prefixes:
            if recipe.startswith(recipe_prefix):
                tbs_modules.add(recipe[len(recipe_prefix):].replace("_", "-"))
                break

    for package in (d.getVar("PACKAGES") or "").split():
        if not package.startswith(tbs_module_prefix):
            continue

        rdepends = bb.utils.explode_dep_versions2(
            d.getVar("RDEPENDS:" + package) or ""
        )
        changed = False
        for dependency in list(rdepends):
            if not dependency.startswith(tbs_module_prefix):
                continue
            if suffix and not dependency.endswith(suffix):
                continue

            module_end = -len(suffix) if suffix else None
            module = dependency[len(tbs_module_prefix):module_end]
            if module in tbs_modules:
                continue

            replacement = kernel_module_prefix + module + suffix
            constraints = rdepends.pop(dependency)
            if replacement not in rdepends:
                rdepends[replacement] = constraints
            changed = True

        if changed:
            d.setVar(
                "RDEPENDS:" + package,
                bb.utils.join_deps(rdepends, commasep=False),
            )
}

TBS_DRIVER_SOURCE ?= "tbs-media-driver-source"
DEPENDS += "virtual/kernel ${TBS_DRIVER_SOURCE} ${TBS_MODULE_DEPENDS}"

SRC_URI = " \
    file://Makefile \
    file://tbs-kernel-compat.h \
"

PV = "1.0+git"
S = "${UNPACKDIR}"
B = "${WORKDIR}/build"
TBS_SOURCE_ROOT = "${STAGING_DATADIR}/${TBS_DRIVER_SOURCE}"

TBS_SOURCE_FILES ?= ""
TBS_FALLBACK_HEADERS ?= ""
TBS_KBUILD_MODULES ?= ""
TBS_COMPOSITE_MODULE ?= ""
TBS_COMPOSITE_OBJECTS ?= ""
TBS_COMPOSITE_MODULE_2 ?= ""
TBS_COMPOSITE_OBJECTS_2 ?= ""
TBS_INSTALL_MODULES ?= ""
TBS_CCFLAGS ?= ""
TBS_DVB_ENUM_COMPAT ?= ""
# Some vendor kernels (notably Dreambox 4.9) enable -Werror globally.  Keep
# warnings in the external vendor sources visible without turning them into
# hard build failures for every TBS module.
TBS_CCFLAGS:append = " -Wno-error"
TBS_MODULE_DEPENDS ?= ""
TBS_KBUILD_EXTRA_SYMBOLS ?= ""

do_configure[depends] += "virtual/kernel:do_shared_workdir"

EXTRA_OEMAKE += " \
    KERNEL_SRC=${STAGING_KERNEL_DIR} \
    TBS_KBUILD_MODULES='${TBS_KBUILD_MODULES}' \
    TBS_COMPOSITE_MODULE='${TBS_COMPOSITE_MODULE}' \
    TBS_COMPOSITE_OBJECTS='${TBS_COMPOSITE_OBJECTS}' \
    TBS_COMPOSITE_MODULE_2='${TBS_COMPOSITE_MODULE_2}' \
    TBS_COMPOSITE_OBJECTS_2='${TBS_COMPOSITE_OBJECTS_2}' \
    TBS_CCFLAGS='${TBS_CCFLAGS}' \
    TBS_KBUILD_EXTRA_SYMBOLS='${TBS_KBUILD_EXTRA_SYMBOLS}' \
"
MAKE_TARGETS = "modules"

# External replacements may have the same module basename as modules offered
# by the receiver kernel.  Keep the TBS package names unique and only replace
# an installed in-kernel package when the user explicitly installs the TBS
# model package.  Do not advertise these modules as general providers: that
# would make unrelated driver packages select the TBS implementation.
TBS_KERNEL_MODULE_PACKAGES = "${@' '.join('kernel-module-%s' % module.replace('_', '-') for module in d.getVar('TBS_INSTALL_MODULES').split())}"
TBS_KERNEL_MODULE_PACKAGES_VERSIONED = "${@' '.join('kernel-module-%s-%s' % (module.replace('_', '-'), d.getVar('KERNEL_VERSION')) for module in d.getVar('TBS_INSTALL_MODULES').split())}"
RCONFLICTS:${PN} += "${TBS_KERNEL_MODULE_PACKAGES} ${TBS_KERNEL_MODULE_PACKAGES_VERSIONED}"
RREPLACES:${PN} += "${TBS_KERNEL_MODULE_PACKAGES} ${TBS_KERNEL_MODULE_PACKAGES_VERSIONED}"

do_configure() {
	install -d ${B}
	install -m 0644 ${UNPACKDIR}/Makefile ${B}/Makefile
	install -m 0644 ${UNPACKDIR}/tbs-kernel-compat.h ${B}/
	: > ${B}/tbs-kernel-compat.mk
	# Older receiver kernels keep the in-kernel DVB API headers below
	# drivers/media/dvb-core instead of exporting them through include/media.
	# Stage the headers from the selected machine kernel so both include styles
	# used by the TBS sources resolve against that exact kernel version.
	install -d ${B}/media
	if [ -f ${STAGING_KERNEL_DIR}/drivers/media/dvb-core/dvb_frontend.h ]; then
		for header in ${STAGING_KERNEL_DIR}/drivers/media/dvb-core/*.h; do
			[ -f "$header" ] || continue
			install -m 0644 $header ${B}/media/
		done
		dvb_frontend_header=${STAGING_KERNEL_DIR}/drivers/media/dvb-core/dvb_frontend.h
	elif [ -f ${STAGING_KERNEL_DIR}/drivers/media/dvb/dvb-core/dvb_frontend.h ]; then
		for header in ${STAGING_KERNEL_DIR}/drivers/media/dvb/dvb-core/*.h; do
			[ -f "$header" ] || continue
			install -m 0644 $header ${B}/media/
		done
		dvb_frontend_header=${STAGING_KERNEL_DIR}/drivers/media/dvb/dvb-core/dvb_frontend.h
	else
		dvb_frontend_header=${STAGING_KERNEL_DIR}/include/media/dvb_frontend.h
	fi
	if [ -f ${STAGING_KERNEL_DIR}/include/uapi/linux/dvb/frontend.h ]; then
		dvb_uapi_header=${STAGING_KERNEL_DIR}/include/uapi/linux/dvb/frontend.h
	else
		dvb_uapi_header=${STAGING_KERNEL_DIR}/include/linux/dvb/frontend.h
	fi
	# Vendor kernels frequently backport only part of the newer DVB-S2X enum.
	# Add aliases one by one so an existing backport is never replaced while
	# its enum is being declared.
	for compat in ${TBS_DVB_ENUM_COMPAT}; do
		symbol=${compat%%=*}
		if ! grep -Eq "[[:space:]]${symbol}([[:space:]=,])" \
			$dvb_uapi_header; then
			printf 'ccflags-y += -D%s\n' "$compat" \
				>> ${B}/tbs-kernel-compat.mk
		fi
	done
	if ! grep -q "frequency_min_hz" \
		$dvb_frontend_header; then
		printf '%s\n' 'ccflags-y += -DTBS_LEGACY_DVB_FREQUENCY_API=1' \
			>> ${B}/tbs-kernel-compat.mk
	fi
	if ! grep -q "scrambling_sequence_index" \
		$dvb_frontend_header; then
		printf '%s\n' 'ccflags-y += -DTBS_NO_SCRAMBLING_SEQUENCE_INDEX=1' \
			>> ${B}/tbs-kernel-compat.mk
	fi
	if ! grep -q '(\*set_property)' $dvb_frontend_header; then
		printf '%s\n' 'ccflags-y += -DTBS_NO_DVB_SET_PROPERTY=1' \
			>> ${B}/tbs-kernel-compat.mk
	fi
	# Inspect declarations instead of version numbers: receiver kernels can
	# backport the new I2C callbacks and mux API independently.
	if tr '\n' ' ' < ${STAGING_KERNEL_DIR}/include/linux/i2c.h | \
		grep -Eq 'int[[:space:]]*\(\*probe\)[[:space:]]*\([^,;]*\)'; then
		printf '%s\n' 'ccflags-y += -DTBS_I2C_PROBE_ONE_ARG=1' \
			>> ${B}/tbs-kernel-compat.mk
	fi
	if grep -Eq 'void[[:space:]]*\(\*remove\)' \
		${STAGING_KERNEL_DIR}/include/linux/i2c.h; then
		printf '%s\n' 'ccflags-y += -DTBS_I2C_REMOVE_VOID=1' \
			>> ${B}/tbs-kernel-compat.mk
	fi
	if grep -q 'i2c_mux_add_adapter' \
		${STAGING_KERNEL_DIR}/include/linux/i2c-mux.h && \
		! tr '\n' ' ' < ${STAGING_KERNEL_DIR}/include/linux/i2c-mux.h | \
		grep -Eq 'i2c_mux_add_adapter\([^;]*class'; then
		printf '%s\n' 'ccflags-y += -DTBS_I2C_MUX_NO_CLASS=1' \
			>> ${B}/tbs-kernel-compat.mk
	fi
	if ! grep -q "i2c_new_client_device" \
		${STAGING_KERNEL_DIR}/include/linux/i2c.h; then
		printf '%s\n' 'ccflags-y += -DTBS_LEGACY_I2C_NEW_DEVICE=1' \
			>> ${B}/tbs-kernel-compat.mk
	fi
	if ! grep -q "i2c_client_has_driver" \
		${STAGING_KERNEL_DIR}/include/linux/i2c.h; then
		printf '%s\n' 'ccflags-y += -DTBS_LEGACY_I2C_CLIENT_HAS_DRIVER=1' \
			>> ${B}/tbs-kernel-compat.mk
	fi
	if ! grep -q "RC_PROTO_BIT_NEC" \
		${STAGING_KERNEL_DIR}/include/media/rc-map.h; then
		printf '%s\n' \
			'ccflags-y += -DTBS_LEGACY_RC_PROTOCOL_NAMES=1' \
			>> ${B}/tbs-kernel-compat.mk
	fi
	if ! grep -q 'void rc_keydown.*protocol' \
		${STAGING_KERNEL_DIR}/include/media/rc-core.h; then
		printf '%s\n' \
			'ccflags-y += -DTBS_LEGACY_RC_KEYDOWN=1' \
			>> ${B}/tbs-kernel-compat.mk
	fi
	if ! grep -q "strscpy" \
		${STAGING_KERNEL_DIR}/include/linux/string.h; then
		printf '%s\n' 'ccflags-y += -DTBS_LEGACY_STRSCPY=1' \
			>> ${B}/tbs-kernel-compat.mk
	fi
	if [ ! -e ${STAGING_KERNEL_DIR}/include/media/drv-intf/cx25840.h ]; then
		printf '%s\n' 'ccflags-y += -DTBS_LEGACY_CX25840_HEADER=1' \
			>> ${B}/tbs-kernel-compat.mk
	fi
	# Some vendor kernels contain a partial i2c-mux backport: the core
	# structure and allocator are present, but the matching add/remove API is
	# not.  Treat those kernels as legacy too instead of selecting functions
	# which their headers and kernel image do not provide.
	if ! grep -q "struct i2c_mux_core" \
		${STAGING_KERNEL_DIR}/include/linux/i2c-mux.h || \
		! grep -q "i2c_mux_add_adapter" \
		${STAGING_KERNEL_DIR}/include/linux/i2c-mux.h || \
		! grep -q "i2c_mux_del_adapters" \
		${STAGING_KERNEL_DIR}/include/linux/i2c-mux.h; then
		printf '%s\n' 'ccflags-y += -DTBS_LEGACY_I2C_MUX_API=1' \
			>> ${B}/tbs-kernel-compat.mk
	fi
	if ! grep -q "media_device_usb_init" \
		${STAGING_KERNEL_DIR}/include/media/media-device.h || \
		! grep -Rq "v4l2_mc_create_media_graph" \
		${STAGING_KERNEL_DIR}/include/media; then
		printf '%s\n' 'ccflags-y += -DTBS_LEGACY_MEDIA_CONTROLLER_API=1' \
			>> ${B}/tbs-kernel-compat.mk
	fi
	if ! grep -Rq "#define IS_REACHABLE" \
		${STAGING_KERNEL_DIR}/include; then
		printf '%s\n' \
			'ccflags-y += -std=gnu89 -DTBS_LEGACY_IS_REACHABLE=1' \
			>> ${B}/tbs-kernel-compat.mk
	fi
	if grep -q 'int (\*release)(struct dvb_frontend \*fe);' \
		$dvb_frontend_header; then
		printf '%s\n' \
			'ccflags-y += -DTBS_LEGACY_TUNER_RELEASE_CALLBACK=1' \
			>> ${B}/tbs-kernel-compat.mk
	fi
	if grep -q 'int (\*get_frontend)(struct dvb_frontend \*fe);' \
		$dvb_frontend_header; then
		printf '%s\n' \
			'ccflags-y += -DTBS_LEGACY_GET_FRONTEND_CALLBACK=1' \
			>> ${B}/tbs-kernel-compat.mk
	fi
	if [ ! -f ${STAGING_KERNEL_BUILDDIR}/.config ] || \
		! grep -q '^CONFIG_REGMAP=y' ${STAGING_KERNEL_BUILDDIR}/.config || \
		! grep -q '^CONFIG_REGMAP_I2C=y' ${STAGING_KERNEL_BUILDDIR}/.config; then
		printf '%s\n' \
			'ccflags-y += -DTBS_LEGACY_REGMAP=1' \
			>> ${B}/tbs-kernel-compat.mk
	elif ! grep -q 'struct reg_sequence' \
		${STAGING_KERNEL_DIR}/include/linux/regmap.h; then
		printf '%s\n' \
			'ccflags-y += -DTBS_LEGACY_REG_SEQUENCE=1' \
			>> ${B}/tbs-kernel-compat.mk
	fi
	si2168_header=""
	for candidate in \
		${STAGING_KERNEL_DIR}/drivers/media/dvb-frontends/si2168.h \
		${STAGING_KERNEL_DIR}/drivers/media/dvb/frontends/si2168.h; do
		if [ -f "$candidate" ]; then
			si2168_header=$candidate
			break
		fi
	done
	if [ -n "$si2168_header" ]; then
		if ! grep -q 'ts_clock_gapped' "$si2168_header"; then
			printf '%s\n' \
				'ccflags-y += -DTBS_NO_SI2168_TS_CLOCK_GAPPED=1' \
				>> ${B}/tbs-kernel-compat.mk
		fi
		if ! grep -q 'ts_clock_inv' "$si2168_header"; then
			printf '%s\n' \
				'ccflags-y += -DTBS_NO_SI2168_TS_CLOCK_INV=1' \
				>> ${B}/tbs-kernel-compat.mk
		fi
	fi
	si2157_header=""
	for candidate in \
		${STAGING_KERNEL_DIR}/drivers/media/tuners/si2157.h \
		${STAGING_KERNEL_DIR}/drivers/media/dvb/frontends/si2157.h; do
		if [ -f "$candidate" ]; then
			si2157_header=$candidate
			break
		fi
	done
	if [ -n "$si2157_header" ] && \
		! grep -q 'if_port' "$si2157_header"; then
		printf '%s\n' \
			'ccflags-y += -DTBS_NO_SI2157_IF_PORT=1' \
			>> ${B}/tbs-kernel-compat.mk
	fi
	for source in ${TBS_SOURCE_FILES}; do
		install -m 0644 ${TBS_SOURCE_ROOT}/$source ${B}/
	done
	# Use the source-tree copy only when the selected machine kernel does not
	# provide this private frontend/tuner configuration header.  A header from
	# a newer TBS tree must never override the ABI of an existing kernel module.
	for header in ${TBS_FALLBACK_HEADERS}; do
		header_name=${header##*/}
		kernel_header=""
		for kernel_dir in \
			drivers/media/dvb-frontends \
			drivers/media/dvb/frontends \
			drivers/media/tuners; do
			if [ -f ${STAGING_KERNEL_DIR}/$kernel_dir/$header_name ]; then
				kernel_header=${STAGING_KERNEL_DIR}/$kernel_dir/$header_name
				break
			fi
		done
		if [ -z "$kernel_header" ]; then
			install -m 0644 ${TBS_SOURCE_ROOT}/$header ${B}/
		fi
	done
}

do_install() {
	install -d ${D}${nonarch_base_libdir}/modules/${KERNEL_VERSION}/extra/tbs
	for module in ${TBS_INSTALL_MODULES}; do
		test -f ${B}/$module.ko
		install -m 0644 ${B}/$module.ko \
			${D}${nonarch_base_libdir}/modules/${KERNEL_VERSION}/extra/tbs/
	done
}

SYSROOT_PREPROCESS_FUNCS += "tbs_stage_module_symvers"

tbs_stage_module_symvers() {
	if [ -s ${B}/Module.symvers ]; then
		install -d ${SYSROOT_DESTDIR}${datadir}/tbs-module-symvers/${PN}
		install -m 0644 ${B}/Module.symvers \
			${SYSROOT_DESTDIR}${datadir}/tbs-module-symvers/${PN}/Module.symvers
	fi
}
