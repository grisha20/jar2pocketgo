#include "midp_storage.h"
#include "../core/midp_core.h"
#include "../platform/midp_platform.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#ifdef _WIN32
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include <direct.h>
#define midp_mkdir(p) _mkdir(p)
#else
#include <dirent.h>
#include <sys/stat.h>
#define midp_mkdir(p) mkdir((p), 0755)
#endif

#define MIDP_MAX_STORES 32

typedef struct RmsHeaderDisk {
    uint32_t magic;
    uint32_t version;
    int32_t next_record_id;
    uint32_t record_count;
} RmsHeaderDisk;

typedef struct RmsRecordHeaderDisk {
    int32_t record_id;
    uint8_t status;
    uint8_t reserved[3];
    uint32_t data_size;
} RmsRecordHeaderDisk;

typedef struct RmsRecordMem {
    int32_t id;
    bool active;
    uint32_t size;
    uint8_t *data;
} RmsRecordMem;

typedef struct RmsStore {
    bool in_use;
    int32_t open_count;
    char name[128];
    char file_path[512];
    int32_t next_record_id;
    uint32_t count;
    uint32_t capacity;
    RmsRecordMem *records;
} RmsStore;

static char g_rms_dir[384];
static RmsStore g_stores[MIDP_MAX_STORES];

static void sanitize_store_name(const char *name, char *out, size_t cap) {
    static const char hex[] = "0123456789ABCDEF";
    size_t w = 0;
    for (const unsigned char *p = (const unsigned char *)name; *p && w + 4 < cap; p++) {
        unsigned char c = *p;
        if ((c >= 'A' && c <= 'Z') || (c >= 'a' && c <= 'z') ||
            (c >= '0' && c <= '9') || c == '-' || c == '_') {
            out[w++] = (char)c;
        } else {
            out[w++] = '_';
            out[w++] = hex[(c >> 4) & 0x0Fu];
            out[w++] = hex[c & 0x0Fu];
        }
    }
    out[w] = '\0';
}

static bool save_store_atomic(const RmsStore *st) {
    char tmp_path[528];
    snprintf(tmp_path, sizeof(tmp_path), "%s.tmp", st->file_path);

    FILE *f = fopen(tmp_path, "wb");
    if (!f) return false;

    uint32_t active_count = 0;
    for (uint32_t i = 0; i < st->count; i++) {
        if (st->records[i].active) active_count++;
    }

    RmsHeaderDisk hdr;
    hdr.magic = MIDP_RMS_MAGIC;
    hdr.version = 1u;
    hdr.next_record_id = st->next_record_id;
    hdr.record_count = active_count;
    fwrite(&hdr, sizeof(hdr), 1, f);

    for (uint32_t i = 0; i < st->count; i++) {
        const RmsRecordMem *r = &st->records[i];
        if (!r->active) continue;
        RmsRecordHeaderDisk rh;
        memset(&rh, 0, sizeof(rh));
        rh.record_id = r->id;
        rh.status = 1u;
        rh.data_size = r->size;
        fwrite(&rh, sizeof(rh), 1, f);
        if (r->size > 0 && r->data) {
            fwrite(r->data, 1, r->size, f);
        }
    }

    fflush(f);
    midp_plat_fsync_fd(fileno(f));
    fclose(f);

#ifdef _WIN32
    remove(st->file_path);
#endif
    return rename(tmp_path, st->file_path) == 0;
}

