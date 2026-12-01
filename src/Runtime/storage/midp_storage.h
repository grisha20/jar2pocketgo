#ifndef MIDP_STORAGE_H
#define MIDP_STORAGE_H

#include <stdbool.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

#define MIDP_PAK_MAGIC 0x304B4150u /* "PAK0" LE */
#define MIDP_RMS_MAGIC 0x30534D52u /* "RMS0" LE */

typedef struct MidpPakHeader {
    uint32_t magic;
    uint32_t version;
    uint32_t entry_count;
    uint32_t string_pool_size;
} MidpPakHeader;

typedef struct MidpPakEntry {
    uint64_t path_hash;
    uint32_t data_offset;
    uint32_t data_size;
    uint32_t path_offset;
    uint16_t path_len;
    uint16_t flags;
} MidpPakEntry;

/* Resource archive (data.pak + res/ fallback) */
bool midp_pak_init(const char *pak_path, const char *fallback_res_dir);
void midp_pak_shutdown(void);
bool midp_pak_exists(const char *resource_path);

/* Allocates buffer via malloc(); caller releases with midp_pak_free() */
uint8_t *midp_pak_read_alloc(const char *resource_path, uint32_t *out_size);
void midp_pak_free(uint8_t *buffer);

/* Binary RecordStore (rms/<sanitized_name>.rms) */
bool midp_rms_init(const char *rms_dir);
void midp_rms_shutdown(void);

int32_t midp_rms_open(const char *name, bool create_if_missing);
void midp_rms_close(int32_t store_handle);
bool midp_rms_delete_store(const char *name);
int32_t midp_rms_list_stores(uint8_t *out_utf8, int32_t cap, int32_t *out_bytes);

int32_t midp_rms_get_num_records(int32_t store_handle);
int32_t midp_rms_get_next_record_id(int32_t store_handle);
int32_t midp_rms_get_size(int32_t store_handle, int32_t record_id);
int32_t midp_rms_get_record(int32_t store_handle, int32_t record_id,
                            uint8_t *out_buf, int32_t max_len);
int32_t midp_rms_add_record(int32_t store_handle, const uint8_t *data, int32_t len);
bool midp_rms_set_record(int32_t store_handle, int32_t record_id,
                         const uint8_t *data, int32_t len);
bool midp_rms_delete_record(int32_t store_handle, int32_t record_id);
int32_t midp_rms_list_ids(int32_t store_handle, int32_t *out_ids, int32_t max_ids);

#ifdef __cplusplus
}
#endif

#endif /* MIDP_STORAGE_H */
