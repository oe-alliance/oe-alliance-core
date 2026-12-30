Build-time vendor driver fixes
=============================

Enabled only by these recipes:
  gigablue-platform-util-gb7252pro: dvb_init judder, DVB ACM/gamma/IR repeat/USB tuners, Nexus HLG,
  Nexus TrueHD passthrough
  gigablue-platform-util-gb7252 (Quad 4K, UE 4K): Nexus TrueHD passthrough only
  vuplus-platform-util-vuduo4klite: dvb_init judder, DVB ACM/gamma, Nexus HLG,
  Nexus TrueHD passthrough
  vuplus-dvb-proxy-vuultimo4k, -vuduo4kse: DVB gamma, DD+ / DTS-HD audio,
  video window at 2160p25, recpump hang (profiles ultimo4k and vuduo4kse)
  vuplus-dvb-proxy-vuduo4k, -vusolo4k, -vuuno4k, -vuuno4kse,
  -vuzero4k: video window at 2160p25, recpump hang, DTS-HD audio (profile
  vuplus4k)

The recipes require vendor-driver-fixes.inc and select a fix profile.
do_install first installs the vendor originals, then the append patches ${D}.
Downloads, their checksums and files under ${S} remain unchanged. Each repeated
install starts from the originals, including for the non-idempotent dvb_init fix.
Python runs on the build host through python3native, never on the receiver.
Each patcher works on a temporary copy of the last successful output. If it
rejects an unsupported driver, do_install logs a warning, discards that copy
and continues with the remaining fixes. The refusal status is 2 for most
patchers and 3 for Nexus HLG, Nexus TrueHD and VU+ 4K audio, which use 2 for
usage errors.
Missing files, unexpected patcher failures and I/O errors still fail the task.
The log includes the original and final hashes. No patcher ships in the image.

The Lite/Pro init scripts already copy the package's /home/root/platform files
to the runtime locations on first boot. Patch that package source once rather
than distributing loose copies of modules to several image paths.

The patched DVB proxy recipes carry a local PR suffix. The shared DVB proxy download
URL uses SRCDATE.SRCDATE_PR instead of PR so package revisions do not change the
vendor archive name. Other proxy recipes retain their current download names.

Supplied patchers and their source references:
  patch_dvb_init.py, patch_dvb_acm.py:
    from "lite and pro patched drivers.rar"
  patch_dvb_gamma.py:
    from "pro - lite -patch_dvb_gamma (2).py"
  patch_dvb_ir.py:
    smooth IR key autorepeat (kernel software autorepeat), see its docstring
  patch_dvb_vtuner.py:
    USB tuners through /dev/misc/vtunerN (oe-alliance-core issue 1012), see its
    docstring
  patch_nexus_hlg.py:
    from "patch_nexus_hlg.py", extended for Pro 20261020 as documented below
  patch_dvb_bcm7444_gamma.py:
    from "patch_dvb_bcm7444_gamma Ultimo4K.py"
  patch_dvb_video_window.py:
    full size video window at 3840x2160p25, see its docstring and below
  patch_dvb_recpump.py:
    no more hang when recording filters are closed or the video PES recpump is
    stopped, see its docstring and below
  patch_dvb_vuplus4k_audio.py:
    DTS-HD passthrough for all VU+ 4K proxies, DD+ reconnect and audio output
    timebase for Ultimo 4K / Duo 4K SE, see its docstring and below

The newer gamma scripts report new streams even when their gamma is unchanged.
Their already-patched detection does not distinguish the older gamma variant;
always run this integration on freshly installed original vendor files.
The optional VideoEnhancement pep_split interface is repurposed as gamma.
Gamma proc reporting in these patchers covers vmpeg/0, not additional decoders.
The unrelated Duo ZIP is deliberately excluded.

Duo 4K Lite driver update 20261218
---------------------------------
Vu+ now sets the satellite mode to ACM (0x12) in the multistream branch of
dev_fe_73xx_set_frontend. The ACM patcher recognises the complete 16-word
sequence and leaves it intact. The 20261026 driver still needs the in-place
14-word rewrite. The gamma fix runs after the ACM check in both cases.
The two resulting ARM blocks produced identical settings in emulation for
2,560 combinations of tuner capability and stream ID, including no stream ID.

