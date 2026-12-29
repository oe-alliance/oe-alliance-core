export KCFLAGS += "-std=gnu17"

# do_shared_workdir clears the kernel build directory shared by model variants.
# Rerun prepare and scripts on a model switch to restore the Makefile and tools.
do_configure[vardeps] += "${@'MACHINEBUILD' if d.getVar('MACHINEBUILD') != d.getVar('MACHINE') else ''}"
