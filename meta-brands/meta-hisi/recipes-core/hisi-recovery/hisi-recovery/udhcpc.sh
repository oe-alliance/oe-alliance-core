#!/bin/sh
# Called by udhcpc. /run/network/address is what the TV and the front display show.
case "$1" in
    deconfig)
        ifconfig "$interface" 0.0.0.0
        rm -f /run/network/address
        ;;
    bound|renew)
        ifconfig "$interface" "$ip" netmask "${subnet:-255.255.255.0}" ${broadcast:+broadcast "$broadcast"}
        while route del default gw 0.0.0.0 dev "$interface" 2>/dev/null; do :; done
        for R in $router; do route add default gw "$R" dev "$interface"; break; done
        for D in $dns; do echo "nameserver $D"; done > /run/resolv.conf
        echo "$ip" > /run/network/address.new
        mv /run/network/address.new /run/network/address
        [ "$1" = renew ] || echo "[recovery] $interface: http://$ip" > /dev/console
        ;;
esac
