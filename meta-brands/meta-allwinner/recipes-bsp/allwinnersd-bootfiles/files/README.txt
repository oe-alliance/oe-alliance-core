Allwinner SD image - Enigma2 from SD card, Android stays in the eMMC
==================================================================
@MACHINE@: Android TV boxes with the Allwinner @SOC@.
Every box has an SD card image of its own, *-<box profile>-sdcard.img: the boot loader
in it holds the DRAM and power settings of that box and names its device tree. Never use
the card of another box: a wrong memory voltage can damage it. All else is the same, also
the *_multiboot.zip for the slots.

Box profiles
------------
@PROFILES@

Start
-----
1. Write the *-<box profile>-sdcard.img of your box to a micro SD card (balenaEtcher,
   Rufus, dd).
2. Insert the card, then plug in the power. The boot ROM of the box starts the SD
   card before the internal eMMC. The front LED lights up as soon as the boot loader
   of the card runs.
3. Without the card the box starts Android again. This image does not write to the
   internal eMMC: the boot loader stores no settings, the eMMC is set read-only.
At the first start the boot menu enlarges the slot partition to the end of the card.

Boot menu and slots
-------------------
The card holds four slots for Enigma2 images; slot 1 holds the image of the card. The
boot menu starts the default slot after 5 seconds; UP/DOWN stops the countdown,
OK starts the chosen entry, LEFT or BACK opens more:
  Multiboot            default slot, how long the boot menu waits (0: no menu)
  Remote control       teach a remote control, or forget the taught one
  System information   box profile, board, storage; allwinnersd/diag-menu.txt
  Power                restart or power off
Enigma2 fills the other slots (Flash online, *_multiboot.zip) and starts them
(MultiBoot selection); "Restart > Boot menu" in Enigma2 opens the boot menu once.
All slots share the kernel of slot 1.

Android
-------
If the internal eMMC holds Android, the boot menu and the MultiBoot selection of
Enigma2 offer "Android". The box then restarts without the SD card (it stays in the
slot, but answers nothing until the power goes off) and Android starts as without the
card. Android stays until the box is switched off: to come back, unplug the power
(also that of a powered USB hub at the box) and plug it in again. Made the default
(Multiboot), Android starts after the countdown; the boot menu then always waits at
least 5 seconds, so Enigma2 can still be chosen.

Remote control
--------------
The boot menu and Enigma2 know the original remote control of the box profile. Any
other infrared remote can be taught in the boot menu (Remote control > Teach): one key
after the other, keys it does not have are skipped. The keys are saved as
rc_keymap.toml in the top folder of this partition and used by every slot. On the H6
the POWER key of a taught NEC remote control also starts the box after a power off.
Without the original remote: as long as none is taught, press any key of the other
remote control in the boot menu. The selection then moves by itself, one entry every
2 seconds; press any key of it again when "Teach the remote control" is selected.
Once a remote control is taught, other remote controls are ignored.

Another box profile
-------------------
The boot loader is not a file: it sits at 8 KiB of the card, in front of the
partitions. Write the one of your box from profiles/<profile>/ to the card, on Linux
with the card in a card reader as /dev/sdX (check the name first, a wrong one
destroys that disk):
    dd if=profiles/<profile>/u-boot-sunxi-with-spl.bin of=/dev/sdX bs=1k seek=8 conv=notrunc,fsync
The profile also chooses the device tree from device_trees/. To try another device
tree with the same boot loader, copy it to the top folder of this partition and
rename it to dtb.img; delete dtb.img to go back to the one of the profile.

Own settings: uEnv.txt
----------------------
A text file uEnv.txt in the top folder of this partition (Notepad will do) adds to the
kernel command line, e.g. the factory MAC address of the box (Android shows it under
Settings > About) and another HDMI mode:
    extraargs=mac_addr=xx:xx:xx:xx:xx:xx video=HDMI-A-1:1280x720@50
Without mac_addr the box gets a MAC address made from its chip ID, the same at every
start.

Diagnosis
---------
Kernel messages go to the serial console only: UART0 of the box, 115200 8N1.
boot.cmd is the source of boot.scr (mkimage -A arm64 -T script -d boot.cmd boot.scr).
