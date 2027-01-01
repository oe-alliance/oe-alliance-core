/* Xsarius Q8 (Hi3798MV200) */
#ifndef HIDVB_BOARD_H
#define HIDVB_BOARD_H

/* no built-in tuner */
#define HIDVB_BOARD_TUNERS 0
/* virtual tuners for USB tuners, /dev/vtunerN */
#define HIDVB_BOARD_VTUNERS 2
/* GPIO of the antenna supply, -1: not present */
#define HIDVB_BOARD_ANTENNA_GPIO -1
/* four-digit panel with FD650 controller */
#define HIDVB_BOARD_FD650 0

/* Front panel, taken from the Android system (gpio-led) and the boot loader. -1: not present */
#define HIDVB_BOARD_LCD_RESET_GPIO -1
#define HIDVB_BOARD_LCD_DC_GPIO -1
/* LED green and red, red with level 0 (seen on the box). Android sets it to 1 after its start. */
#define HIDVB_BOARD_LED_GPIO 43
#define HIDVB_BOARD_LED_RED_LEVEL 0
/* the only key, 0: pressed. The boot loader starts the recovery with it, Android resets the box with it. */
#define HIDVB_BOARD_POWER_KEY_GPIO 42

/* RTL8822BU at the USB, taken from the Android kernel for this type (92). -1: not present */
#define HIDVB_BOARD_WIRELESS_RESET_GPIO 31
#define HIDVB_BOARD_WIFI_GPIO 26
#define HIDVB_BOARD_BLUETOOTH_GPIO 25

#endif