SHA256 after the local installation test with the 20261218 archive
  dvb_init  3c4cb5f57e792e1694fa44005a15086a2c2a33296f48af1c254e9dfcea901379
  dvb.ko    8f7fefe2936e8ce910ec2c1380d43fcffffab68968280a59374922b7fcd282f8
  nexus.ko  14b9d233d4ca10835d61f423225c7a724bc5a9b2638879fceaa4d4c99b0f091e

Validation on 2026-10-09
------------------------
All three recipes parsed with the buildhost's BitBake parser and native Python
dependency. Source URLs and file search paths were checked. The expanded
do_install shell bodies were executed twice for each recipe against extracted
vendor archives, including existing config/stcbind installation steps.
All seven output hashes matched the previously verified reference outputs.
All unpacked originals stayed unchanged. At that time, unsupported input caused
a fatal task failure. These tests covered the installation steps only.

Archive SHA256:
  Pro 20260807.r0:
    14641bc40d2ad014b2419bb46939973a827683bae51bf0f493da7b8fe7403325
  Lite 20260911:
    239dc10f9abdce9d963bd2e94cc0111bfb3ee2d545e501f62a1b18d9dd7de1f8
  Ultimo 20250706.r2:
    bb10691d361812bcfb9eaea541ae85f2a72d3956ab74c64406088583b39e818a

Output SHA256:
  Pro dvb_init:
    9577d2baa29325ca68d934ee76394b5eca4dd7e27aa4d316d9d76ff63af6c5d8
  Pro dvb.ko (ACM + new gamma):
    c9a9265fad2bfbe41ecd973527d43ffb47ac6ac4d1625eaf2bedf1b323992bda
  Pro nexus.ko:
    f89e0b3a536262eba056615f5ec7f63c84e41a1b7010a1a935c6ca22b1202fac
  Lite dvb_init:
    100db6f42e482466dc0a397956a0c8496c4ef7cec2c65543ffac4ca8390b7541
  Lite dvb.ko (ACM + new gamma):
    2b1ed1b9f3544d752521aa37c4a6abab3df8fc8534c83b26f132a21d3baec781
  Lite nexus.ko:
    35fb7b02cae2880a5081713d6d819573667829e897db2559fe69e65b5e34cc81
  Ultimo dvb-bcm7444.ko (new gamma, no debug):
    a9b6d406ddc993cc5d277e055b7916178d5b60b1e90c24cd63da96a21db1e67f

For subsequent vendor updates, rerun do_install for each configured machine,
inspect log.do_install for skipped fixes and test the hardware. Review each
changed instruction pattern before supporting it in a patcher. Keep the
vendor module for that receiver when a fix has to be skipped.

Nexus HLG validation on 2026-10-20
--------------------------------
Pro 20261020.r0 expands NEXUS_P_TransferCharacteristicsToEotf_isrsafe from
32 to 104 bytes and adds transfer-value validation and error logging. It still
misses HLG signalled only by the primary transfer value. The patcher accepts
this exact additional function layout and keeps the old Pro/Lite layout.
Combining AND/CMP into ANDS creates space for the HLG comparison without moving
the logging call, literal pool or relocations. Both function size and complete
function bytes are checked, including when detecting an already-patched module.

Local validation against the downloaded Pro archive and existing original
Pro 20260807.r0 / Lite 20260911 archives:
  - All four patch commands passed in the order used by vendor-driver-fixes.inc.
  - Old Pro and Lite outputs match all three reference hashes above exactly.
  - ARM emulation passed 2592 input pairs across both layouts, checking HLG,
    PQ/HDR10, SDR, invalid values, error logging and stack/register preservation.
    The external logging call was stubbed; the receiver driver was not loaded.
  - Check-only mode and repeated patching preserve the input.
  - Modified/unknown original and patched functions are rejected without writes.
  - Only the intended function bytes change; original input files stay unchanged.
  - Python syntax, import review, Ruff and git diff whitespace checks passed.
