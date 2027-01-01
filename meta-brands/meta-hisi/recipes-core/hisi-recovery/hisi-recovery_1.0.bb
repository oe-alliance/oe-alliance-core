SUMMARY = "Recovery of the HiSilicon receivers on the TV, on the front display and in the browser"
DESCRIPTION = "Sets up the SD card and the eMMC, installs and saves Enigma2 images. The menu program is made after wetek-recovery \
of meta-wetek, its screens are those of OpenRecoveryManager."
LICENSE = "GPL-3.0-only"
LIC_FILES_CHKSUM = "file://${COMMON_LICENSE_DIR}/GPL-3.0-only;md5=c79ff39f19dfec6d293b95dea7b07891"
COMPATIBLE_MACHINE = "^(abcomtwo|xsariusq8)$"
PACKAGE_ARCH = "${MACHINE_ARCH}"

SRC_URI = " \
    file://actions.py \
    file://android.py \
    file://disks.py \
    file://emmc.py \
    file://emmctable.py \
    file://images.py \
    file://index.html \
    file://jobs.py \
    file://network.sh \
    file://recovery-init.sh \
    file://recovery.py \
    file://slots.py \
    file://udhcpc.sh \
    file://web.py \
"
S = "${UNPACKDIR}"

RECOVERY_VERSION = "1.3"
RECOVERY_NAME ?= "${MACHINE_NAME}"
RECOVERY_NAME:abcomtwo = "AB-COM Two"
RECOVERY_NAME:xsariusq8 = "Xsarius Q8"
# where the PIN is
RECOVERY_SCREENS ?= "on the TV and on the front display"
RECOVERY_SCREENS:xsariusq8 = "on the TV"
# As in hisi-sdimage.bbclass. SD is what /sys says about the card, the eMMC is MMC; other receivers may differ.
RECOVERY_CARD ?= "SD"
RECOVERY_ROOT ?= "/dev/mmcblk1p2"
RECOVERY_KERNEL ?= "/dev/mmcblk0p19"
# The partition of the boot image, its first sector and how much of it the loader reads
RECOVERY_BOOT_NAME ?= "exrootfs"
RECOVERY_BOOT_START ?= "8417280"
RECOVERY_BOOT_LIMIT ?= "26214400"
# Enigma2 in the eMMC: name and first sector of the partitions for the environment of the loader, for STARTUP, for the
# data of Android with its new number of sectors, and for the slots with its number. emmctable.py has the table to it.
RECOVERY_EMMC_ENV ?= "'bootargs', 2048"
RECOVERY_EMMC_BOOT ?= "'exloader', 262144"
RECOVERY_EMMC_DATA ?= "'userdata', 9011200, 2097152"
RECOVERY_EMMC_SLOTS ?= "'enigma2', 11108352, 23"
RECOVERY_EMMC_ROOT ?= "/dev/mmcblk0p23"
# one line per distribution, as for the Amlogic receivers
RECOVERY_IMAGES ?= "https://raw.githubusercontent.com/oe-alliance/bootmenu/master/${MACHINE}/images"

do_configure[noexec] = True
do_compile() {
    cat > ${B}/config.py <<EOT
# Made by the recipe hisi-recovery.
MODEL = "${MACHINE}"
NAME = "${RECOVERY_NAME}"
SCREENS = "${RECOVERY_SCREENS}"
CARD_TYPE = "${RECOVERY_CARD}"
SD_ROOT = "${RECOVERY_ROOT}"
KERNEL_DEVICE = "${RECOVERY_KERNEL}"
BOOT_PARTITION = ("${RECOVERY_BOOT_NAME}", ${RECOVERY_BOOT_START})
BOOT_LIMIT = ${RECOVERY_BOOT_LIMIT}
EMMC_ENV = (${RECOVERY_EMMC_ENV})
EMMC_BOOT = (${RECOVERY_EMMC_BOOT})
EMMC_DATA = (${RECOVERY_EMMC_DATA})
EMMC_SLOTS = (${RECOVERY_EMMC_SLOTS})
EMMC_ROOT = "${RECOVERY_EMMC_ROOT}"
IMAGE_LIST = "${RECOVERY_IMAGES}"
EOT
}

do_install() {
    d=${D}${datadir}/hisi-recovery
    install -d $d ${D}${base_sbindir} ${D}${sysconfdir}
    for file in actions.py android.py disks.py emmc.py emmctable.py images.py index.html jobs.py recovery.py slots.py web.py; do
        install -m 0644 ${S}/$file $d/
    done
    install -m 0644 ${B}/config.py $d/
    sed -i 's/@SCREENS@/${RECOVERY_SCREENS}/' $d/index.html
    install -m 0755 ${S}/network.sh ${S}/udhcpc.sh $d/
    install -m 0755 ${S}/recovery-init.sh ${D}${base_sbindir}/hisi-recovery-init
    sed -i 's/@MACHINE@/${MACHINE}/g' $d/network.sh ${D}${base_sbindir}/hisi-recovery-init
    echo "${RECOVERY_VERSION}" > ${D}${sysconfdir}/hisi-recovery-version
}

FILES:${PN} += "${datadir}/hisi-recovery"
RDEPENDS:${PN} = " \
    hisi-recovery-ui \
    python3-compression python3-core python3-crypt python3-ctypes python3-datetime python3-email python3-fcntl python3-html \
    python3-io python3-json python3-misc python3-mmap python3-netclient python3-netserver python3-shell python3-threading \
    busybox busybox-udhcpc ca-certificates dosfstools dropbear e2fsprogs-e2fsck e2fsprogs-mke2fs ntfs-3g pbzip2 tar \
    util-linux-blkid util-linux-sfdisk xz \
"
