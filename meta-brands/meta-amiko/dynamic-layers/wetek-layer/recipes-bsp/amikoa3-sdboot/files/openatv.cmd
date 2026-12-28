echo "openATV: starting from the SD card"
setenv bootargs console=ttyS0,115200n8 vmalloc=256m a9_clk_max=1512000000 logo=osd1,loaded,${fb_addr},${outputmode},full hdmitx=cecf
if fatload mmc 0 ${loadaddr} kernel.img; then bootm ${loadaddr}; fi
echo "openATV: no kernel.img"
