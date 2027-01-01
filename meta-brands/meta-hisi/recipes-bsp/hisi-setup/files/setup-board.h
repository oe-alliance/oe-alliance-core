/* SPDX-License-Identifier: GPL-3.0-or-later */
/* What is different between the receivers, BOARD_... comes from the recipe. Their partitions are the same. */
#ifndef SETUP_BOARD_H
#define SETUP_BOARD_H

#if defined(BOARD_ABCOMTWO)
#define MODEL "ro.product.model=AB IPBOX Two"	/* in default.prop of the recovery */
#define MODEL_TEXT "the AB-COM Two (AB IPBox TWO)"
#define KERNEL_NAME "abcomtwo boot "	/* see BOOT_VERSION in hisi-bootimage.inc */
#define FILES "abcom-"			/* in the package and on the stick */
/* What bootcmd writes into the switch for the next start: the first sector of our kernel. Android starts only once. */
#define OWN_COPY 0
#define COPY_COMMAND "mmc read 0 38F0000 807000 1"
#define SWITCH_MARK "ABCOM: "
#define SWITCH_OFF SWITCH_MARK "start Android once"
#define BUTTON_GPIO 45

#elif defined(BOARD_XSARIUSQ8)
#define MODEL "ro.product.model=Xsarius Q8"
#define MODEL_TEXT "the Xsarius Q8"
#define KERNEL_NAME "xsariusq8 boot "
#define FILES "q8-"
/* The sector behind the switch. Our init keeps both of them, see the file emmc of hisi-initramfs. */
#define OWN_COPY 1
#define COPY_COMMAND "mmc read 0 38F0000 3C001 01"
#define SWITCH_MARK "XSARIUSQ8: "
#define SWITCH_OFF SWITCH_MARK "start Android"
/* No button at the receiver, and SELinux of the recovery does not let us read the remote control. So a package does
 * only one thing, after a while in which the receiver can be switched off. */
#define AUTOMATIC

#else
#error "no such receiver"
#endif
#endif