static bool load_store_from_disk(RmsStore *st) {
    FILE *f = fopen(st->file_path, "rb");
    if (!f) return false;

    RmsHeaderDisk hdr;
    if (fread(&hdr, sizeof(hdr), 1, f) != 1 ||
        hdr.magic != MIDP_RMS_MAGIC || hdr.version != 1u) {
        fclose(f);
        return false;
    }

    st->next_record_id = (hdr.next_record_id > 0) ? hdr.next_record_id : 1;
    st->count = 0;
    st->capacity = hdr.record_count > 8u ? hdr.record_count : 8u;
    st->records = (RmsRecordMem *)calloc(st->capacity, sizeof(RmsRecordMem));
    if (!st->records) { fclose(f); return false; }

    for (uint32_t i = 0; i < hdr.record_count; i++) {
        RmsRecordHeaderDisk rh;
        if (fread(&rh, sizeof(rh), 1, f) != 1) break;
        uint8_t *buf = NULL;
        if (rh.data_size > 0) {
            buf = (uint8_t *)malloc(rh.data_size);
            if (!buf || fread(buf, 1, rh.data_size, f) != rh.data_size) {
                free(buf);
                break;
            }
        }
        if (rh.status == 1u) {
            RmsRecordMem *dst = &st->records[st->count++];
            dst->id = rh.record_id;
            dst->active = true;
            dst->size = rh.data_size;
            dst->data = buf;
            if (rh.record_id >= st->next_record_id) {
                st->next_record_id = rh.record_id + 1;
            }
        } else {
            free(buf);
        }
    }
    fclose(f);
    return true;
}

bool midp_rms_init(const char *rms_dir) {
    memset(g_stores, 0, sizeof(g_stores));
    snprintf(g_rms_dir, sizeof(g_rms_dir), "%s", (rms_dir && rms_dir[0]) ? rms_dir : "rms");
    midp_mkdir(g_rms_dir);
    return true;
}

void midp_rms_shutdown(void) {
    for (int32_t i = 0; i < MIDP_MAX_STORES; i++) {
        if (g_stores[i].in_use) {
            g_stores[i].open_count = 1;
            midp_rms_close(i + 1);
        }
    }
}

int32_t midp_rms_open(const char *name, bool create_if_missing) {
    if (!name || name[0] == '\0') return -1;

    for (int32_t i = 0; i < MIDP_MAX_STORES; i++) {
        if (g_stores[i].in_use && strcmp(g_stores[i].name, name) == 0) {
            g_stores[i].open_count++;
            return i + 1;
        }
    }

    int32_t slot = -1;
    for (int32_t i = 0; i < MIDP_MAX_STORES; i++) {
        if (!g_stores[i].in_use) { slot = i; break; }
    }
    if (slot < 0) return -1;

    RmsStore *st = &g_stores[slot];
    memset(st, 0, sizeof(*st));
    snprintf(st->name, sizeof(st->name), "%s", name);
    char san[192];
    sanitize_store_name(name, san, sizeof(san));
    snprintf(st->file_path, sizeof(st->file_path), "%s/%s.rms", g_rms_dir, san);

    if (!load_store_from_disk(st)) {
        if (!create_if_missing) return -1;
        st->next_record_id = 1;
        st->capacity = 8u;
        st->records = (RmsRecordMem *)calloc(st->capacity, sizeof(RmsRecordMem));
        if (!st->records) return -1;
        save_store_atomic(st);
    }
    st->in_use = true;
    st->open_count = 1;
    return slot + 1;
}

void midp_rms_close(int32_t store_handle) {
    int32_t idx = store_handle - 1;
    if (idx < 0 || idx >= MIDP_MAX_STORES || !g_stores[idx].in_use) return;
    RmsStore *st = &g_stores[idx];
    if (--st->open_count > 0) {
        save_store_atomic(st);
        return;
    }
    save_store_atomic(st);
    for (uint32_t i = 0; i < st->count; i++) free(st->records[i].data);
    free(st->records);
    memset(st, 0, sizeof(*st));
}

bool midp_rms_delete_store(const char *name) {
    if (!name) return false;
    for (int32_t i = 0; i < MIDP_MAX_STORES; i++) {
        if (g_stores[i].in_use && strcmp(g_stores[i].name, name) == 0) {
            g_stores[i].open_count = 1;
            midp_rms_close(i + 1);
        }
    }
    char san[192];
    char path[512];
    sanitize_store_name(name, san, sizeof(san));
    snprintf(path, sizeof(path), "%s/%s.rms", g_rms_dir, san);
    return remove(path) == 0;
}

