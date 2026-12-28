#!/bin/sh
# SPDX-License-Identifier: GPL-3.0-only
# Recovery network: DHCP on Ethernet and NTP (for backup time stamps).
[ "$1" = start ] || exit 0
[ -e /run/amlx3sd/network ] && exit 0
touch /run/amlx3sd/network
(
    for n in $(seq 1 50); do [ -d /sys/class/net/eth0 ] && break; sleep .2; done
    ip link set lo up
    ip link set eth0 up || exit 1
    udhcpc -i eth0 -b -t 10 -T 2 -s /usr/share/udhcpc/default.script >/run/amlx3sd/udhcpc.log 2>&1
    ntpd -q -n -p pool.ntp.org >/dev/null 2>&1 &
) >/run/amlx3sd/network.log 2>&1 &
