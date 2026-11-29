#include "midp_storage.h"
#include "../core/midp_core.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static FILE *g_pak_file = NULL;
static MidpPakHeader g_pak_hdr;
static MidpPakEntry *g_entries = NULL;
static char *g_string_pool = NULL;
static char g_res_dir[512];
static bool g_has_res_dir = false;

static uint64_t fnv1a_64(const char *s, size_t len) {
    uint64_t h = 0xCBF29CE484222325ULL;
    for (size_t i = 0; i < len; i++) {
        h ^= (uint8_t)s[i];
        h *= 0x100000001B3ULL;
    }
    return h;
}

static size_t normalize_path(const char *in, char *out, size_t cap) {
    if (!in || !out || cap == 0) return 0;
    size_t w = 0;
    const char *p = in;
    while (*p) {
        while (*p == '/' || *p == '\\') p++;
        if (!*p) break;
        const char *seg_start = p;
        while (*p && *p != '/' && *p != '\\') p++;
        size_t seg_len = (size_t)(p - seg_start);
        if (seg_len == 1 && seg_start[0] == '.') {
            continue;
        }
        if (seg_len == 2 && seg_start[0] == '.' && seg_start[1] == '.') {
            while (w > 0 && out[w - 1] != '/') w--;
            if (w > 0 && out[w - 1] == '/') w--;
            continue;
        }
        if (w > 0 && w + 1 < cap) {
            out[w++] = '/';
        }
        for (size_t i = 0; i < seg_len && w + 1 < cap; i++) {
            out[w++] = seg_start[i];
        }
    }
    out[w] = '\0';
    return w;
}

static int32_t pak_find_entry(const char *norm, size_t len) {
    if (!g_pak_file || !g_entries || g_pak_hdr.entry_count == 0) return -1;
    uint64_t h = fnv1a_64(norm, len);

    int32_t lo = 0;
    int32_t hi = (int32_t)g_pak_hdr.entry_count - 1;
    int32_t first_match = -1;
    while (lo <= hi) {
        int32_t mid = lo + ((hi - lo) >> 1);
        uint64_t mh = g_entries[mid].path_hash;
        if (mh == h) {
            first_match = mid;
            hi = mid - 1;
        } else if (mh < h) {
            lo = mid + 1;
        } else {
            hi = mid - 1;
        }
    }
    if (first_match < 0) return -1;

    uint32_t table_end = (uint32_t)(sizeof(MidpPakHeader) +
                                    g_pak_hdr.entry_count * sizeof(MidpPakEntry));
    for (uint32_t i = (uint32_t)first_match; i < g_pak_hdr.entry_count; i++) {
        if (g_entries[i].path_hash != h) break;
        if (g_entries[i].path_len != (uint16_t)len) continue;
        if (g_entries[i].path_offset < table_end) continue;
        uint32_t rel = g_entries[i].path_offset - table_end;
        if (rel + len <= g_pak_hdr.string_pool_size &&
            memcmp(g_string_pool + rel, norm, len) == 0) {
            return (int32_t)i;
        }
    }
    return -1;
}

bool midp_pak_init(const char *pak_path, const char *fallback_res_dir) {
    midp_pak_shutdown();
    if (fallback_res_dir && fallback_res_dir[0] != '\0') {
        snprintf(g_res_dir, sizeof(g_res_dir), "%s", fallback_res_dir);
        g_has_res_dir = true;
    }

    if (!pak_path) return g_has_res_dir;
    FILE *f = fopen(pak_path, "rb");
    if (!f) return g_has_res_dir;

    if (fread(&g_pak_hdr, sizeof(g_pak_hdr), 1, f) != 1 ||
        g_pak_hdr.magic != MIDP_PAK_MAGIC ||
        g_pak_hdr.version != 1u) {
        fclose(f);
        MIDP_LOG_ONCE("PAK", "Invalid data.pak header");
        return false;
    }

    if (g_pak_hdr.entry_count > 0) {
        g_entries = (MidpPakEntry *)malloc((size_t)g_pak_hdr.entry_count * sizeof(MidpPakEntry));
        g_string_pool = (char *)malloc((size_t)g_pak_hdr.string_pool_size + 1u);
        if (!g_entries || !g_string_pool) {
            fclose(f);
            midp_pak_shutdown();
            return false;
        }
        if (fread(g_entries, sizeof(MidpPakEntry), g_pak_hdr.entry_count, f) != g_pak_hdr.entry_count ||
            fread(g_string_pool, 1, g_pak_hdr.string_pool_size, f) != g_pak_hdr.string_pool_size) {
            fclose(f);
            midp_pak_shutdown();
            return false;
        }
        g_string_pool[g_pak_hdr.string_pool_size] = '\0';
    }
    g_pak_file = f;
    return true;
}

void midp_pak_shutdown(void) {
    if (g_pak_file) {
        fclose(g_pak_file);
        g_pak_file = NULL;
    }
    free(g_entries);
    free(g_string_pool);
    g_entries = NULL;
    g_string_pool = NULL;
    memset(&g_pak_hdr, 0, sizeof(g_pak_hdr));
    g_has_res_dir = false;
}

bool midp_pak_exists(const char *resource_path) {
    char norm[512];
    size_t len = normalize_path(resource_path, norm, sizeof(norm));
    if (len == 0) return false;
    if (pak_find_entry(norm, len) >= 0) return true;
    if (g_has_res_dir) {
        char full[1024];
        snprintf(full, sizeof(full), "%s/%s", g_res_dir, norm);
        FILE *f = fopen(full, "rb");
        if (f) { fclose(f); return true; }
    }
    return false;
}

uint8_t *midp_pak_read_alloc(const char *resource_path, uint32_t *out_size) {
    if (out_size) *out_size = 0;
    char norm[512];
    size_t len = normalize_path(resource_path, norm, sizeof(norm));
    if (len == 0) return NULL;

    int32_t idx = pak_find_entry(norm, len);
    if (idx >= 0) {
        const MidpPakEntry *e = &g_entries[idx];
        uint8_t *buf = (uint8_t *)malloc(e->data_size > 0 ? e->data_size : 1u);
        if (!buf) return NULL;
        if (e->data_size > 0) {
            if (fseek(g_pak_file, (long)e->data_offset, SEEK_SET) != 0 ||
                fread(buf, 1, e->data_size, g_pak_file) != e->data_size) {
                free(buf);
                return NULL;
            }
        }
        if (out_size) *out_size = e->data_size;
        return buf;
    }

    if (g_has_res_dir) {
        char full[1024];
        snprintf(full, sizeof(full), "%s/%s", g_res_dir, norm);
        FILE *f = fopen(full, "rb");
        if (f) {
            fseek(f, 0, SEEK_END);
            long sz = ftell(f);
            fseek(f, 0, SEEK_SET);
            if (sz >= 0) {
                uint8_t *buf = (uint8_t *)malloc(sz > 0 ? (size_t)sz : 1u);
                if (buf && (sz == 0 || fread(buf, 1, (size_t)sz, f) == (size_t)sz)) {
                    fclose(f);
                    if (out_size) *out_size = (uint32_t)sz;
                    return buf;
                }
                free(buf);
            }
            fclose(f);
        }
    }
    return NULL;
}

void midp_pak_free(uint8_t *buffer) {
    free(buffer);
}