This is local patch-chain and instruction validation, not a complete BitBake
image build or a hardware HDR test.

Pro 20261020.r0 archive SHA256:
  f7d8bfafe7940c33354b3c1cce879038f5730e0ea3423ef8cc6f6bfc6e292c12
Original nexus.ko SHA256:
  0aa67d870bb27dbb2d2399e0bb8a286ee747cc2613ceeba03068bdcbc38fcc58
Patched nexus.ko SHA256:
  baa947b9c199497836e85e0765ed1fe8f8a0360c833a15e402e104acbc54d056

Video window validation on 2026-12-05
-------------------------------------
In all seven VU+ 4K DVB drivers the table that change_video_windows_setting
uses to scale /proc/stb/vmpeg/0/dst_* to the display has 1280x720 for Nexus
format 46 (3840x2160p25); the other 3840x2160 formats and the same entry of
the second window's table have 3840x2160. Each window update at 2160p25 (also
at every enigma2 start) shrank the picture to 1280x720 in the top left corner.
The patcher copies the second window's 3840x2160 into the affected entries of
the main table, three bytes per driver. vusolo4k lacks the symbol of the split
function part; it is reached through the tail branch of the named function.
The Gigablue/Lite dvb.ko does not contain this code.

  - vuuno4k 20250706.r1: reproduced without the patch (one dst_apply at
    2160p25 gives 1280x720) and checked with the patched driver via HDMI
    capture: boot at 2160p25, enigma2 restart at 2160p, dst_apply at 2160p25.
  - The expanded do_install bodies of all seven recipes ran twice against the
    extracted vendor archives with identical outputs; Ultimo's gamma step
    still yields the reference hash above before the window step.
  - The buildhost's BitBake parser resolves vuuno4k to PR 20250706.r1.1 with
    profile vuplus4k and Ultimo to 20250706.r2.3 with profile ultimo4k.
  - Already patched files are left alone; the Gigablue dvb.ko is refused.
  - Python syntax, Ruff and git diff whitespace checks passed.
The other six drivers were not tested on hardware.

Original / patched dvb-bcm*.ko SHA256:
  vuduo4k 20250706.r1 dvb-bcm7278.ko:
    6a20f975df7886259bcb5a16937dd6c91de5d7a1f915408f7696a2f55b300bd5
    c4bfe6b8ce70b05f7cb974ce1f9ea40e5956cdca47037690f2890c67a13ff282
  vuduo4kse 20250706.r2 dvb-bcm7444.ko:
    72724a90a64fbd2cfbe2758407fbec9cae97254cbe6fde716e1ee1a35f20fba8
    265e3a21f301a665da9befbd74966bf7393ca79a44e240e56735b516abbc85b5
  vusolo4k 20190424.r1 dvb-bcm7376.ko:
    4339f1fb3bcc6b14359bb6822582edd4e1be225b5ed2857860726f20a875eef1
    6b0b5e526cb7fedc949dafea32f1c18d0b5f60bdd81219451385ca9f0f4b86d3
  vuultimo4k 20250706.r2 dvb-bcm7444.ko (gamma + window):
    4b0d19550a20871af3adc0c9b7b9c02dcab7e5694f182b2fc0e3f9ddc4d555e9
    09818cd4067cf3643e1e4cea74f08a6c203730b4d515ce9b7f131ef6fe5a433b
  vuuno4k 20250706.r1 dvb-bcm7252s.ko:
    b91384dc65d7986b47b24261594d436549e1b26543ecdc67237e4cba60d08633
    d7d245ca92c154df648dd3a00935c652d52b82e13e4af0147c8f8799c2f3f9b4
  vuuno4kse 20250706.r1 dvb-bcm7252sse.ko:
    d67516fbbbcdacb1221ba811b67f9dec1ffa0c32ee2e12de145d60326fb576f1
    52d04048f126925e3d4c45c27d83a256694e4ae3ac2f2b1cab72df7be62d7c39
  vuzero4k 20210407.r1 dvb-bcm72604.ko:
    a7e1856c9286e3c1d322e2ab9e60817131182692e03af394b206db52f49f8c29
    f3e1fb68b73472a2b8e6360414ad1cfa37309cdca0544896019bb71a5a2e0827

