#!/bin/sh
# SPDX-License-Identifier: GPL-3.0-only
# Ethernet with DHCP and the time over NTP for the downloads of the WeTek
# recovery (TLS checks the certificate dates). Status in /run/wetek-network.
state=/run/wetek-network
mkdir -p "$state"
ip link set lo up

for _ in $(seq 1 50); do
	[ -e /sys/class/net/eth0 ] && break
	sleep 0.2
done
ip link set eth0 up || exit 1

cat > "$state/udhcpc.script" <<'EOF'
#!/bin/sh
state=/run/wetek-network
case "$1" in
deconfig)
	ip addr flush dev "$interface"
	rm -f "$state/address"
	;;
bound|renew)
	ip addr flush dev "$interface"
	ip addr add "$ip/${mask:-24}" dev "$interface"
	[ -n "$router" ] && ip route replace default via "${router%% *}" dev "$interface"
	: > /etc/resolv.conf
	for server in $dns; do echo "nameserver $server" >> /etc/resolv.conf; done
	echo "$ip" > "$state/address"
	;;
esac
EOF
chmod +x "$state/udhcpc.script"
udhcpc -i eth0 -b -t 10 -T 3 -s "$state/udhcpc.script"

for _ in $(seq 1 60); do
	[ -e "$state/address" ] && break
	sleep 1
done
[ -e "$state/address" ] || exit 0
for server in pool.ntp.org time.google.com; do
	if ntpd -n -q -p "$server"; then
		touch "$state/synchronised"
		break
	fi
done
