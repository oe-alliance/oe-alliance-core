Amlogic SD image - Enigma2 from SD card or USB stick, Android stays in the eMMC
===============================================================================
amlx3sd: S905X3 and S905X2. amlx4sd: S905X4, S905Y4,
S905Y5 and S905X5M / S905A.

Start
-----
1. Write the *-sdcard.img to an SD card or a USB stick (balenaEtcher, Rufus, dd).
2. Choose the device tree of your box (see below): copy it from device_trees/ to the
   top folder of this partition and rename it to dtb.img. Do not start without
   dtb.img: the box then starts Android or stops with a black screen. In that case
   unplug the power and remove the card or stick, the box starts Android again.
3. Insert the card or stick, then start the box in update mode:
   - Android: adb reboot update   (or any "reboot to update/recovery" tool)
   - or hold the reset button (often inside the AV jack) while plugging in power.
4. The boot menu appears: Slot 1-4, Android, Recovery.
   Enigma2 restarts keep using the SD card or stick ("reboot update").
   After power off the box starts Android again, unless the recovery switched on
   "Multiboot > SD card / USB boot: permanent on".

The box starts Android's recovery instead of the boot menu
----------------------------------------------------------
1. Check step 2 above first: dtb.img must be in the top folder of this partition.
2. recovery.img and aml_autoscript must be there too, do not rename or delete them.
   Most boxes run aml_autoscript. Some do not (e.g. HS86 Pro 16, S905Y5) and start
   recovery.img instead; the box chooses on its own.
3. Start the box in update mode again (step 3 above).
If Android's recovery hangs or ignores the remote control, unplug the power: the next
start is Android again. The internal eMMC is not changed by this.
After an update of slot 1 the boot menu renews recovery.img; a box that starts with it
restarts once.
Boxes that only accept signed files (e.g. Nokia Streaming Box 8000) cannot start the card.

Device trees
------------
dtb.img is the active device tree. device_trees/ holds all supported boards
of your image. Files with _1gbit: Gigabit Ethernet, the others of that kind 100 Mbit.

amlx3sd, S905X3:
  sm1_s905x3_mecool_km1.dtb             Mecool KM1 (tested)
  sm1_s905x3_octagon_spirit.dtb         Octagon Spirit (tested)
  sm1_s905x3_2g.dtb                     generic S905X3, 2 GB RAM, 100 Mbit Ethernet
  sm1_s905x3_2g_1gbit.dtb               generic S905X3, 2 GB RAM, Gigabit Ethernet
  sm1_s905x3_4g.dtb                     generic S905X3, 4 GB RAM, 100 Mbit Ethernet
  sm1_s905x3_4g_1gbit.dtb               generic S905X3, 4 GB RAM, Gigabit Ethernet
  sm1_s905x3_mecool_k5.dtb              Mecool K5
  sm1_s905x3_beacon_bi60r.dtb           Beacon UCA-BI60R
  sm1_s905x3_mutant_inferno_se.dtb      Mutant Inferno SE (tested)
  sm1_s905x3_starsat_x77.dtb            Starsat SR-X77, XCONN X-Cyber
  sm1_s905x3_ugoos_x3_pro_4g_1gbit.dtb  Ugoos X3 Pro
  sm1_s905x3_beelink_gt1mini2_4g.dtb    Beelink GT1 mini 2
amlx3sd, S905X2:
  g12a_s905x2_dreamtv_mini_ultrahd.dtb  DreamTV Mini UltraHD (tested)
  g12a_s905x2_mecool_km9pro.dtb         Mecool KM9 Pro (tested)
  g12a_s905x2_2g.dtb, _2g_1gbit.dtb     generic S905X2, 2 GB RAM
  g12a_s905x2_4g.dtb, _4g_1gbit.dtb     generic S905X2, 4 GB RAM
amlx4sd, S905X4:
  sc2_s905x4_octagon_spirit_pro_max.dtb Octagon Spirit Pro Max (tested)
  sc2_s905x4_mecool_kt1_s2x.dtb         Mecool KT1 with satellite tuner
  sc2_s905x4_mecool_kt1.dtb             Mecool KT1 with antenna and cable tuner
  sc2_s905x4_2g.dtb, _2g_1gbit.dtb      generic S905X4, 2 GB RAM
  sc2_s905x4_4g.dtb, _4g_1gbit.dtb      generic S905X4, 4 GB RAM