static RmsRecordMem *find_rec(RmsStore *st, int32_t record_id) {
    for (uint32_t i = 0; i < st->count; i++) {
        if (st->records[i].active && st->records[i].id == record_id) {
            return &st->records[i];
        }
    }
    return NULL;
}

int32_t midp_rms_get_num_records(int32_t store_handle) {
    int32_t idx = store_handle - 1;
    if (idx < 0 || idx >= MIDP_MAX_STORES || !g_stores[idx].in_use) return -1;
    int32_t n = 0;
    for (uint32_t i = 0; i < g_stores[idx].count; i++) {
        if (g_stores[idx].records[i].active) n++;
    }
    return n;
}

int32_t midp_rms_get_next_record_id(int32_t store_handle) {
    int32_t idx = store_handle - 1;
    if (idx < 0 || idx >= MIDP_MAX_STORES || !g_stores[idx].in_use) return -1;
    return g_stores[idx].next_record_id;
}

int32_t midp_rms_get_size(int32_t store_handle, int32_t record_id) {
    int32_t idx = store_handle - 1;
    if (idx < 0 || idx >= MIDP_MAX_STORES || !g_stores[idx].in_use) return -1;
    RmsRecordMem *r = find_rec(&g_stores[idx], record_id);
    return r ? (int32_t)r->size : -1;
}

int32_t midp_rms_get_record(int32_t store_handle, int32_t record_id,
                            uint8_t *out_buf, int32_t max_len) {
    int32_t idx = store_handle - 1;
    if (idx < 0 || idx >= MIDP_MAX_STORES || !g_stores[idx].in_use) return -1;
    RmsRecordMem *r = find_rec(&g_stores[idx], record_id);
    if (!r) return -1;
    if (r->size > 0 && (!out_buf || max_len < (int32_t)r->size)) return -2;
    if (r->size > 0) memcpy(out_buf, r->data, r->size);
    return (int32_t)r->size;
}

int32_t midp_rms_add_record(int32_t store_handle, const uint8_t *data, int32_t len) {
    int32_t idx = store_handle - 1;
    if (idx < 0 || idx >= MIDP_MAX_STORES || !g_stores[idx].in_use || len < 0) return -1;
    RmsStore *st = &g_stores[idx];

    if (st->count >= st->capacity) {
        uint32_t new_cap = st->capacity * 2u;
        RmsRecordMem *nr = (RmsRecordMem *)realloc(st->records, new_cap * sizeof(RmsRecordMem));
        if (!nr) return -1;
        st->records = nr;
        st->capacity = new_cap;
    }

    uint8_t *copy = NULL;
    if (len > 0) {
        copy = (uint8_t *)malloc((size_t)len);
        if (!copy) return -1;
        if (data) memcpy(copy, data, (size_t)len);
        else memset(copy, 0, (size_t)len);
    }

    int32_t id = st->next_record_id++;
    RmsRecordMem *r = &st->records[st->count++];
    r->id = id;
    r->active = true;
    r->size = (uint32_t)len;
    r->data = copy;

    save_store_atomic(st);
    return id;
}

bool midp_rms_set_record(int32_t store_handle, int32_t record_id,
                         const uint8_t *data, int32_t len) {
    int32_t idx = store_handle - 1;
    if (idx < 0 || idx >= MIDP_MAX_STORES || !g_stores[idx].in_use || len < 0) return false;
    RmsStore *st = &g_stores[idx];
    RmsRecordMem *r = find_rec(st, record_id);
    if (!r) return false;

    uint8_t *copy = NULL;
    if (len > 0) {
        copy = (uint8_t *)malloc((size_t)len);
        if (!copy) return false;
        if (data) memcpy(copy, data, (size_t)len);
        else memset(copy, 0, (size_t)len);
    }
    free(r->data);
    r->data = copy;
    r->size = (uint32_t)len;
    save_store_atomic(st);
    return true;
}

