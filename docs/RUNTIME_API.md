# C/C++ Runtime API Architecture (`libmidp_sdl.a` & `libmidp_3d.a`)

**English** | [Русский](RUNTIME_API.ru.md)

The 2D runtime core is split into 6 **C99** modules (`-Wall -Wextra -Werror`) targeting ARM926EJ-S without FPU, while the 3D rasterizer lives in an optional static library `libmidp_3d.a` in **C++17** (`-fno-exceptions -fno-rtti`) linked only when a MIDlet uses M3G or Mascot Capsule v3.

---

## 1. Module Map

| Module | Header | Responsibility |
| :--- | :--- | :--- |
| **Core** | [`../src/Runtime/core/midp_core.h`](../src/Runtime/core/midp_core.h) | Init/shutdown (`midp_runtime_init`, `midp_runtime_tick`), `game.cfg`, `Q16.16` fixed-point helpers, `MIDP_LOG_ONCE`, `--debug-hud` stats, zero-cost `MIDP_PROFILE=1` profiler (`midp_prof_*`), TeaVM bridge [`midp_teavm_bridge.c`](../src/Runtime/core/midp_teavm_bridge.c) |
| **Graphics** | [`../src/Runtime/gfx/midp_gfx.h`](../src/Runtime/gfx/midp_gfx.h) | Virtual RGB565 framebuffer, `MidpImage` pool, `stb_image` decoder, `midp_c_img_set_m3g_bytes` (`Image2D.set`), split opaque/alpha `midp_draw_rgb` with early alpha skip, `drawRegion` (8 transforms), Nokia UI `DirectGraphics`, Cyrillic bitmap font (6×8/8×12/8×16), 4 scaling modes with dirty-flag border clear (`g_hw_fb_border_dirty`), `midp_gfx_dump_bmp` |
| **Input** | [`../src/Runtime/input/midp_input.h`](../src/Runtime/input/midp_input.h) | PocketGo/Host button mapping, `GameCanvas` masks, softkeys (`nokia`/`siemens`/`motorola`), `key_*` and `SELECT`-chord `sel_*` overrides from `game.cfg`, on-screen Numpad overlay (short tap `SELECT`) |
| **Storage** | [`../src/Runtime/storage/midp_storage.h`](../src/Runtime/storage/midp_storage.h) | Binary search & reads from `data.pak` (`PAK0`) with `res/` fallback, atomic `RecordStore` (`RMS0`) persistence & `midp_c_rms_list_stores` enumeration in `rms/` |
| **Audio** | [`../src/Runtime/audio/midp_audio.h`](../src/Runtime/audio/midp_audio.h) | `22050 Hz` Mono S16 mixer, `playTone`, PCM WAV, 8-voice integer MIDI synthesizer (`Q0.32` phase table), safe stubs for AMR/unsupported codecs |
| **Platform** | [`../src/Runtime/platform/midp_platform.h`](../src/Runtime/platform/midp_platform.h) | HAL over [`platform_miyoo.c`](../src/Runtime/platform/platform_miyoo.c) (`SDL 1.2.15`) and [`platform_host.c`](../src/Runtime/platform/platform_host.c) (`Win32 GDI/DIB` + `WaveOut` + headless) |
| **3D (M3G / Mascot)** | [`../src/Runtime/m3g/midp_m3g_imports.h`](../src/Runtime/m3g/midp_m3g_imports.h) | Optional `libmidp_3d.a` ([`src/Runtime/m3g/`](../src/Runtime/m3g/), `-O3 -fomit-frame-pointer`): Q16.16 transform with vertex cache, `Q28.4` subpixel screen coordinates & 64-bit `EdgeDDA` with watertight top-left pixel-center fill rule, `Texture2D.WRAP_CLAMP`, `midp_3d_draw_background` (`Background` image/mode/crop), 24-bit near-plane clipping (`w_near`) & `CLZ` + Newton-Raphson `1/w`, 16-bit Z-buffer, Quake-style 16/32px division-free perspective-correct subspans, Q20 reciprocal LUT, lazy PoT mipmaps & `0xF81F` colorkey, 11 PoT texture fast paths split for ARM9 I-Cache, `ADD`/`HALF`/`SUB` blend modes, native AABB frustum culling & bone skinning |

---

## 2. TeaVM `@Import` Conventions

1. **No JNI and no Java object handles passed to C:**
   - Java `Image` stores only an `int32_t handle` into the native `MidpImage` slot table.
   - Pixel arrays (`int[] argb` for `drawRGB`/`getRGB`/`drawPixels`) and 3D buffers (`pos_xyz_q16`, `uv_q16`, `colors_argb`, `norms_q14`, `indices_u16`, `4x4` `Q16.16` matrices) are passed zero-copy via `org.teavm.interop.Address`.
   - Strings (`drawString`, `PAK` paths, `RecordStore` names, logs) are passed as UTF-8 byte buffers `(Address ptr, int32_t len)`.
