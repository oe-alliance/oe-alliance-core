DEPENDS:append:class-target = " upx-native"

UPX_ARGS ?= "--best"

# On 32-bit ARM the stub of upx 4 flushes the caches before it corrects the
# branches of the unpacked code, and not again after that. Now and then a CPU
# runs the old branches and the program crashes. Without the filter there is
# nothing to correct. upx 5 flushes after that, and mips has no filter.
UPX_ARGS:append:arm = "${@' --no-filter' if (d.getVar('PREFERRED_VERSION_upx-native') or '').startswith('4.') else ''}"

# Do not hash PREFERRED_VERSION_upx-native here: it is a lazy expression whose
# expansion depends on the parse context (raw expression versus the mipsarch
# override), which makes the signature unstable and triggers taskhash
# mismatches. The upx version already reaches this task's hash through the
# upx-native dependency and do_prepare_recipe_sysroot.

do_upx() {
    echo "UPX - Binary compression"
    find "${WORKDIR}/packages-split" -type f -executable | while read line
    do
	if echo "${line}" | grep -q '/\.debug/'
	then
	    echo "Skipping debug binary: ${line}"
	else
	    if `file -b "${line}" | grep -qe '^ELF 32-bit LSB.*executable'`
	    then
		if command -v upx > /dev/null
		then
		    echo "Let's try and compress: ${line}"
		    upx ${UPX_ARGS} "${line}" || true
		else
		    bbwarn "upx not in PATH, leaving ${line} uncompressed"
		fi
	    fi
	fi
    done
}
addtask upx before do_package_write_ipk after do_package_qa do_prepare_recipe_sysroot

# An interrupted upx run leaves its output file next to the binary, where the
# package QA of the following run reports it as host contamination.
do_package_qa[prefuncs] += "upx_clean_leftovers"

upx_clean_leftovers() {
    if [ -d "${WORKDIR}/packages-split" ]; then
	find "${WORKDIR}/packages-split" -name '*.upx' | while read leftover
	do
	    if [ -f "${leftover%.upx}" ]; then
		bbnote "removing ${leftover#${WORKDIR}/packages-split/} from an interrupted run"
		rm -f "${leftover}"
	    fi
	done
    fi
}