bool midp_rms_delete_record(int32_t store_handle, int32_t record_id) {
    int32_t idx = store_handle - 1;
    if (idx < 0 || idx >= MIDP_MAX_STORES || !g_stores[idx].in_use) return false;
    RmsStore *st = &g_stores[idx];
    RmsRecordMem *r = find_rec(st, record_id);
    if (!r) return false;
    free(r->data);
    r->data = NULL;
    r->size = 0;
    r->active = false;
    save_store_atomic(st);
    return true;
}

int32_t midp_rms_list_ids(int32_t store_handle, int32_t *out_ids, int32_t max_ids) {
    int32_t idx = store_handle - 1;
    if (idx < 0 || idx >= MIDP_MAX_STORES || !g_stores[idx].in_use) return -1;
    int32_t n = 0;
    for (uint32_t i = 0; i < g_stores[idx].count; i++) {
        if (g_stores[idx].records[i].active) {
            if (out_ids && n < max_ids) out_ids[n] = g_stores[idx].records[i].id;
            n++;
        }
    }
    return n;
}

static int hex_nibble(char c) {
    if (c >= '0' && c <= '9') return c - '0';
    if (c >= 'A' && c <= 'F') return 10 + (c - 'A');
    return -1;
}

static void unsanitize_store_name(const char *file_stem, char *out, size_t cap) {
    size_t w = 0;
    for (size_t i = 0; file_stem[i] && w + 1 < cap; ) {
        if (file_stem[i] == '_' && file_stem[i + 1] && file_stem[i + 2]) {
            int hi = hex_nibble(file_stem[i + 1]);
            int lo = hex_nibble(file_stem[i + 2]);
            if (hi >= 0 && lo >= 0) {
                unsigned char ch = (unsigned char)((hi << 4) | lo);
                bool unencoded = ((ch >= 'A' && ch <= 'Z') || (ch >= 'a' && ch <= 'z') ||
                                  (ch >= '0' && ch <= '9') || ch == '-' || ch == '_');
                if (!unencoded && ch != 0) {
                    out[w++] = (char)ch;
                    i += 3;
                    continue;
                }
            }
        }
        out[w++] = file_stem[i++];
    }
    out[w] = '\0';
}

static void append_store_filename(const char *fname, uint8_t *out_utf8, int32_t cap,
                                  int32_t *count, int32_t *total_bytes) {
    size_t flen = strlen(fname);
    if (flen <= 4u || strcmp(fname + flen - 4u, ".rms") != 0) return;

    char stem[256];
    size_t stem_len = flen - 4u;
    if (stem_len >= sizeof(stem)) stem_len = sizeof(stem) - 1u;
    memcpy(stem, fname, stem_len);
    stem[stem_len] = '\0';

    char name[256];
    unsanitize_store_name(stem, name, sizeof(name));
    int32_t nlen = (int32_t)strlen(name) + 1;
    if (out_utf8 && *total_bytes + nlen <= cap) {
        memcpy(out_utf8 + *total_bytes, name, (size_t)nlen);
    }
    *total_bytes += nlen;
    (*count)++;
}

int32_t midp_rms_list_stores(uint8_t *out_utf8, int32_t cap, int32_t *out_bytes) {
    int32_t count = 0;
    int32_t total_bytes = 0;

#ifdef _WIN32
    char pattern[512];
    snprintf(pattern, sizeof(pattern), "%s/*.rms", g_rms_dir);
    WIN32_FIND_DATAA fd;
    HANDLE h = FindFirstFileA(pattern, &fd);
    if (h != INVALID_HANDLE_VALUE) {
        do {
            if (!(fd.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY)) {
                append_store_filename(fd.cFileName, out_utf8, cap, &count, &total_bytes);
            }
        } while (FindNextFileA(h, &fd));
        FindClose(h);
    }
#else
    DIR *d = opendir(g_rms_dir);
    if (d) {
        struct dirent *ent;
        while ((ent = readdir(d)) != NULL) {
            append_store_filename(ent->d_name, out_utf8, cap, &count, &total_bytes);
        }
        closedir(d);
    }
#endif

    if (out_bytes) *out_bytes = total_bytes;
    return count;
}
