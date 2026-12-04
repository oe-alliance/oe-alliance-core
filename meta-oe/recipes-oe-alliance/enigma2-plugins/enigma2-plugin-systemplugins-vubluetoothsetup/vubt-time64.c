#include <stdint.h>
#include <sys/time.h>
#include <libusb-1.0/libusb.h>

struct vubt_timeval32 {
    int32_t sec;
    int32_t usec;
};

int vubt_handle_events_timeout32(libusb_context *ctx, const struct vubt_timeval32 *timeout)
{
    if (!timeout)
        return LIBUSB_ERROR_INVALID_PARAM;

    struct timeval tv = { .tv_sec = timeout->sec, .tv_usec = timeout->usec };
    return libusb_handle_events_timeout(ctx, &tv);
}
