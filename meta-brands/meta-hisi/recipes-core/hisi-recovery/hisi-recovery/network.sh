#!/bin/sh
# Every wired port with DHCP, then the time, which https needs.
ifconfig lo 127.0.0.1 up
for NET in /sys/class/net/eth*; do
    [ -d "$NET" ] || continue
    IF=${NET##*/}
    ifconfig "$IF" up
    udhcpc -i "$IF" -b -t 10 -T 3 -x hostname:@MACHINE@ -s /usr/share/hisi-recovery/udhcpc.sh -p "/run/udhcpc.$IF.pid" > /dev/null 2>&1 &
done
while :; do
    if [ -s /run/network/address ] && ntpd -n -q -p pool.ntp.org > /dev/null 2>&1; then
        : > /run/network/synchronised
        exit 0
    fi
    sleep 5
done
