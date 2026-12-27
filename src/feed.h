#ifndef BLOOD_MPV_FEED_H
#define BLOOD_MPV_FEED_H

// A producer and the player each own one reference. The latter covers
// every callback through mpv_terminate_destroy, including a blocked read.
#ifdef _WIN32
typedef SRWLOCK feed_mutex;
typedef CONDITION_VARIABLE feed_cond;
#define feed_lock(f) AcquireSRWLockExclusive(&(f)->mutex)
#define feed_unlock(f) ReleaseSRWLockExclusive(&(f)->mutex)
#define feed_signal(f) WakeConditionVariable(&(f)->ready)
#define feed_wait(f) SleepConditionVariableSRW(&(f)->ready, &(f)->mutex, INFINITE, 0)
#else
#include <pthread.h>
typedef pthread_mutex_t feed_mutex;
typedef pthread_cond_t feed_cond;
#define feed_lock(f) pthread_mutex_lock(&(f)->mutex)
#define feed_unlock(f) pthread_mutex_unlock(&(f)->mutex)
#define feed_signal(f) pthread_cond_signal(&(f)->ready)
#define feed_wait(f) pthread_cond_wait(&(f)->ready, &(f)->mutex)
#endif

typedef struct feed {
    struct feed *next;
    feed_mutex mutex;
    feed_cond ready;
    unsigned refs;
    int opened, eof, cancelled;
    size_t start, used, capacity;
    unsigned char *data;
} feed;

static void feed_release(feed *f) {
    feed_lock(f);
    unsigned refs = --f->refs;
    feed_unlock(f);
    if (!refs) {
#ifndef _WIN32
        pthread_cond_destroy(&f->ready);
        pthread_mutex_destroy(&f->mutex);
#endif
        free(f->data);
        free(f);
    }
}

// Only the ring is disposable while mpv still holds the callback cookie.
// Call with the mutex held after cancellation or once EOF is drained.
static void feed_discard_locked(feed *f) {
    free(f->data);
    f->data = NULL;
    f->used = 0;
}

static void feed_cancel(void *cookie) {
    feed *f = cookie;
    feed_lock(f);
    f->cancelled = 1;
    feed_discard_locked(f);
    feed_signal(f);
    feed_unlock(f);
}

static int64_t feed_read(void *cookie, char *out, uint64_t len) {
    feed *f = cookie;
    feed_lock(f);
    while (!f->cancelled && !f->used && !f->eof) feed_wait(f);
    if (f->cancelled) {
        feed_unlock(f);
        return -1;
    }
    size_t n = f->capacity - f->start;
    if (n > len) n = len;
    if (n > f->used) n = f->used;
    if (n) memcpy(out, f->data + f->start, n);
    f->start = (f->start + n) % f->capacity;
    f->used -= n;
    if (f->eof && !f->used) feed_discard_locked(f);
    feed_unlock(f);
    return (int64_t)n;
}

static int feed_open(void *opaque, char *uri, mpv_stream_cb_info *info) {
    (void)uri;
    feed *f = opaque;
    feed_lock(f);
    int unavailable = f->opened || f->cancelled;
    f->opened = 1;
    feed_unlock(f);
    if (unavailable) return MPV_ERROR_LOADING_FAILED;
    *info = (mpv_stream_cb_info){.cookie=f, .read_fn=feed_read,
                                .cancel_fn=feed_cancel, .close_fn=feed_cancel};
    return 0;
}

int64_t bmpv_write(feed *f, const unsigned char *data, size_t len) {
    feed_lock(f);
    if (f->cancelled || f->eof) {
        feed_unlock(f);
        return -1;
    }
    size_t n = f->capacity - f->used;
    if (n > len) n = len;
    size_t pos = (f->start + f->used) % f->capacity;
    size_t first = f->capacity - pos;
    if (first > n) first = n;
    if (first) memcpy(f->data + pos, data, first);
    if (n > first) memcpy(f->data, data + first, n - first);
    f->used += n;
    feed_signal(f);
    feed_unlock(f);
    return (int64_t)n;
}

void bmpv_finish(feed *f, int cancel) {
    feed_lock(f);
    if (cancel) f->cancelled = 1;
    f->eof = 1;
    if (cancel || !f->used) feed_discard_locked(f);
    feed_signal(f);
    feed_unlock(f);
    feed_release(f);
}
#endif
