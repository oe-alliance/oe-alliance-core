#!/bin/sh
# The image calls libreader 720P_50 synchronously during rcS. The worker's
# process name remains libreader for the existing Enigma2 launcher.
case "${1:-}" in
    720P_50) mode=720p50 ;;
    1080P_50) mode=1080p50 ;;
    # as in /proc/stb/video/videomode
    [1-9]*[pi][2-6][04-5]) mode=$1 ;;
    *) exec /usr/libexec/hisilicon/libreader "$@" ;;
esac
test -c /dev/hidvb-reader || exit 1
worker=/usr/libexec/hisilicon/libreader
for running in $(pidof libreader 2>/dev/null); do
    test "$(readlink "/proc/$running/exe")" != "$worker" || exit 0
done
# rcS starts before volatile logging is mounted. The kernel log is available
# at this point and also preserves errors from the first hardware calls.
# Start it again after a crash. The shell has the name libreader as well, so "killall libreader" ends both.
(
    while :; do
        "$worker" --mode "$mode"
        result=$?
        case $result in 0|1|2|130|137|143) exit $result ;; esac
        echo "libreader: ended by signal $((result - 128)), new start" >&2
        sleep 1
    done
) </dev/null >/dev/null 2>/dev/kmsg &
child=$!
for attempt in $(seq 1 20); do
    kill -0 "$child" 2>/dev/null || { wait "$child"; exit $?; }
    if test -n "$(cat /proc/stb/video/videomode 2>/dev/null)"; then
        exit 0
    fi
    sleep 1
done
kill "$child" 2>/dev/null
exit 1
