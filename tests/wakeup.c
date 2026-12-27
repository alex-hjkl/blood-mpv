// Exercise a real OS event loop, including teardown with a pending wakeup.
#include "../src/bridge.c"
#include <assert.h>
#include <poll.h>
#include <pthread.h>

// Simulate concurrent opens of the same URI by the decoder and prefetcher.
static void *read_source(void *opaque) {
    mpv_stream_cb_info info = {0};
    assert(stream_open(opaque, "asset://fixture", &info) == 0);
    assert(info.size_fn(info.cookie) == 256);
    for (int i = 0; i < 256; ++i) {
        char bytes[257] = {0};
        assert(info.seek_fn(info.cookie, i) == i);
        assert(info.read_fn(info.cookie, bytes, sizeof(bytes)) == 256 - i);
        for (int j = i; j < 256; ++j) assert((unsigned char)bytes[j-i] == j);
        assert(info.read_fn(info.cookie, bytes, 1) == 0);
        assert(info.seek_fn(info.cookie, -1) < 0);
        assert(info.seek_fn(info.cookie, 257) < 0);
        assert(info.seek_fn(info.cookie, 256) == 256);
    }
    info.close_fn(info.cookie);
    return NULL;
}

static void check_streams(resources *r) {
    unsigned char data[256];
    for (int i = 0; i < 256; ++i) data[i] = (unsigned char)i;
    assert(bmpv_register(r, "asset", data, sizeof(data)) == 0);
    memset(data, 0, sizeof(data));
    pthread_t workers[4];
    for (int i = 0; i < 4; ++i)
        assert(pthread_create(&workers[i], NULL, read_source, r->sources) == 0);
    for (int i = 0; i < 4; ++i) assert(pthread_join(workers[i], NULL) == 0);
}

static void *read_cancelled_feed(void *opaque) {
    char byte;
    assert(feed_read(opaque, &byte, 1) == -1);
    return NULL;
}

static void check_feeds(resources *r) {
    feed *f;
    mpv_stream_cb_info info;
    const unsigned char bytes[] = "abcd";
    char out[4];
    assert(bmpv_feed(r, "drain", 4, &f) == 0);
    assert(bmpv_write(f, bytes, 4) == 4);
    bmpv_finish(f, 0);
    assert(feed_open(f, "drain://", &info) == 0);
    assert(info.read_fn(f, out, 2) == 2 && f->data);
    assert(info.read_fn(f, out + 2, 2) == 2 && !f->data);
    assert(memcmp(out, bytes, 4) == 0);
    assert(info.read_fn(f, out, 4) == 0);
    info.close_fn(f);

    assert(bmpv_feed(r, "emptyfeed", 4, &f) == 0);
    bmpv_finish(f, 0);
    assert(!f->data && feed_read(f, out, 4) == 0);

    assert(bmpv_feed(r, "closedfeed", 4, &f) == 0);
    assert(feed_open(f, "closedfeed://", &info) == 0);
    assert(bmpv_write(f, bytes, 4) == 4);
    info.close_fn(f);
    assert(!f->data && bmpv_write(f, bytes, 4) == -1);
    bmpv_finish(f, 0);

    assert(bmpv_feed(r, "cancelledfeed", 4, &f) == 0);
    assert(feed_open(f, "cancelledfeed://", &info) == 0);
    pthread_t reader;
    assert(pthread_create(&reader, NULL, read_cancelled_feed, f) == 0);
    bmpv_finish(f, 1);
    assert(pthread_join(reader, NULL) == 0);
    assert(!f->data);
    info.close_fn(f);
}

// Check both pipe ends before another open can reuse their descriptor numbers.
static void check_close(resources *r, void (*destroy)(resources *)) {
    assert(r && bmpv_wakeup(r) >= 0);
    int reader = r->pipefd[0], writer = r->pipefd[1];
    assert(fcntl(reader, F_GETFD) >= 0 && fcntl(writer, F_GETFD) >= 0);
    mpv_wakeup(r->mpv);
    destroy(r);
    assert(fcntl(reader, F_GETFD) == -1 && errno == EBADF);
    assert(fcntl(writer, F_GETFD) == -1 && errno == EBADF);
}

static void check_repeated_cleanup(void) {
    for (int i = 0; i < 8; ++i) {
        mpv_handle *h = mpv_create();
        assert(h && mpv_initialize(h) == 0);
        resources *player = bmpv_new(h);
        assert(player && bmpv_wakeup(player) >= 0);
        for (int j = 0; j < 8; ++j) {
            mpv_handle *client = mpv_create_client(h, NULL);
            assert(client);
            check_close(bmpv_new(client), bmpv_dispose_client);
        }
        check_close(player, bmpv_destroy);
    }
}

int main(void) {
    check_repeated_cleanup();
    mpv_handle *h = mpv_create();
    assert(h && mpv_initialize(h) == 0);
    resources *r = bmpv_new(h);
    assert(r);
    check_streams(r);
    check_feeds(r);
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
    // Fill the nonblocking pipe. The callback must coalesce notifications
    // without waiting for the event loop or leaking EAGAIN to its caller.
    assert(fcntl(r->pipefd[1], F_GETFL) & O_NONBLOCK);
    char block[1024] = {0};
    while (write(r->pipefd[1], block, sizeof(block)) > 0) {}
    assert(errno == EAGAIN);
    while (write(r->pipefd[1], block, 1) > 0) {}
    errno = EDOM;
    notify(r);
    assert(errno == EDOM);
    assert(poll(&fd, 1, 0) == 1);
    bmpv_ack(r);
    assert(poll(&fd, 1, 0) == 0);
    mpv_wakeup(h);
    bmpv_destroy(r);
    assert(fcntl(fd.fd, F_GETFD) < 0 && errno == EBADF);
    return 0;
}