DD+ / DTS-HD audio for Ultimo 4K and Duo 4K SE on 2026-12-07
--------------------------------------------------------------
Both boxes use the same dvb-bcm7444.ko code at different offsets.  The
20250706.r2 archives already carry the DD+ 4x HDMI connector fix.  The
order is patch_dvb_bcm7444_gamma.py, patch_dvb_vuplus4k_audio.py, then
patch_dvb_video_window.py.  patch_dvb_vuplus4k_audio.py adds:

  - DD+ reconnect: when DD+ is routed to HDMI passthrough, the first picture
    of the new channel makes the driver redo the normal routing once
    (bcm7335_hdmi_audio_change, as a zap or an audio track change does).
    Fixes silent DD+ on encrypted channels and, in most cases, when booting
    onto a DD+ channel.  HDMI audio is never disconnected.
  - Audio output timebase: the driver leaves the HDMI and S/PDIF audio
    outputs on timebase 0, which follows the live stream's PCR, while the
    decoders' STC runs on the free-running timebase 1.  The 25-30 ppm
    difference makes DD+ passthrough drop or repeat one 32 ms frame every
    18 to 21 minutes on live TV and IPTV.  At the start of every audio
    routing (zap, audio track change, downmix setting) both outputs are put
    on timebase 1 for DD+ passthrough and on timebase 0 for everything else,
    as before; PCM (MPEG, downmix) is silent on timebase 1.
  - DTS-HD passthrough (mode 16 / codec 13) on the 16x HDMI connector when
    the receiver supports it, DTS core otherwise; plain DTS is unchanged.

The gamma patcher must run first. The audio patcher checks the input md5
against the known drivers with the gamma fix. An unknown input skips audio
with a warning. A machine mismatch or an unexpected output md5 is fatal.

Hardware tests on the Ultimo 4K with all three patchers, stcbind as usual:
  IPTV DD+ for 21, 55 (and, without the window fix, 48) minutes without
  dropouts; before the timebase fix the same IPTV channel dropped out after
  about 18 minutes with and without the window fix.  Boot onto FTA and
  encrypted DD+, zaps MPEG/AAC/DD to DD+, DD+ to DD+, encrypted DD+.
  The DD+-only timebase choice (MPEG/PCM back on timebase 0) is not yet
  hardware-tested.
  Known limitation: booting straight onto a DD+ channel is still silent on
  about one boot in five; zapping away and back restores the sound.
The Duo 4K SE output has the same code as the Ultimo one at its own offsets
and has not been tested on hardware yet.

Original / patched dvb-bcm7444.ko (gamma + audio + video window):
  vuultimo4k 20250706.r2:
    sha256 4b0d19550a20871af3adc0c9b7b9c02dcab7e5694f182b2fc0e3f9ddc4d555e9
    sha256 6cb006b83125ac899759d5971a4314ddb9c3f996608c0fd70e557bfca086eb6f
  vuduo4kse 20250706.r2:
    sha256 72724a90a64fbd2cfbe2758407fbec9cae97254cbe6fde716e1ee1a35f20fba8
    sha256 d0208a109ed53c83ab9f337d43736181ebfa12b856b15dd4b208368a378d6134

Hang on closing recording filters, all VU+ 4K proxies, on 2026-12-17
--------------------------------------------------------------------
A filter with DMX_OUT_TS_TAP on the video PID, opened and closed at every zap,
ends in a kernel Oops in bcm7335_recpump_dataready or in a deadlock between it
and bcm7335_recpump_stop; enigma2 hangs either way.  All seven drivers have the
same code there.  patch_dvb_recpump.py runs last, after the other patchers.  It
does not depend on known checksums: it finds the functions through the symbol
table and compares every instruction it replaces. An unsupported layout
skips the recpump fix with a warning.

Hardware test on the Uno 4K, a zap every 0.6 to 1.2 s with such filters open:
  without the fix an Oops after 19 to 220 zaps, five times out of five
  with the patched driver 400 zaps without an Oops or a blocked task
  two streams at the same time deliver data as before
