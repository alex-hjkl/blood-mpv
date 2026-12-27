#if !defined(_WIN32) && !defined(__APPLE__) && !defined(_GNU_SOURCE)
#define _GNU_SOURCE
#endif
#include <mpv/client.h>
#include <mpv/render.h>
#include <mpv/render_gl.h>
#include <mpv/stream_cb.h>
#include <stdlib.h>
#include <stdatomic.h>
#include <string.h>

// The root from mpv_get_property is owned. Child and reply snapshots only
// borrow their contents until the root is freed or the next wait, respectively.
_Static_assert(sizeof(mpv_node) == 16 && offsetof(mpv_node, format) == 8, "node ABI");
_Static_assert(sizeof(void *) == 8 && sizeof(mpv_event_id) == 4, "64-bit client ABI");
_Static_assert(offsetof(mpv_event, event_id) == 0 && offsetof(mpv_event, error) == 4 &&
               offsetof(mpv_event, reply_userdata) == 8 && offsetof(mpv_event, data) == 16,
               "event header ABI");
_Static_assert(offsetof(mpv_event_start_file, playlist_entry_id) == 0, "start file ABI");
_Static_assert(sizeof(mpv_end_file_reason) == 4 && offsetof(mpv_event_end_file, reason) == 0 &&
               offsetof(mpv_event_end_file, error) == 4 &&
               offsetof(mpv_event_end_file, playlist_entry_id) == 8, "end file ABI");
_Static_assert(sizeof(mpv_render_frame_info) == 16 && offsetof(mpv_render_frame_info, flags) == 0 &&
               offsetof(mpv_render_frame_info, target_time) == 8, "frame info ABI");

int bmpv_reply(mpv_event *e, mpv_node *out) {
    if (e->error < 0 || !e->data) return 0;
    if (e->event_id == MPV_EVENT_COMMAND_REPLY) {
        *out = ((mpv_event_command *)e->data)->result;
    } else if (e->event_id == MPV_EVENT_GET_PROPERTY_REPLY ||
               e->event_id == MPV_EVENT_PROPERTY_CHANGE) {
        mpv_event_property *p = e->data;
        if (p->format != MPV_FORMAT_NODE || !p->data) return 0;
        *out = *(mpv_node *)p->data;
    } else return 0;
    return 1;
}

const char *bmpv_log(mpv_event *e, int part) {
    mpv_event_log_message *m = e->data;
    return part == 0 ? m->prefix : part == 1 ? m->level : m->text;
}

const char *bmpv_text(const mpv_node *n) { return n->u.string; }
int64_t bmpv_int(const mpv_node *n) { return n->u.int64; }
double bmpv_real(const mpv_node *n) { return n->u.double_; }
int bmpv_flag(const mpv_node *n) { return n->u.flag; }
int bmpv_count(const mpv_node *n) { return n->u.list->num; }
const char *bmpv_key(const mpv_node *n, int i) { return n->u.list->keys[i]; }
void bmpv_child(const mpv_node *n, int i, mpv_node *out) { *out = n->u.list->values[i]; }
size_t bmpv_length(const mpv_node *n) { return n->u.ba->size; }
void bmpv_bytes(const mpv_node *n, void *out, size_t len) {
    if (len && len == n->u.ba->size) memcpy(out, n->u.ba->data, len);
}

// These callbacks run on mpv threads. All their storage is native and remains
// alive through mpv_terminate_destroy, including during cancellation.
#ifdef _WIN32
#include <windows.h>
#else
#include <errno.h>
#include <dlfcn.h>
#include <fcntl.h>
#include <sched.h>
#include <time.h>
#include <unistd.h>
#endif

#include "feed.h"

typedef struct source {
    struct source *next;
    size_t len;
    unsigned char data[];
} source;

typedef struct {
    mpv_handle *mpv;
    source *sources;
    feed *feeds;
    mpv_render_context *render;
    int gl;
#ifdef _WIN32
    HANDLE event;
#else
    int pipefd[2];
#endif
} resources;