amlx4sd, S905Y4:
  s4_s905y4_dreambox_play_ultrahd.dtb   Dreambox Play UltraHD (tested)
  s4_s905y4_octagon_spirit_white.dtb    Octagon Spirit White (tested)
  s4_s905y4_2g.dtb, s4_s905y4_4g.dtb    generic S905Y4, 2 or 4 GB RAM
amlx4sd, S905Y5:
  s7_s905y5_hs86_pro_16.dtb             HS86 Pro 16 (tested)
  s7_s905y5_2g.dtb, s7_s905y5_4g.dtb    generic S905Y5, 2 or 4 GB RAM

amlx3sd, S922X:
  g12b_s922x_beelink_gt_king_rev_a.dtb  Beelink GT-King, first series (not tested)
  g12b_s922x_beelink_gt_king.dtb        Beelink GT-King, later series (not tested)

ODROID-C2 (S905): use the image with "odroid-c2" in its name, it has the U-Boot of the board and
  the device tree already. The screen stays black until the boot menu appears. An eMMC module
  starts before the card: take it out.
  Recovery > Storage installs LibreELEC and Ubuntu from their servers, next to the slots. They
  start from the boot menu, once: a restart of them leads back to openATV.

ODROID-N2 (S922X): use the image with "odroid-n2" in its name, it has the U-Boot of the board
  and the device tree already. N2+: copy device_trees/g12b_s922x_odroid_n2plus.dtb to dtb.img.
  Slide switch to MMC. The card starts before the eMMC module.

amlx4sd, S905X5M and S905A:
  s7d_s905a_x88_pro_x5m.dtb             X88 Pro X5M, S905A, 2 GB RAM (tested)
  s7d_s905x5m_4g_gx1137.dtb             4 GB RAM, satellite tuner GX1137, e.g. Gazal Special One
                                        Forever, Premium X18800 (not tested)
  s7d_s905x5m_2g.dtb, s7d_s905x5m_4g.dtb
                                        generic, 2 or 4 GB RAM, 100 Mbit/s Ethernet
  s7d_s905x5m_2g_1gbit.dtb, s7d_s905x5m_4g_1gbit.dtb
                                        generic, 2 or 4 GB RAM, 1 Gbit/s Ethernet
The recovery (System information) shows the model of the box's Android and the
running device tree. For a known box with another dtb.img it offers the matching one.

Files on this partition
-----------------------
STARTUP, STARTUP_1..4      OE-Alliance multiboot records (Enigma2 MultiBoot)
STARTUP_ANDROID            "Android" entry for Enigma2's MultiBoot
STARTUP_RECOVERY           "Recovery" entry
aml_autoscript             start script for the box's bootloader
recovery.img               kernel and boot menu for boxes that do not run aml_autoscript
bootconfig.txt             timeout=<seconds> of the boot menu (0 = no menu)
amlx3sd/grow-data          first start: grow the slot partition to N MiB (0 = whole card)
amlx3sd/rc_keymap.toml     remote control keys taught in the boot menu or the recovery
amlx3sd/android.txt        model of the box's Android (read only from the eMMC)
amlx3sd/tee/               video decoder files from the box's Android (read only)
amlx3sd/diag-*.txt         diagnostics written by the boot menu and the recovery
amlx3sd/export/            Android device tree and system report exported by the recovery

Remote control
--------------
Any infrared remote control can be taught, one key after the other; keys it does not have
are skipped. As long as none is taught, the boot menu waits 20 seconds, and the first key
of any remote control selects "Teach the remote control", which starts 3 seconds later. In
the recovery the first key opens it at once. The keys are saved as amlx3sd/rc_keymap.toml
and used by the boot menu, the recovery and Enigma2 in every slot.

Recovery
--------
Back up eMMC: Android system (up to the data partition) or the complete eMMC,
gzip split into 1 GiB parts, verified after writing.
Restore on a PC: cat NAME.img.gz.* | gunzip > NAME.img
The eMMC is read-only for everything started from this card. The only exception is
"SD card / USB boot: permanent on / off": it changes the U-Boot environment (env
partition) after a confirmation, keeps the old one, and "off" restores it.
