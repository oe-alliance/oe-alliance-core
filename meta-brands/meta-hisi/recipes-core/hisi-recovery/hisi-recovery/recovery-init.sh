#!/bin/sh
# Init of the recovery. The init of the boot menu has copied it into the RAM and mounted /proc, /sys, /dev and /run.
export PATH=/bin:/sbin:/usr/bin:/usr/sbin HOME=/root PYTHONDONTWRITEBYTECODE=1 LANG=C.UTF-8

log() { echo "[recovery] $*" > /dev/console; }

mkdir -p /dev/pts /run/media /run/network /run/dropbear /run/lock
mount -t devpts devpts /dev/pts
mount -t tmpfs -o mode=1777,size=75% tmpfs /tmp
mount -t tmpfs -o mode=0755,size=16m tmpfs /var
mkdir -p /var/log /var/run /var/lib /var/tmp
: > /run/resolv.conf
echo "@MACHINE@" > /proc/sys/kernel/hostname

log "$(cat /etc/hisi-recovery-version) on @MACHINE@"
/usr/share/hisi-recovery/network.sh &
# root has no password here, as in the receiver images
dropbear -R -B 2>/dev/null

while :; do
    setsid cttyhack sh -l < /dev/ttyAMA0 > /dev/ttyAMA0 2>&1
    sleep 1
done &

while :; do
    python3 -s /usr/share/hisi-recovery/recovery.py >> /run/recovery.log 2>&1
    log "The menu ended with $?: $(tail -n 1 /run/recovery.log)"
    sleep 3
done