static void notify(void *opaque) {
    resources *r = opaque;
#ifdef _WIN32
    SetEvent(r->event);
#else
    int saved = errno;
    // A full pipe already signals readiness. Never block the playback core.
    while (write(r->pipefd[1], "!", 1) < 0 && errno == EINTR) {}
    errno = saved;
#endif
}

// Wait for core_thread to pass startup playlist preparation and enter idle_loop,
// so an immediate append() never races with prepare_playlist() and starts playback.
int bmpv_init(mpv_handle *h) {
    int rc = mpv_initialize(h);
    if (rc < 0) return rc;
    int idle = 0;
    if (mpv_get_property(h, "idle-active", MPV_FORMAT_FLAG, &idle) == 0 && idle)
        return 0;
    char *mode = mpv_get_property_string(h, "idle");
    int waits = mode && strcmp(mode, "no") != 0;
    mpv_free(mode);
    if (!waits) return 0;
    for (int i = 0; i < 2000; ++i) {
        rc = mpv_get_property(h, "idle-active", MPV_FORMAT_FLAG, &idle);
        if (rc < 0 || idle) return rc;
#ifdef _WIN32
        Sleep(1);
#else
        if (i < 16) sched_yield();
        else nanosleep(&(struct timespec){0, 1000000}, NULL);
#endif
    }
    return MPV_ERROR_UNINITIALIZED;
}

// Native client IDs are scoped to a core. Addresses can be reused after close.
uint64_t bmpv_next_owner(void) {
    static _Atomic uint64_t next = 1;
    return atomic_fetch_add_explicit(&next, 1, memory_order_relaxed);
}

resources *bmpv_new(mpv_handle *h) {
    resources *r = calloc(1, sizeof(*r));
    if (!r) return NULL;
    r->mpv = h;
#ifndef _WIN32
    r->pipefd[0] = -1;
#endif
    return r;
}

int64_t bmpv_wakeup(resources *r) {
#ifdef _WIN32
    if (r->event) return (intptr_t)r->event;
    r->event = CreateEventW(NULL, TRUE, FALSE, NULL);
    if (!r->event) return -1;
#else
    if (r->pipefd[0] >= 0) return r->pipefd[0];
    int fd[2];
    if (pipe(fd) < 0) return -1;
    for (int i = 0; i < 2; ++i) {
        if (fcntl(fd[i], F_SETFD, FD_CLOEXEC) < 0 ||
            fcntl(fd[i], F_SETFL, O_NONBLOCK) < 0) {
            close(fd[0]);
            close(fd[1]);
            return -1;
        }
    }
    memcpy(r->pipefd, fd, sizeof(fd));
#endif
    mpv_set_wakeup_callback(r->mpv, notify, r);
    if (r->render) mpv_render_context_set_update_callback(r->render, notify, r);
#ifdef _WIN32
    return (intptr_t)r->event;
#else
    return r->pipefd[0];
#endif
}

void bmpv_ack(resources *r) {
#ifdef _WIN32
    if (r->event) ResetEvent(r->event);
#else
    if (r->pipefd[0] < 0) return;
    char buf[256];
    for (;;) {
        ssize_t n = read(r->pipefd[0], buf, sizeof(buf));
        if (n < 0 && errno == EINTR) continue;
        if (n < (ssize_t)sizeof(buf)) break;
    }
#endif
}

#ifndef _WIN32
// Resolve symbols from the desktop GL library already linked by the host.
// Keep audio-only binaries independent of the window system.
static void *gl_symbol(void *opaque, const char *name) {
    (void)opaque;
    return dlsym(RTLD_DEFAULT, name);
}

static int current_gl(void) {
#ifdef __APPLE__
    typedef void *(*cgl_current_fn)(void);
    cgl_current_fn cgl_current = (cgl_current_fn)gl_symbol(NULL, "CGLGetCurrentContext");
    if (!cgl_current || !cgl_current()) return 0;
#endif
    typedef const unsigned char *(*get_string_fn)(unsigned);
    get_string_fn get_string = (get_string_fn)gl_symbol(NULL, "glGetString");
    return get_string && get_string(0x1F02 /* GL_VERSION */);
}
#endif

