# Binary Formats: `data.pak` (`PAK0`) and `RecordStore` (`RMS0`)

**English** | [Русский](PAK0_FORMAT.ru.md)

All multi-byte integers are stored in **Little-Endian** (native byte order for ARM926EJ-S and x86_64).

---

## 1. Resource Archive Format `data.pak` (`PAK0`)

### 1.1. Design Goals
- Zero runtime zlib decompression overhead (saves CPU cycles and RAM on Allwinner F1C100s).
- Case-sensitive path lookup (`a.png` ≠ `A.png`), independent of host (Windows NTFS) or SD card (FAT32) filesystem rules.
- Zero heap allocation on lookup: $O(\log N)$ binary search over a sorted entry table + direct `fseek`/`fread`.

### 1.2. File Layout

```text
+-----------------------------------+  offset = 0
| PakHeader (16 bytes)              |
+-----------------------------------+  offset = 16 (table_offset)
| PakEntry[entry_count]             |  (24 bytes * entry_count, sorted)
+-----------------------------------+
| String Pool (UTF-8 paths + '\0')  |
+-----------------------------------+  4-byte aligned
| Raw Resource Payloads             |  (each resource aligned to 4 bytes)
+-----------------------------------+
```

#### `PakHeader` (16 bytes)
| Offset | Type | Field | Description |
| :--- | :--- | :--- | :--- |
| `0x00` | `char[4]` | `magic` | `"PAK0"` (`0x304B4150` LE) |
| `0x04` | `uint32_t` | `version` | `1` |
| `0x08` | `uint32_t` | `entry_count` | Number of entries in the archive |
| `0x0C` | `uint32_t` | `string_pool_size` | String pool size in bytes (including alignment) |

#### `PakEntry` (24 bytes)
| Offset | Type | Field | Description |
| :--- | :--- | :--- | :--- |
| `0x00` | `uint64_t` | `path_hash` | FNV-1a 64-bit hash of the normalized path |
| `0x08` | `uint32_t` | `data_offset` | Payload offset from start of file (4-byte aligned) |
| `0x0C` | `uint32_t` | `data_size` | Exact resource size in bytes |
| `0x10` | `uint32_t` | `path_offset` | Path string offset from start of file |
| `0x14` | `uint16_t` | `path_len` | Path length in bytes (excluding `'\0'`) |
| `0x16` | `uint16_t` | `flags` | `0` (uncompressed raw resource) |

### 1.3. Path Normalization & FNV-1a 64-bit Hash
1. All `\` are replaced with `/`.
2. Leading `/` and `./` are stripped, `//` are collapsed, and `..` segments are resolved (for relative `Class.getResourceAsStream("sprite.png")` calls, the class package prefix is prepended in Java before native lookup).
3. Hashing is strictly case-sensitive:
   ```c
   uint64_t fnv1a_64(const char *s, size_t len) {
       uint64_t h = 0xCBF29CE484222325ULL;
       for (size_t i = 0; i < len; i++) {
           h ^= (uint8_t)s[i];
           h *= 0x100000001B3ULL;
       }
       return h;
   }
   ```
4. `PakEntry` is sorted at build time by `(path_hash, path_len, memcmp(path))`.
5. Lookup performs binary search on `path_hash`, followed by exact `path_len` and `memcmp` verification against `path_offset` (collision guard).

---

## 2. `RecordStore` Persistence Format (`RMS0`)

Each `RecordStore` is persisted to `rms/<sanitized_name>.rms`.

### 2.1. Name Sanitization
- Allowed characters: `A-Z`, `a-z`, `0-9`, `-`, `_`.
- All other bytes (including spaces, `/`, `:`, non-ASCII) are hex-encoded as `_XX` so filenames remain safe and unique on FAT32/Windows/Linux.

### 2.2. Binary Layout `RMS0`

```text
+-----------------------------------+
| RmsHeader (16 bytes)              |
+-----------------------------------+
| RmsRecordHeader + Payload[0]      |
| RmsRecordHeader + Payload[1]      |
| ...                               |
+-----------------------------------+
```

#### `RmsHeader` (16 bytes)
| Offset | Type | Field | Description |
| :--- | :--- | :--- | :--- |
| `0x00` | `char[4]` | `magic` | `"RMS0"` |
| `0x04` | `uint32_t` | `version` | `1` |
| `0x08` | `int32_t` | `next_record_id` | Next record ID (starting from `1`) |
| `0x0C` | `uint32_t` | `record_count` | Total number of record slots in the file |

#### `RmsRecordHeader` (12 bytes) + Payload
| Offset | Type | Field | Description |
| :--- | :--- | :--- | :--- |
| `0x00` | `int32_t` | `record_id` | Record ID (`>= 1`) |
| `0x04` | `uint8_t` | `status` | `1` = active, `0` = deleted |
| `0x05` | `uint8_t[3]` | `reserved` | Zeroes (`0`) |
| `0x08` | `uint32_t` | `data_size` | Payload size in bytes |
| `0x0C` | `uint8_t[]` | `payload` | Raw record bytes of length `data_size` |

### 2.3. Atomic SD Card Writes
When adding, updating, deleting a record, or closing a store:
1. Data is written to a temporary file `rms/<name>.rms.tmp`.
2. `fflush()` and `fsync()` (or `_commit()` on Windows) are executed.
3. The temporary file is closed and atomically renamed over `rms/<name>.rms`.
This protects save data against corruption if PocketGo loses power mid-write.
