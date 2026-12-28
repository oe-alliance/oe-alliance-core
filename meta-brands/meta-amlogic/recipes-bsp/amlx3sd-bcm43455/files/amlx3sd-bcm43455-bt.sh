#!/bin/sh
### BEGIN INIT INFO
# Provides:          amlx3sd-bcm43455-bt
# Short-Description: Bluetooth of the BCM43455 (AP6255) on uart_A
### END INIT INFO
# Only on the DreamTV Mini UltraHD and the Mecool KM9 Pro (same wiring). The aml_bt rfkill driver drives the reset pin
# (GPIOX_17) only when the radio is unblocked, as the Android Bluetooth service does:
# block and unblock it once. hciattach loads /lib/firmware/brcm/BCM4345C0.hcd at 115200 baud,
# then runs the UART at 1500000 baud with flow control (hci_bcm via btattach keeps
# 115200, too slow for A2DP). The address comes from the OTP of the module.

grep -qsE "dreamtv,mini-ultrahd|mecool,km9pro" /proc/device-tree/compatible || exit 0

case "$1" in
start)
	pidof hciattach >/dev/null && exit 0
	for r in /sys/class/rfkill/rfkill*; do
		[ "$(cat $r/name)" = bt-dev ] || continue
		echo 1 > $r/soft
		echo 0 > $r/soft
	done
	hciattach -t 30 /dev/ttyS1 bcm43xx 1500000 flow
	;;
stop)
	killall -q hciattach
	;;
restart)
	$0 stop
	sleep 1
	$0 start
	;;
*)
	echo "Usage: $0 {start|stop|restart}"
	exit 1
	;;
esac
exit 0