int bmpv_renderer(resources *r, int gl) {
    mpv_render_param params[3] = {{MPV_RENDER_PARAM_API_TYPE, MPV_RENDER_API_TYPE_SW}};
    if (gl) {
#ifdef _WIN32
        free(r);
        return MPV_ERROR_NOT_IMPLEMENTED;
#else
        if (!current_gl()) {
            free(r);
            return MPV_ERROR_INVALID_PARAMETER;
        }
        params[0].data = MPV_RENDER_API_TYPE_OPENGL;
#endif
    }
#ifndef _WIN32
    mpv_opengl_init_params init = {.get_proc_address = gl_symbol};
    if (gl) params[1] = (mpv_render_param){MPV_RENDER_PARAM_OPENGL_INIT_PARAMS, &init};
#endif
    r->gl = gl;
    int rc = mpv_render_context_create(&r->render, r->mpv, params);
    // Blood still owns the original handle on construction failure.
    if (rc < 0) free(r);
    return rc;
}

int bmpv_gl_frame(resources *r, int fbo, int w, int h, int flip) {
    if (!r->render || !r->gl || fbo < 0 || w <= 0 || h <= 0 || w > 16384 || h > 16384)
        return MPV_ERROR_INVALID_PARAMETER;
    mpv_opengl_fbo target = {.fbo = fbo, .w = w, .h = h};
    int block = 0;
    mpv_render_param params[] = {
        {MPV_RENDER_PARAM_OPENGL_FBO, &target}, {MPV_RENDER_PARAM_FLIP_Y, &flip},
        {MPV_RENDER_PARAM_BLOCK_FOR_TARGET_TIME, &block}, {0}
    };
    return mpv_render_context_render(r->render, params);
}

int bmpv_frame_info(resources *r, mpv_render_frame_info *info) {
    if (!r->render) return MPV_ERROR_INVALID_PARAMETER;
    mpv_render_param p = {MPV_RENDER_PARAM_NEXT_FRAME_INFO, info};
    return mpv_render_context_get_info(r->render, p);
}

int bmpv_icc(resources *r, void *bytes, size_t size) {
    if (!r->render) return MPV_ERROR_INVALID_PARAMETER;
    mpv_byte_array data = {.data = bytes, .size = size};
    mpv_render_param p = {MPV_RENDER_PARAM_ICC_PROFILE, &data};
    return mpv_render_context_set_parameter(r->render, p);
}

void bmpv_swap(resources *r) {
    if (r->render) mpv_render_context_report_swap(r->render);
}

int bmpv_update(resources *r) {
    return r->render && (mpv_render_context_update(r->render) & MPV_RENDER_UPDATE_FRAME);
}

int bmpv_render(resources *r, uint32_t w, uint32_t h, uint32_t *pixels, size_t count) {
    if (!r->render || r->gl || !w || !h || w > 16384 || h > 16384 || count < (size_t)w * h)
        return MPV_ERROR_INVALID_PARAMETER;
    int dims[] = {(int)w, (int)h};
    size_t stride = w * 4;
    int block = 0;
    mpv_render_param params[] = {
        {MPV_RENDER_PARAM_SW_SIZE, dims}, {MPV_RENDER_PARAM_SW_FORMAT, "bgr0"},
        {MPV_RENDER_PARAM_SW_STRIDE, &stride}, {MPV_RENDER_PARAM_SW_POINTER, pixels},
        {MPV_RENDER_PARAM_BLOCK_FOR_TARGET_TIME, &block}, {0}
    };
    return mpv_render_context_render(r->render, params);
}

typedef struct { const source *src; size_t pos; } cursor;

static int64_t stream_read(void *cookie, char *out, uint64_t len) {
    cursor *c = cookie;
    size_t available = c->src->len - c->pos;
    size_t n = len < available ? len : available;
    if (n) memcpy(out, c->src->data + c->pos, n);
    c->pos += n;
    return (int64_t)n;
}