2. **TeaVM Coroutine Lifecycle (`BootstrapMain` → `MidpRuntime`):**
   - TeaVM's C backend uses cooperative stackless coroutines (`fiber.c`, patched to `nanosleep` on Linux) and a single-threaded compacting GC (`GC.c` patched in `BuildPipeline.FixTeaVmMonitorGcBug` for safe `Object$Monitor` relocation, `memory.c` using `MADV_DONTNEED` on heap uncommit, and `FixTeaVmArm32AlignmentBug` for 8-byte heap alignment and offset-relative `TEAVM_ARRAY_DATA` on 32-bit ARM).
   - For `--target miyoo`, TeaVM `-m` (`--minify`) output (`all.c`) is post-processed with `CompactCallSitesIfObfuscated()` (`teavm_sparse_callsites[]` + binary search `teavm_find_callsite`), `StripDeadCallSites()` in non-`TEAVM_TRY` functions, and compiled with `-target thumb-linux-musleabi -mcpu=arm926ej_s -O2` (EABI interworking against `-marm` native libraries `libmidp_sdl.a` and `libmidp_3d.a`), alongside `CoroutineTransformation`, `TypeInferer`, and case-safe `SimpleFileNameProvider` patches in `toolchains/teavm/teavm-spi-fix.jar`.
   - The main loop periodically calls `midp_c_tick()` and `midp_c_report_heap(...)` to poll input, render the overlay, and update `--debug-hud`.
3. **No `float` in hot C/C++ paths:**
   - 2D screen scaling, RGB565 blending, `drawRegion`, 3D triangle rasterization (`raster_triangle`), and audio synthesis are implemented strictly in integer/fixed-point arithmetic (`int32_t`, `int64_t`, `Q16.16`).

---

## 3. `game.cfg` Configuration & Headless Debugging

`game.cfg` in the game directory is read on every launch (`load_game_cfg` + `midp_input_load_cfg`) without rebuilding the `.elf` / `.exe`:

| Key | Values | Purpose |
| :--- | :--- | :--- |
| `width` / `height` | `64..640` | Virtual MIDlet resolution (e.g. `320` / `240` or `240` / `320`) |
| `scale` | `fit` \| `center` \| `rotate90` \| `stretch` | Scaling mode onto the 320×240 screen (also toggleable live via `SELECT+R1` or overlay) |
| `softkeys` | `nokia` \| `siemens` \| `motorola` | Left/right softkey codes (`-6/-7`, `-1/-4`, `-21/-22`) |
| `audio` / `midi` | `on` \| `off` (or `1`/`0`) | Enable/disable the audio mixer and MIDI synthesizer |
| `debug_hud` | `1` \| `0` | Show the yellow `FPS / IMG / JVM / T` status bar |
| `key_up`, `key_down`, `key_left`, `key_right`, `key_a`, `key_b`, `key_x`, `key_y`, `key_l1`, `key_r1`, `key_l2`, `key_r2`, `key_start` | Integer J2ME key code (`!= 0`, e.g. `-5` = `FIRE`, `-6` = `SOFT1`, `-7` = `SOFT2`, `48` = `'0'`, `42` = `'*'`, `35` = `'#'`) | Remap physical buttons. Note: `0` is ignored by the parser, so key `'0'` must be written as ASCII `48` |
| `sel_up`, `sel_down`, `sel_left`, `sel_right`, `sel_a`, `sel_b`, `sel_x`, `sel_y` | Integer J2ME key code (`!= 0`) | Secondary `SELECT + <button>` chord binding. `SELECT+START` (quit) and `SELECT+L1`/`R1` (scale mode) are reserved by the runtime |

### Environment Variables for Headless Testing (`--target host` & `--target miyoo`)

* `MIDP_HEADLESS=1` — run without creating a Win32 window (`host`) or SDL video/fbcon output (`miyoo`);
* `MIDP_HEADLESS_FRAMES=<N>` — exit with code `0` after `N` frames;
* `MIDP_HEADLESS_KEYS="<frame>:<BTN>[:<dur>],..."` — press `BTN` (`UP`, `DOWN`, `LEFT`, `RIGHT`, `A`, `B`, `X`, `Y`, `L1`, `R1`, `L2`, `R2`, `START`, `SELECT`) on `<frame>` for `<dur>` frames (default `4`);
* `MIDP_HEADLESS_SNAP_PREFIX=<prefix>` & `MIDP_HEADLESS_SNAPS="<f1>,<f2>,..."` — dump `<prefix>_<frame>.bmp` at specified frames;
* `MIDP_DUMP_BMP=<path.bmp>` — dump the final framebuffer to BMP before exit;
* `MIDP_LOG_STDERR=1` / `MIDP_VERBOSE=1` — keep `stderr` attached to the terminal (unbuffered, in addition to `jar2pocketgo.log`) on Linux/Miyoo instead of redirecting to `jar2pocketgo.log` alone;
* `MIDP_PROFILE=1` — enable zero-overhead-when-off 2-second `[PROF]` breakdown (`fps`, `3d` + draws/tris, `drawrgb`, `present`/`blit`, `gc` via `InstrumentTeaVmGcProfiler`, and `other`) logged to `stderr` / `jar2pocketgo.log`.
