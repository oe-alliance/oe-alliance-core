Amlogic S905X3 SD image (amlx3sd) - Enigma2 from SD card or USB stick, Android stays in the eMMC
=================================================================================================

Start
-----
1. Write the *-sdcard.img to an SD card or a USB stick (balenaEtcher, Rufus, dd).
2. Choose the device tree of your box (see below): copy it from device_trees/ to the
   top folder of this partition and rename it to dtb.img. Without dtb.img the box
   starts Android.
3. Insert the card or stick, then start the box in update mode:
   - Android: adb reboot update   (or any "reboot to update/recovery" tool)
   - or hold the reset button (often inside the AV jack) while plugging in power.
4. The boot menu appears: Slot 1-4, Android, Recovery.
   Enigma2 restarts keep using the SD card or stick ("reboot update").
   After power off the box starts Android again, unless the recovery switched on
   "Multiboot > SD card / USB boot: permanent on".

Device trees
------------
dtb.img is the active device tree. device_trees/ holds all supported boards:
  sm1_s905x3_mecool_km1.dtb             Mecool KM1 (tested)
  sm1_s905x3_octagon_spirit.dtb         Octagon Spirit (tested)
  sm1_s905x3_2g.dtb                     generic S905X3, 2 GB RAM, 100 Mbit Ethernet
  sm1_s905x3_2g_1gbit.dtb               generic S905X3, 2 GB RAM, Gigabit Ethernet
  sm1_s905x3_4g.dtb                     generic S905X3, 4 GB RAM, 100 Mbit Ethernet
  sm1_s905x3_4g_1gbit.dtb               generic S905X3, 4 GB RAM, Gigabit Ethernet
  sm1_s905x3_mecool_k5.dtb              Mecool K5
  sm1_s905x3_ugoos_x3_pro_4g_1gbit.dtb  Ugoos X3 Pro
  sm1_s905x3_beelink_gt1mini2_4g.dtb    Beelink GT1 mini 2
The recovery (System information) shows the model of the box's Android and the
running device tree. For a known box with another dtb.img it offers the matching one.

Files on this partition
-----------------------
STARTUP, STARTUP_1..4      OE-Alliance multiboot records (Enigma2 MultiBoot)
STARTUP_ANDROID            "Android" entry for Enigma2's MultiBoot
STARTUP_RECOVERY           "Recovery" entry
bootconfig.txt             timeout=<seconds> of the boot menu (0 = no menu)
amlx3sd/grow-data          first start: grow the slot partition to N MiB (0 = whole card)
amlx3sd/rc_keymap.toml     remote control keys taught in the boot menu or the recovery
amlx3sd/android.txt        model of the box's Android (read only from the eMMC)
amlx3sd/tee/               video decoder files from the box's Android (read only)
amlx3sd/diag-*.txt         diagnostics written by the boot menu and the recovery
amlx3sd/export/            Android device tree and system report exported by the recovery

Recovery
--------
Back up eMMC: Android system (up to the data partition) or the complete eMMC,
gzip split into 1 GiB parts, verified after writing.
Restore on a PC: cat NAME.img.gz.* | gunzip > NAME.img
The eMMC is read-only for everything started from this card. The only exception is
"SD card / USB boot: permanent on / off": it changes the U-Boot environment (env
partition) after a confirmation, keeps the old one, and "off" restores it.