static int64_t stream_seek(void *cookie, int64_t offset) {
    cursor *c = cookie;
    if (offset < 0 || (uint64_t)offset > c->src->len) return MPV_ERROR_GENERIC;
    c->pos = (size_t)offset;
    return offset;
}

static int64_t stream_size(void *cookie) {
    return (int64_t)((cursor *)cookie)->src->len;
}

static int stream_open(void *opaque, char *uri, mpv_stream_cb_info *info) {
    (void)uri;
    cursor *c = calloc(1, sizeof(*c));
    if (!c) return MPV_ERROR_NOMEM;
    c->src = opaque;
    *info = (mpv_stream_cb_info){.cookie=c, .read_fn=stream_read, .seek_fn=stream_seek,
                                .size_fn=stream_size, .close_fn=free};
    return 0;
}

int bmpv_register(resources *r, const char *scheme, const void *data, size_t len) {
    if (!len || len > INT64_MAX) return MPV_ERROR_INVALID_PARAMETER;
    source *s = malloc(sizeof(*s) + len);
    if (!s) return MPV_ERROR_NOMEM;
    s->len = len;
    memcpy(s->data, data, len);
    int rc = mpv_stream_cb_add_ro(r->mpv, scheme, s, stream_open);
    if (rc < 0) { free(s); return rc; }
    s->next = r->sources;
    r->sources = s;
    return 0;
}

int bmpv_feed(resources *r, const char *scheme, uint32_t capacity, feed **out) {
    if (!capacity) return MPV_ERROR_INVALID_PARAMETER;
    feed *f = calloc(1, sizeof(*f));
    if (!f) return MPV_ERROR_NOMEM;
#ifdef _WIN32
    InitializeSRWLock(&f->mutex);
    InitializeConditionVariable(&f->ready);
#else
    if (pthread_mutex_init(&f->mutex, NULL)) { free(f); return MPV_ERROR_NOMEM; }
    if (pthread_cond_init(&f->ready, NULL)) {
        pthread_mutex_destroy(&f->mutex);
        free(f);
        return MPV_ERROR_NOMEM;
    }
#endif
    f->data = malloc(capacity);
    if (!f->data) {
        f->refs = 1;
        feed_release(f);
        return MPV_ERROR_NOMEM;
    }
    f->capacity = capacity;
    f->refs = 2;
    int rc = mpv_stream_cb_add_ro(r->mpv, scheme, f, feed_open);
    if (rc < 0) {
        f->refs = 1;
        feed_release(f);
        return rc;
    }
    f->next = r->feeds;
    r->feeds = f;
    *out = f;
    return 0;
}

static void dispose(resources *r, int root) {
    for (feed *f = r->feeds; f; f = f->next) feed_cancel(f);
    mpv_set_wakeup_callback(r->mpv, NULL, NULL);
    if (r->render) {
        mpv_render_context_set_update_callback(r->render, NULL, NULL);
        mpv_render_context_free(r->render);
    }
    if (root) mpv_terminate_destroy(r->mpv);
    else mpv_destroy(r->mpv);
    while (r->feeds) {
        feed *f = r->feeds;
        r->feeds = f->next;
        feed_release(f);
    }
    while (r->sources) {
        source *s = r->sources;
        r->sources = s->next;
        free(s);
    }
#ifdef _WIN32
    if (r->event) CloseHandle(r->event);
#else
    if (r->pipefd[0] >= 0) {
        close(r->pipefd[0]);
        close(r->pipefd[1]);
    }
#endif
    free(r);
}

void bmpv_destroy(resources *r) { dispose(r, 1); }
void bmpv_dispose_client(resources *r) { dispose(r, 0); }

int bmpv_message_count(mpv_event *e) {
    return ((mpv_event_client_message *)e->data)->num_args;
}
const char *bmpv_message_arg(mpv_event *e, int i) {
    return ((mpv_event_client_message *)e->data)->args[i];
}
const char *bmpv_hook_name(mpv_event *e) {
    return ((mpv_event_hook *)e->data)->name;
}
uint64_t bmpv_hook_id(mpv_event *e) {
    return ((mpv_event_hook *)e->data)->id;
}
