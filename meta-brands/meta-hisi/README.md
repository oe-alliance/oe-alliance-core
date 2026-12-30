# meta-hisi

Receivers with HiSilicon SoCs whose drivers are built from source. Machines that use the
closed drivers of their makers stay in their own brand layers (meta-abcom, meta-octagon ...).

| Machine  | Receiver                                  | SoC        | Kernel |
|----------|-------------------------------------------|------------|--------|
| abcomtwo | AB-COM Two / AB IPBox TWO                 | Hi3798CV200 | 4.4.35 |

## Build

    make MACHINE=abcomtwo DISTRO=openatv DISTRO_TYPE=release init
    cd builds/openatv/release/abcomtwo && . ./env.source
    bitbake oea-shell-image       # shell, drivers and test tools
    bitbake oea-enigma2-image     # OpenATV with Enigma2

Output in `tmp/deploy/images/abcomtwo`:

- `*-sdcard.zip`: SD card image with four slots (`linuxrootfs1..4`, `STARTUP`)
- `*_mmc.zip`: update for the image manager of Enigma2, it writes one slot
- `exrootfs-abcomtwo.img`: kernel and initramfs for the eMMC partition `exrootfs`

Files that are not in this repository come from `HISI_SOURCE_MIRROR` (`conf/layer.conf`):

| Archive | Content |
|---------|---------|
| `hisi-sdk-spc050-msp.tar.xz` | driver part of the SDK, packed by `tools/pack-sdk.sh SDK_DIR OUTPUT_DIR`, with the library of the Mali GPU |
| `abcomtwo-tuner-firmware-1.0.tar.xz` | firmware of the demodulators Si2166 and AVL6762 |
| `abcomtwo-boot-1.0.tar.xz` | header and signature of the kernel partition of the box, for `abcomtwo-bootimage` |

## Drivers and Enigma2

| Recipe        | Content                                                                            | Start |
|---------------|------------------------------------------------------------------------------------|-------|
| `hisi-msp`    | media drivers of the SDK: display, HDMI, sound, demux, decoder, GPU                 | S20 |
| `hisi-libs`   | `libhi_common.so`, `libhi_msp.so` and headers, built from the same SDK              | |
| `hisi-mali`   | EGL and OpenGL ES 3.1 of the Mali-T720 for `/dev/fb0`, closed library of ARM from the SDK archive | |
| `hisi-dvb`    | `/dev/dvb/adapter0`, `/proc/stb`, tuners, HDMI-CEC, encoder, remote control, front panel | S21 |
| `abcomtwo-tuner-firmware` | firmware of the demodulators, not free                                   | |
| `hisi-reader` | `libreader`: plays the selected programme with the SDK and sets the video mode      | S22 |

The wiring of a receiver (tuner slots, GPIOs, display, LED, key) is in `hisi-dvb/<machine>/board`. A tuner
that does not answer is skipped and shown as `empty` in `/proc/bus/nim_sockets`.

The start scripts end in `.sh` on purpose: the `rc` of OE-Alliance starts all other scripts of
runlevel 3 at the same time, and Enigma2 must not start before the drivers are there.

MPEG, AAC, (E-)AC3 and DTS are decoded by FFmpeg, the closed codec libraries of the SDK are not used.

Kodi plays through `libstbplayer`: video and compressed sound with `/dev/dvb`, PCM with a slave track of the SDK.
Programs without DVB audio (RetroArch, Chromium) play through ALSA: card 0 `HISIAIAO` of `hi_aiao`, stereo
with 16 or 24 bit, mixed with the sound of Enigma2 on HDMI and S/PDIF. Card 1 `Loopback` is for Bluetooth.
Chromium shows H.264 with the hardware through `/dev/dvb/adapter0/video0`, see `recipes-browser/chromium2`. The
driver shows such pictures without sound one after the other, the library keeps them with the sound.
EGL programs need `-DEGL_FBDEV`, the native window is a `struct fbdev_window` or 0 for the whole screen.

Test without Enigma2: `dvb-ts-play FILE.ts [SECONDS]` plays a file through `dvr0`, `demux0`, `video0`
and `audio0`, prints the PTS every second and ends with 0 when picture and sound have advanced.

Not loaded on purpose: `hi_pmoc` (sets the core voltages of the reference board and loads firmware
into the standby controller), `hi_advca` (secure boot), `hi_sci` (pins of the card reader unknown).

## Rules

- Android stays in the eMMC. Only the recovery sets up slots there, in the partition `enigma2` and when the user asks for it.
- `/etc/init.d/hisi-msp.sh` loads the media drivers after the SSH server. To start without them, put
  `nomsp` on the kernel command line or create the empty file `/etc/hisi-msp.disabled`.
- `hisi-msp` cannot program the one time fuses (OTP) of the SoC, see
  `0001-msp-otp-read-only.patch`.
- After an oops the kernel restarts after 10 seconds. If the receiver still does not respond, send a break
  and then `b` on the serial console (SysRq).
- `ofgwrite` writes only one slot of the SD card, of a USB stick or of the partition `enigma2` in the eMMC: `OFGWRITE_SLOTS_PARTITION` in `hisi-sd.inc`. Without this switch it would find the partitions of Android.
- Enigma2 finds the STARTUP files on `/dev/block/by-name/bootoptions`. `hisi-multiboot` makes this link to the storage of the running root file system.

## Use the whole SD card

The image has a small slot partition. Enlarge it once, in the running system:

    echo ", +" | sfdisk --no-reread --force -N 2 /dev/mmcblk1
    partx -u /dev/mmcblk1
    resize2fs /dev/mmcblk1p2
