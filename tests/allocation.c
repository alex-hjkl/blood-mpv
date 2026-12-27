#ifndef _GNU_SOURCE
#define _GNU_SOURCE
#endif
#include <assert.h>
#include <stdlib.h>

// Interpose only in the included wrapper code. libmpv uses its own allocator.
static size_t attempts, fail_at, live;
static void *blocks[32];

static void *track(void *p) {
    assert(p && live < sizeof(blocks) / sizeof(*blocks));
    blocks[live++] = p;
    return p;
}

static void *test_malloc(size_t size) {
    return ++attempts == fail_at ? NULL : track(malloc(size));
}

static void *test_calloc(size_t count, size_t size) {
    return ++attempts == fail_at ? NULL : track(calloc(count, size));
}

static void test_free(void *p) {
    if (!p) return;
    size_t i = 0;
    while (i < live && blocks[i] != p) ++i;
    assert(i < live);
    blocks[i] = blocks[--live];
    blocks[live] = NULL;
    free(p);
}

#define malloc test_malloc
#define calloc test_calloc
// Also intercept the function pointer installed as the stream close callback.
#define free test_free
#include "../src/bridge.c"
#include "../src/input.c"
#undef free
#undef calloc
#undef malloc

static int input_tree(void) {
    mpv_node *root = bmpv_input();
    if (!root) return MPV_ERROR_NOMEM;
    int rc = bmpv_input_list(root, 2, 1);
    if (!rc) {
        mpv_node *array = bmpv_input_item(root, 1, "nested");
        rc = bmpv_input_bytes(bmpv_input_item(root, 0, "first"), "abc", 3);
        if (!rc) rc = bmpv_input_list(array, 2, 0);
        if (!rc) {
            bmpv_input_text(bmpv_input_item(array, 0, NULL), "borrowed");
            rc = bmpv_input_bytes(bmpv_input_item(array, 1, NULL), "xyz", 3);
        }
    }
    bmpv_input_free(root);
    return rc;
}

static int bridge(void) {
    mpv_handle *h = mpv_create();
    assert(h && mpv_initialize(h) == 0);
    resources *r = bmpv_new(h);
    if (!r) {
        mpv_terminate_destroy(h);
        return MPV_ERROR_NOMEM;
    }
    int rc = bmpv_register(r, "asset", "abc", 3);
    if (rc) assert(!r->sources && live == 1);
    if (!rc) {
        mpv_stream_cb_info info = {0};
        rc = stream_open(r->sources, "asset://fixture", &info);
        if (!rc) info.close_fn(info.cookie);
        else assert(!info.cookie);
        assert(live == 2);
    }
    if (!rc) {
        feed *f = NULL;
        rc = bmpv_feed(r, "drain", 4, &f);
        if (!rc) bmpv_finish(f, 0);
        else assert(!f && !r->feeds && live == 2);
    }
    bmpv_destroy(r);
    return rc;
}

static void sweep(int (*scenario)(void)) {
    attempts = fail_at = 0;
    assert(scenario() == 0 && live == 0);
    size_t total = attempts;
    assert(total > 0);
    for (fail_at = 1; fail_at <= total; ++fail_at) {
        attempts = 0;
        assert(scenario() == MPV_ERROR_NOMEM);
        assert(attempts >= fail_at && live == 0);
    }
}

int main(void) {
    sweep(input_tree);
    sweep(bridge);
    return 0;
}
