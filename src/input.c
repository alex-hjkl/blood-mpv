#include <mpv/client.h>
#include <limits.h>
#include <stdlib.h>
#include <string.h>

// Input trees belong to the wrapper. Keys and strings live in the enclosing
// Blood arena. Only libmpv-created results use mpv_free_node_contents.
mpv_node *bmpv_input(void) { return calloc(1, sizeof(mpv_node)); }

static void clear_input(mpv_node *n) {
    if (n->format == MPV_FORMAT_NODE_ARRAY || n->format == MPV_FORMAT_NODE_MAP) {
        mpv_node_list *l = n->u.list;
        for (int i = 0; i < l->num; ++i) clear_input(&l->values[i]);
        free(l->values);
        free(l->keys);
        free(l);
    } else if (n->format == MPV_FORMAT_BYTE_ARRAY) {
        free(n->u.ba);
    }
}

void bmpv_input_free(mpv_node *n) {
    clear_input(n);
    free(n);
}

void bmpv_input_text(mpv_node *n, char *s) {
    *n = (mpv_node){.format = MPV_FORMAT_STRING, .u.string = s};
}
void bmpv_input_flag(mpv_node *n, int v) {
    *n = (mpv_node){.format = MPV_FORMAT_FLAG, .u.flag = v};
}
void bmpv_input_int(mpv_node *n, int64_t v) {
    *n = (mpv_node){.format = MPV_FORMAT_INT64, .u.int64 = v};
}
void bmpv_input_real(mpv_node *n, double v) {
    *n = (mpv_node){.format = MPV_FORMAT_DOUBLE, .u.double_ = v};
}

int bmpv_input_bytes(mpv_node *n, const void *data, size_t len) {
    if (len > SIZE_MAX - sizeof(mpv_byte_array)) return MPV_ERROR_NOMEM;
    mpv_byte_array *a = malloc(sizeof(*a) + len);
    if (!a) return MPV_ERROR_NOMEM;
    a->data = a + 1;
    a->size = len;
    if (len) memcpy(a->data, data, len);
    *n = (mpv_node){.format = MPV_FORMAT_BYTE_ARRAY, .u.ba = a};
    return 0;
}

int bmpv_input_list(mpv_node *n, uint64_t count, int map) {
    if (count > INT_MAX) return MPV_ERROR_INVALID_PARAMETER;
    mpv_node_list *l = calloc(1, sizeof(*l));
    if (!l) return MPV_ERROR_NOMEM;
    *n = (mpv_node){.format = map ? MPV_FORMAT_NODE_MAP : MPV_FORMAT_NODE_ARRAY, .u.list = l};
    if (count) {
        l->values = calloc(count, sizeof(*l->values));
        if (map) l->keys = calloc(count, sizeof(*l->keys));
        if (!l->values || (map && !l->keys)) return MPV_ERROR_NOMEM;
    }
    l->num = (int)count;
    return 0;
}

mpv_node *bmpv_input_item(mpv_node *n, uint64_t i, char *key) {
    mpv_node_list *l = n->u.list;
    if (l->keys) l->keys[i] = key;
    return &l->values[i];
}
