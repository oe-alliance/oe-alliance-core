# Also for the boot menu (hisi-initramfs), which loads the first ones.

# Framebuffer memory in KB: two pages with 2560x1440 need 28800, Enigma2 keeps its pixmaps in the rest.
# It maps the memory once at its start, so the size must not change afterwards.
HISI_FB_MEMORY = "40960"

# Driver of the GPU: Mali-T720 and Mali-450
HISI_GPU_LOAD:hisi3798cv200 = "kds mali_kbase"
HISI_GPU_LOAD:hisi3798mv200 = "mali"

# Loaded at the start, in the order of the SDK (scripts/Makefile). Not in the list although built:
# ddr (bandwidth measurement), hi_advca (key handling), hi_pmoc (firmware of the standby
# controller), hi_ir (hisi-dvb has an input driver).
HISI_MSP_LOAD = "hi_media hi_mmz hi_common hi_pdm hi_pq hi_cipher hi_hdmi hi_vou hi_gpio \
    hi_gpio_i2c:i2cmode=2 hi_i2c hi_tde hi_otp hi_demux hi_adec hi_vfmw hi_vpss hi_vdec hi_adsp hi_aiao \
    hi_sync hi_pvr hi_mce hi_pwm hi_fb:video=vram0_size:${HISI_FB_MEMORY} ${HISI_GPU_LOAD} hi_dbe hi_jpeg hi_jpge hi_png hi_venc \
    hi_aenc hi_omxvdec hi_gfx2d hi_spi hi_sci"
