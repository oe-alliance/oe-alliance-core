# Called synchronously at S65 only. A successful launch of the background
# processes does not mean that the kernel has registered the framebuffer.
start_with_framebuffer() {
    for attempt in 1 2; do
        "$@" || echo "Platform startup failed (attempt $attempt)" >&2
        # Allow five seconds for each attempt, including a failed module
        # load racing with an earlier start. Never block rcS indefinitely.
        ticks=100
        while [ ! -c /dev/fb0 ] && [ "$ticks" -gt 0 ]; do
            if usleep 50000 2>/dev/null; then
                ticks=$((ticks - 1))
            else
                sleep 1
                ticks=$((ticks - 20))
            fi
        done
        [ -c /dev/fb0 ] && return 0
    done
    echo "Platform startup timed out waiting for /dev/fb0" >&2
    return 1
}
