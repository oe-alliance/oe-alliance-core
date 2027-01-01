# meta-hisi

Receivers with HiSilicon SoCs whose drivers are built from source. Machines that use the
closed drivers of their makers stay in their own brand layers (meta-abcom, meta-octagon ...).

| Machine  | Receiver                                  | SoC        | Kernel |
|----------|-------------------------------------------|------------|--------|
| abcomtwo | AB-COM Two / AB IPBox TWO                 | Hi3798CV200 | 4.4.35 |
| xsariusq8 | Xsarius Q8, for USB tuners               | Hi3798MV200 | 4.4.35 |

`xsariusq8` has no built-in tuner, see [USB tuners](#usb-tuners).

## Build

    make MACHINE=abcomtwo DISTRO=openatv DISTRO_TYPE=release image           # OpenATV and the packages of the feed
    make MACHINE=abcomtwo DISTRO=openatv DISTRO_TYPE=release enigma2-image   # OpenATV without the feed
    make MACHINE=abcomtwo DISTRO=openatv DISTRO_TYPE=release shell-image     # shell, drivers and test tools

Output in `tmp/deploy/images/abcomtwo`:

- `*-sdcard.zip`: SD card image with four slots (`linuxrootfs1..4`, `STARTUP`)
- `*_mmc.zip`: update for the image manager of Enigma2, it writes one slot
- `exrootfs-abcomtwo.img`: kernel and initramfs with the boot menu for the eMMC partition `exrootfs`

No image contains or builds the `update.zip` that brings Enigma2 to a receiver with Android. Build it when it is needed:

    cd builds/openatv/release/abcomtwo
    source env.source
    bitbake abcomtwo-setup          # or xsariusq8-setup

- `MACHINE-setup/update.zip`: the setup package for a USB stick with FAT32, see [Setup package](#setup-package)
- `MACHINE-setup-test/update.zip`: the same window, but it does not install anything
- `xsariusq8-setup-back/update.zip`: back to Android, on the AB-COM Two this is an entry of the window

Files that are not in this repository come from `HISI_SOURCE_MIRROR` (`conf/layer.conf`):

| Archive | Content |
|---------|---------|
| `hisi-sdk-spc050-msp.tar.xz` | driver part of the SDK, packed by `tools/pack-sdk.sh SDK_DIR OUTPUT_DIR`, with the library of the Mali GPU |
| `abcomtwo-tuner-firmware-1.0.tar.xz` | firmware of the demodulators Si2166 and AVL6762 |
| `abcomtwo-boot-1.0.tar.xz` | header and signature of the kernel partition of the box, for `abcomtwo-bootimage` |
| `xsariusq8-boot-1.0.tar.xz` | the same of the Xsarius Q8, for `xsariusq8-bootimage` |

## Drivers and Enigma2

| Recipe        | Content                                                                            | Start |
|---------------|------------------------------------------------------------------------------------|-------|
| `hisi-msp`    | media drivers of the SDK: display, HDMI, sound, demux, decoder, encoder, GPU, card reader `/dev/sci0` | S20 |
| `hisi-libs`   | `libhi_common.so`, `libhi_msp.so` and headers, built from the same SDK              | |
| `hisi-mali`   | EGL and OpenGL ES for `/dev/fb0`, closed library of ARM from the SDK archive: OpenGL ES 3.1 for the Mali-T720 (Hi3798CV200), 2.0 for the Mali-450 (Hi3798MV200) | |
| `hisi-dvb`    | `/dev/dvb/adapter0`, `/proc/stb`, tuners, HDMI-CEC, encoder, remote control, front panel | S21 |
| `abcomtwo-tuner-firmware` | firmware of the demodulators, not free                                   | |
| `hisi-reader` | `libreader`: plays the selected programme with the SDK and sets the video mode      | S22 |
| `hisi-dvb-usb` | drivers and firmware of the DVBSky USB tuner, see [USB tuners](#usb-tuners) | |
| `hisi-blindscan` | helper of the Blindscan plugin for DVB-S2                                         | |
| `hisi-multiboot` | link to the STARTUP files of the running storage, for the image manager of Enigma2 | S06 |

`conf/machine/include/hisi3798.inc` has what both chips share. `hisi3798cv200.inc` and `hisi3798mv200.inc` set `SOC_FAMILY`:
the SDK configuration, the device tree and the GPU follow from it.

The wiring of a receiver (tuner slots, GPIOs, display, LED, key) is in `hisi-dvb/<machine>/board`. A tuner
that does not answer is skipped and shown as `empty` in `/proc/bus/nim_sockets`.

The start scripts end in `.sh` on purpose: the `rc` of OE-Alliance starts all other scripts of
runlevel 3 at the same time, and Enigma2 must not start before the drivers are there.

### USB tuners

Enigma2 reads a USB tuner through the tuner's own DVB adapter and writes the stream to a virtual tuner of `hi-dvb`,
`/dev/vtuner0` or `/dev/vtuner1`. From there it goes through the demux of the SoC like the stream of a built-in tuner.
`HIDVB_BOARD_VTUNERS` in the `board.h` of the receiver sets the number of virtual tuners, each takes one of the five memory
ports of the demux. Only `xsariusq8` has them so far.

Adapter 0 is kept for the receiver (`0010-dvb-core-keep-adapter-0-for-the-receiver.patch`), USB tuners start with 1.
`hisi-dvb-usb` brings the drivers and the firmware of the DVBSky S960CI, tested with it: DVB-S and DVB-S2, a change of the
channel takes 1 to 2 seconds. The CI slot of the tuner is not tested. Drivers of other USB tuners are on the feed.

### Video

The hardware decoder plays 4:2:0:

| Format | Remark |
|--------|--------|
| HEVC | 8 and 10 bits, up to 2160p |
| H.264 | 8 bits |
| VP9 | 8 bits, on the Hi3798MV200 also 10 bits, up to 2160p |
| MPEG-2, MPEG-4 part 2 (XviD, DivX 4 and 5), VC-1 and WMV 9, VP6, VP8, AVS and AVS+ | |

AVS2 and AVS3 are not possible, the SoC has no decoder for them.

FFmpeg decodes the other formats on the CPU, `hisi-reader` gives the pictures to the deinterlacer and the video window of
the SoC:

| Format | Remark |
|--------|--------|
| MPEG-2, H.264 and HEVC with 4:2:2 | 8 and 10 bits, also live TV |
| H.264 with 10 bits | also 4:2:0 |
| AV1 | by dav1d, 8 and 10 bits |
| RealVideo 1 to 4, WMV 7 and 8, MS MPEG-4 and DivX 3, H.263, Sorenson Spark, Sorenson Video 1 and 3, VP6 with alpha, Theora, Cinepak, Indeo 3 to 5 | |
| MJPEG, DV, ProRes, DNxHD | |

The CPU is fast enough for 1080p25 and at its limit with H.264 1080i60, 4:2:2 and 10 bits. 4K is only possible in hardware.

HDR10 and HLG work, also in 2160p50 and with HLG in the PiP window. A TV with HDR gets both as HDR10, the display driver
converts HLG for that. For a TV without HDR it converts both to SDR. Dolby Vision is locked by a fuse of the SoC.
VP9 has the HDR type only in the container: the video sink writes it to `/proc/stb/vmpeg/0/transfer` (`sdr`, `pq` or `hlg`).

The OSD can have 1280x720, 1920x1080 or 2560x1440 pixels, the display driver scales it to the video mode.
It shows a new picture of Enigma2 from the next vertical blanking on, so menus scroll without tearing.

The encoder makes up to two H.264 streams at the same time for transcoding, at most 1920x1088.

### Sound

The driver gives AC3, E-AC3, TrueHD, DTS, DTS-HD High Resolution and DTS-HD Master Audio to an AV receiver without
decoding, all of them by HDMI. S/PDIF gets AC3 or the DTS core instead of the HD formats.

For PCM the CPU decodes, the closed codec libraries of the SDK are not used:

| Decoder | Formats |
|---------|---------|
| FFmpeg in `hisi-reader` | MPEG layer 1 to 3, AAC, HE-AAC and LATM, AC3, E-AC3, TrueHD, DTS and DTS-HD, WMA, WMA Pro and WMA Lossless, PCM with 8 to 32 bits |
| the player (GStreamer) | FLAC, ALAC, Opus, Vorbis, RealAudio, AMR, WavPack and others, they reach the driver as PCM |

The output is stereo, or 5.1 and 7.1 as PCM with 8 channels by HDMI. AAC, E-AC3 and TrueHD can go out as AC3, made by the
encoder of FFmpeg. Enigma2 has a setting for each of these files in `/proc/stb/audio`:

| File | Values |
|------|--------|
| `ac3`, `dts` | `downmix` (PCM), `passthrough` |
| `ac3plus` | `force_ac3`, `use_hdmi_caps` (what the EDID allows), `passthrough`; also for TrueHD |
| `dtshd` | `force_dts` (the core), `use_hdmi_caps`, `passthrough` |
| `aac_transcode` | `off`, `ac3`: AAC goes out as AC3 |
| `multichannel_pcm` | `disable`, `enable`: 5.1 and 7.1 as PCM with 8 channels by HDMI |

With sound by Bluetooth all outputs have stereo PCM.

### Card reader

`hi_sci` has `/dev/sci0` with the interface that softcams know from other receivers
(`0009-msp-sci-dev-sci0-for-softcams.patch`). OSCam works with it.

### Kodi, RetroArch and Chromium

Kodi plays through `libstbplayer`: video and compressed sound with `/dev/dvb`, PCM with a slave track of the SDK.
Programs without DVB audio (RetroArch, Chromium) play through ALSA: card 0 `HISIAIAO` of `hi_aiao`, stereo
with 16 or 24 bit, mixed with the sound of Enigma2 on HDMI and S/PDIF. Card 1 `Loopback` is for Bluetooth.
Chromium shows H.264 with the hardware through `/dev/dvb/adapter0/video0`, see `recipes-browser/chromium2`. The
driver shows such pictures without sound one after the other, the library keeps them with the sound.
The recipe of Kodi is `stb-kodi-MACHINE`, a new machine needs one with two lines, see `recipes-mediacenter/kodi`.
The Mali-450 of the Hi3798MV200 has OpenGL ES 2.0 and drops everything with a depth of exactly -1.0.
EGL programs need `-DEGL_FBDEV`, the native window is a `struct fbdev_window` or 0 for the whole screen.

### Test without Enigma2

`dvb-ts-play FILE.ts [SECONDS]` plays a file through `dvr0`, `demux0`, `video0`
and `audio0`, prints the PTS every second and ends with 0 when picture and sound have advanced.

### Not loaded on purpose

- `hi_pmoc` sets the core voltages of the reference board and loads firmware into the standby controller. Without it
  there is no deep standby, only standby of Enigma2 and restart.
- `hi_advca` is for secure boot.

## Boot menu and recovery

| Recipe | Content |
|--------|---------|
| `hisi-initramfs` | starts the selected slot, the recovery or a rescue shell with LAN and SSH |
| `hisi-bootmenu` | menu on the TV and on the front display: four slots on SD card, USB stick or eMMC, recovery and Android |
| `hisi-recovery`, `hisi-recovery-image` | sets up the SD card and the eMMC, installs and saves images, on the TV and in the browser |
| `abcomtwo-bootimage`, `xsariusq8-bootimage` | kernel, device tree and initramfs in the container that the loader of the box reads |
| `abcomtwo-setup`, `xsariusq8-setup` | `update.zip` for the Android recovery: writes the boot image and the recovery to the eMMC, or goes back to Android |

The recovery is read from the partition `exrootfs`, 64 MiB behind its start, and runs from the RAM. Without a slot that can
start it starts by itself. When it is missing or damaged, there is the rescue shell.

`Android` in the boot menu starts it once, the next start is the menu again. The loader
puts the first sector of `exkernel` over the start of our kernel. Without a kernel header there it starts Android, and
that is how the file `emmc` of `hisi-initramfs` chooses it.

On the Xsarius Q8 the loader fills that sector from the next one before every start, and the init keeps both. While the
drivers of the menu load, the switch is off: after a start that hangs there, Android starts once and then the menu again.
A new boot image that does not even get to the init leaves Android as the system that starts.

### Setup package

`update.zip` runs in the Android recovery of the box, without a serial cable and without HiTool. It shows on the TV what
is installed and what it brings.

AB-COM Two: it writes only what the user confirms: `Set up Enigma2`, `Update`, `Install again`, `Save start settings` or
`Back to Android`. The only key is the button at the receiver, short for the next entry, one second to choose.

1. Copy the file as `update.zip` to a USB stick with FAT32, unplug all other USB drives and the power, plug the stick in.
2. Hold the button at the receiver, switch the power on and release the button after about 5 seconds.

**Never hold the button while the power comes on without this stick: the Android recovery then erases the data of Android
without a question.** The package takes back the order for the recovery as soon as its window opens; do not remove the
stick or the power before that.

Xsarius Q8: it has no button, so each package does one thing. The window shows it for 30 seconds and then starts; whoever
switches the receiver off before that has changed nothing.

1. Copy the file as `update.zip` to a USB stick with FAT32 and plug it in. Unplug all other USB drives.
2. Start `System upgrade` in Android and choose the file. From Linux, choose `Android` in the boot menu first.

`Back to Android` also restores the partition table. Slots with Enigma2 in the eMMC are lost, the window warns about it.

The package contains the boot image and the recovery of the same build. After changes in them raise `BOOT_VERSION` in
`abcomtwo-bootimage` or `xsariusq8-bootimage` or `RECOVERY_VERSION` in `hisi-recovery`, and the version of the setup
recipe: the window shows an update by them. It is signed with the public test key of Android, the only one that the
recovery of the box knows.

## Rules

- Android stays in the eMMC. Only the recovery sets up slots there, in the partition `enigma2` and when the user asks for it.
  This makes `userdata` smaller and erases the data of Android.
- `/etc/init.d/hisi-msp.sh` loads the media drivers after the SSH server. To start without them, put
  `nomsp` on the kernel command line or create the empty file `/etc/hisi-msp.disabled`.
- `hisi-msp` cannot program the one time fuses (OTP) of the SoC, see
  `0001-msp-otp-read-only.patch`.
- After an oops the kernel restarts after 10 seconds. If the receiver still does not respond, send a break
  and then `b` on the serial console (SysRq).
- `ofgwrite` writes only one slot of the SD card, of a USB stick or of the partition `enigma2` in the eMMC: `OFGWRITE_SLOTS_PARTITION` in `hisi-sd.inc`. Without this switch it would find the partitions of Android.
- Enigma2 finds the STARTUP files on `/dev/block/by-name/bootoptions`. `hisi-multiboot` makes this link to the storage of the running root file system.

## Use the whole SD card

A card that the recovery has set up already uses the whole space. The slot partition of `*-sdcard.zip` is small.
Enlarge it once, in the running system:

    echo ", +" | sfdisk --no-reread --force -N 2 /dev/mmcblk1
    partx -u /dev/mmcblk1
    resize2fs /dev/mmcblk1p2