On the Ultimo 4K of a user the hang is gone so far.  The other five outputs were
only compared with the Uno 4K's code, not run.
Not fixed: when several filters share a recpump and the first one is closed,
the others may get no more data, as before.

All fixes before this one / with it:
  vuultimo4k:
    6cb006b83125ac899759d5971a4314ddb9c3f996608c0fd70e557bfca086eb6f
    6b74a22505548115bdfe95d56874604635caca960d7386276d5513ae7c708e8d
  vuduo4kse:
    d0208a109ed53c83ab9f337d43736181ebfa12b856b15dd4b208368a378d6134
    7984a4fd8cc53aad96ba26d612240f43b9df242736fc1b06036a9e363daf4a89
  vuuno4k:
    d7d245ca92c154df648dd3a00935c652d52b82e13e4af0147c8f8799c2f3f9b4
    c0ecc161e685a790d701368cd8aaf6b214db4b7a75d900770f548e77a2c046bd
  vuuno4kse:
    52d04048f126925e3d4c45c27d83a256694e4ae3ac2f2b1cab72df7be62d7c39
    d00e4c2e1f8704e1877c8596717d4490ae907f324e671ba44b87468f56298833
  vuduo4k:
    c4bfe6b8ce70b05f7cb974ce1f9ea40e5956cdca47037690f2890c67a13ff282
    d96a6f02b2531d5a66203b297c4a0b90aa8182c5775337884a19297336119335
  vusolo4k:
    6b0b5e526cb7fedc949dafea32f1c18d0b5f60bdd81219451385ca9f0f4b86d3
    ff14a747781ffeb58dd12fe5b442047992a9f7267bee1a5a162a1a83669abc34
  vuzero4k:
    f3e1fb68b73472a2b8e6360414ad1cfa37309cdca0544896019bb71a5a2e0827
    b8812adfe97691dd0e5f2fa37b372d4a2470dd24932e00d1d054b050107adb20

Hang on stopping the video PES recpump, all VU+ 4K proxies, on 2026-12-21
-------------------------------------------------------------------------
The video PES filter has a recpump and a mutex of its own.  The function that
stops it closes the recpump with that mutex held, while video_recpump_dataready
waits for it: enigma2 hangs in NEXUS_Recpump_Close on zapping or on shutdown,
when a reader keeps the video PID busy (FCC).  The callback also returns in four
places without letting go of the mutex.  patch_dvb_recpump.py fixes both, in the
same way as the recording filters above; the stop function has no symbol and is
found through its calls.  All seven drivers have the same code there, at their
own offsets.

Hardware test on the Uno 4K with FCC, a reader on the video PID opening and
closing TS and PES filters every 0.12 s:
  with the fix above only, a hang after 918 closes, with the stack of the user
  with the patched driver 8445 closes in 12 runs without a hang or an Oops
On the Solo 4K of a user the hangs on zapping and on restarting the GUI are gone
so far.  The other five outputs were only compared with the Uno 4K's code, not
run.

All fixes before this one / with it:
  vuultimo4k:
    6b74a22505548115bdfe95d56874604635caca960d7386276d5513ae7c708e8d
    b98816ac873adc322b22ad527c1590980877b6c488a883ba10ae9ac6f6a24d35
  vuduo4kse:
    7984a4fd8cc53aad96ba26d612240f43b9df242736fc1b06036a9e363daf4a89
    8c8e6cb207e0df5088ab2016759e1fdd249554ddc61bf76efd87475f4a2100b1
  vuuno4k:
    c0ecc161e685a790d701368cd8aaf6b214db4b7a75d900770f548e77a2c046bd
    01a8231b5d4483d261ccfd0dad8239f82ae87f2f1c56f337a3720d05033f7680
  vuuno4kse:
    d00e4c2e1f8704e1877c8596717d4490ae907f324e671ba44b87468f56298833
    abd2245a11f8390d8db52422c4c7ccabbf52bb3b523dbe01b2015462bc4ae5ef
  vuduo4k:
    d96a6f02b2531d5a66203b297c4a0b90aa8182c5775337884a19297336119335
    bfe49d13b84ac42303fe25e0edb4ba161e95a82e1365ed1504007723dbd80d2b
  vusolo4k:
    ff14a747781ffeb58dd12fe5b442047992a9f7267bee1a5a162a1a83669abc34
    4069c58a82e2fe588c39d95c228eb3fe66891cfcf129a1110c0e097a4e62f322
  vuzero4k:
    b8812adfe97691dd0e5f2fa37b372d4a2470dd24932e00d1d054b050107adb20
    e90adfa22ecd6aa62300a95892532852e2e9509ded4d925cf6db06c2cb9b4042

