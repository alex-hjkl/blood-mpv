// Exercise a real OS event loop, including teardown with a pending wakeup.
#include "../src/bridge.c"
#include <assert.h>
#include <poll.h>

int main(void) {
    mpv_handle *h = mpv_create();
    assert(h && mpv_initialize(h) == 0);
    resources *r = bmpv_new(h);
    assert(r);
    struct pollfd fd = {.fd = (int)bmpv_wakeup(r), .events = POLLIN};
    assert(fd.fd >= 0);
    assert(poll(&fd, 1, 1000) == 1 && (fd.revents & POLLIN));
    bmpv_ack(r);
    while (mpv_wait_event(h, 0)->event_id != MPV_EVENT_NONE) {}
    assert(mpv_get_property_async(h, 123, "pause", MPV_FORMAT_NODE) == 0);
    int received = 0;
    for (int i = 0; i < 10 && !received; ++i) {
        assert(poll(&fd, 1, 1000) == 1 && (fd.revents & POLLIN));
        bmpv_ack(r);
        mpv_event *e;
        while ((e = mpv_wait_event(h, 0))->event_id != MPV_EVENT_NONE)
            if (e->event_id == MPV_EVENT_GET_PROPERTY_REPLY && e->reply_userdata == 123)
                received = 1;
    }
    assert(received);
    mpv_wakeup(h);
    bmpv_destroy(r);
    assert(fcntl(fd.fd, F_GETFD) < 0 && errno == EBADF);
    return 0;
}
