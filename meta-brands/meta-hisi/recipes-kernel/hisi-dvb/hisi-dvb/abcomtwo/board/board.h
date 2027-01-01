/* AB-COM Two (Hi3798CV200) */
#ifndef HIDVB_BOARD_H
#define HIDVB_BOARD_H

/* Built-in tuners, see board-tuners.inc: Si2166/AV2017 and AVL6762/MxL608 */
#define HIDVB_BOARD_TUNERS 2
/* virtual tuners for USB tuners, /dev/vtunerN */
#define HIDVB_BOARD_VTUNERS 0
/* GPIO of the antenna supply, -1: not known */
#define HIDVB_BOARD_ANTENNA_GPIO -1
/* four-digit panel with FD650 controller */
#define HIDVB_BOARD_FD650 0

/* Front panel, taken from the Android system (libhi_msp.so, keyled and gpio-led). -1: not present */
/* display 160x128 with ST7735 at the SPI controller */
#define HIDVB_BOARD_LCD_RESET_GPIO 35
#define HIDVB_BOARD_LCD_DC_GPIO 36
/* LED green and red, red with level 1 */
#define HIDVB_BOARD_LED_GPIO 43
#define HIDVB_BOARD_LED_RED_LEVEL 1
/* power key, 0: pressed */
#define HIDVB_BOARD_POWER_KEY_GPIO 45

/* RTL8822CU at the USB, taken from the Android kernel for this type (48, Cv200LcdAis). -1: not present */
#define HIDVB_BOARD_WIRELESS_RESET_GPIO 38
#define HIDVB_BOARD_WIFI_GPIO 37
#define HIDVB_BOARD_BLUETOOTH_GPIO 52

#endif