TrueHD passthrough, Duo 4K Lite, Quad 4K Pro and Quad 4K / UE 4K, on 2026-12-29
-------------------------------------------------------------------------------
patch_nexus_truehd.py changes nexus.ko so that the passthrough buffer of nxserver
goes out as high bit rate audio, and makes that buffer 512 KB: the default of
128 KB lasts 43 ms, and a Quad 4K Pro had gaps of up to 58 ms between two writes,
heard as glitches (see its docstring). When it was applied, the package carries
the empty file truehd_passthrough, and the init script starts nxserver with
-enablePassthroughAudioPlayback. A driver the patcher refuses gets no file and
nxserver no option: the player then handles TrueHD as before.

gigablue-platform-util-gb7252 (Quad 4K, UE 4K) gets only this fix (profile
gb7252). Its nexus.ko has the same code at these places as the Duo 4K Lite.

Hardware test with a separate test player on the Duo 4K Lite or the Quad 4K Pro:
a sound bar and a TV show Dolby TrueHD and Dolby Atmos. The drivers of the other
receivers were only checked to have the code that is changed.

DTS-HD passthrough, Solo 4K, Uno 4K, Uno 4K SE, Zero 4K and Duo 4K, on 2026-12-30
---------------------------------------------------------------------------------
patch_dvb_vuplus4k_audio.py (patch_dvb_bcm7444_audio.py before) does for these
drivers what it does for DTS-HD on the Ultimo 4K and Duo 4K SE: a receiver with
DTS but no DTS-HD gets the DTS core instead of silence when a player asks for the
DTS-HD mode. That needs the EDID check: with /proc/stb/hdmi/bypass_edid_checking
on, DTS-HD goes out whatever the receiver reports, as before.

ARM emulation of the whole bcm7335_hdmi_audio_change of all five drivers, before
and after, with receivers with DTS-HD, with DTS only and without DTS: only the
DTS-HD mode with a DTS only receiver changes. 38 other codecs in 32 combinations
each: no difference but for codec 26, which no bypass mode selects.
Tested with a DTS-HD sound bar on the Solo 4K, Uno 4K, Zero 4K and Duo 4K: DTS,
DTS-HD and DTS:X. Not tested on hardware: a receiver with DTS only.
The Ultimo 4K and Duo 4K SE drivers stay the same byte for byte.

All fixes before this one / with it:
  vuuno4k:
    01a8231b5d4483d261ccfd0dad8239f82ae87f2f1c56f337a3720d05033f7680
    574571b519704b566e23a10a43a20107378324f8a6acd7379d6b4ba7b8d7ef92
  vuuno4kse:
    abd2245a11f8390d8db52422c4c7ccabbf52bb3b523dbe01b2015462bc4ae5ef
    f7d654bdec3a7bf1d60946e0db34c1fb0189ceed64d0c8656ebb4a0d461a17cc
  vuduo4k:
    bfe49d13b84ac42303fe25e0edb4ba161e95a82e1365ed1504007723dbd80d2b
    5ecd6a5765278ce9caa89e965ea5003bdfc38e27d0f0b5a2103347e1c5a39eed
  vusolo4k:
    4069c58a82e2fe588c39d95c228eb3fe66891cfcf129a1110c0e097a4e62f322
    f431186aae0785a021aa816d4e315a081afe7c1e4ba29d9b605741e34c636c5a
  vuzero4k:
    e90adfa22ecd6aa62300a95892532852e2e9509ded4d925cf6db06c2cb9b4042
    6e7ddda423947ff55b77a5811bcb7ee090c6d8b197b194d4482c64726afb04ac
