# Changelog

## v0.2.19 — 2026-12-29

### M3G `Camera.getProjection(float[])`, Relative `.m3g` External Refs & Full `HttpConnection` API (GitHub Issue #8)
- **Implemented `Camera.getProjection(float[] params)` (`src/MidpShims/m3g/javax/microedition/m3g/Camera.java`):** stores active projection type (`PERSPECTIVE` / `PARALLEL` / `GENERIC`) and parameters (`fovy`, `aspectRatio`, `near`, `far`) for both `getProjection(float[])` and `getProjection(Transform)` — unblocking *JBenchmark 3D v3.1.0* and *JBenchmark HD v4.0.3*.
- **Completed MIDP 2.0 `HttpConnection` interface (`src/MidpShims/cldc/javax/microedition/io/HttpConnection.java`):** added remaining standard HTTP status constants and methods (including `getHeaderField(int)` and `getHeaderFieldKey(int)` required by *JBenchmark HD v4.0.3*).
- **Fixed relative external URI resolution in M3G `Loader` (`src/MidpShims/m3g/javax/microedition/m3g/Loader.java`):** `Loader.load(String)` now passes the parent directory of the `.m3g` file into `readExternalReference()`, so relative external textures inside subdirectories (e.g. `bilinear_image0.png`, `texturedcar2_image*.png` inside `/JBenchmarkHD/*.m3g`) load cleanly instead of falling back to 1×1 black placeholders.
- **Expanded synthetic regression tests (`tests/synthetic-midlets/05-test-forms-audio/TestFormsAudioMIDlet.java`, `06-test-m3g-3d/TestM3gMIDlet.java`):** covers `Camera.getProjection(float[])` and `HttpConnection.getHeaderField(int)` / `getHeaderFieldKey(int)` / `getResponseMessage()`.
- **Verified:** *JBenchmark 3D v3.1.0* and *JBenchmark HD v4.0.3* build for both `--target host` and `--target miyoo` (`jbenchmark3d.elf`, `jbenchmark_hd.elf`), render all M3G scenes (teapot, fill-rate, soldier corridor, rally car with external textures) cleanly through to the `Results` screen on host, and `test-suite` passes `7/7` on both `--target host` and `--target miyoo`.

## v0.2.18 — 2026-12-19

### Divide-by-Zero `ArithmeticException` Guard & Multiline `StringItem` Wrapping (GitHub Issue #7)
- **Guarded non-constant integer/long divisions inside `TEAVM_TRY` (`src/Cli/Pipeline/TeaVmCodeRewriter.cs`, `src/Cli/Pipeline/TeaVmPostProcessor.cs`, `src/MidpShims/cldc/jar2pocketgo/MidpRuntime.java`):** TeaVM 0.14.1 C99 emits raw `/` and `%` without divisor checks, trapping (`SIGFPE` / `0xC0000094`) instead of throwing `ArithmeticException` inside `try/catch`. Fast desktop builds hit `elapsed == 0 ms` on the first frame of *JBenchmark 2 v2.1.1* (`e.d()` / `b.paint()`). Added `FixTeaVmJavaDivSemantics()` (`TEAVM_DIV`/`TEAVM_REM`, leaving `float`/`double`, constant divisors, and code outside `try/catch` untouched), `TEAVM_CALL_SITE(...)` injection when a guarded division precedes the first call site in a `try` block, and an `ArithmeticException` keepalive (allocating `&jl_ArithmeticException_Cls` directly when TeaVM inlines the empty constructor).
- **Fixed `StringItem` newline/word-wrapping & control-char rendering (`src/MidpShims/midp/javax/microedition/lcdui/StringItem.java`, `src/Runtime/gfx/midp_font.c`):** `StringItem` now splits `\n` and wraps lines to item width in both `internalMeasureHeight()` and `internalPaint()` (trimming one trailing newline to avoid double blank rows), and `midp_font.c` skips control chars `< 0x20` instead of rendering `?`.
- **Added regression tests (`tests/synthetic-midlets/05-test-forms-audio/TestFormsAudioMIDlet.java`):** verifies runtime `int / 0` and `long / 0` throw catchable `ArithmeticException` inside `try/catch` and renders a multiline `StringItem`.
- **Verified:** *JBenchmark 1.1.1* and *JBenchmark 2.1.1* pass on `--target host` with clean `Results` / `Wellcome!` text wrapping and no crash on `Start`; `test-suite` passes `7/7` on both `--target host` and `--target miyoo`.

## v0.2.17 — 2026-12-18

### Nokia Sound OTT (`FORMAT_TONE`) Audio (GitHub Issue #6) & MIDP 2.0 `CustomItem` / `ContentConnection` (Issue #7)
- **Implemented Nokia Sound `FORMAT_TONE` (Smart Messaging 3.0 OTT) & frequency playback (`src/MidpShims/vendor/com/nokia/mid/sound/NokiaOttDecoder.java`, `Sound.java`, `src/Runtime/audio/midp_audio.c`):** added a pure-integer Nokia OTT bitstream → SMF Type 0 MIDI decoder (`NokiaOttDecoder.ottToMidi`) and `Sound(int freq, long duration)` tone synthesis (`freqToMidi`), wired `Sound.getState()` to real native player state (`cAudioGetState`), raised `MAX_PLAYERS` from `16` to `32` (for games allocating 21+ concurrent `Sound` slots like *Rayman 3*), and added env-gated `MIDP_LOG_AUDIO=1` tracing.
- **Added MIDP 2.0 `CustomItem`, `ItemCommandListener` & GCF `ContentConnection` (`src/MidpShims/midp/javax/microedition/lcdui/CustomItem.java`, `ItemCommandListener.java`, `Form.java`, `Item.java`, `src/MidpShims/cldc/javax/microedition/io/ContentConnection.java`, `HttpConnection.java`):** fixes TeaVM AOT translation failures in *JBenchmark 1.1.1* and *JBenchmark 2.1.1* (`CustomItem`, `ContentConnection`) and adds `Form` layout/paint/clip-restore/key/sizeChanged dispatch for `CustomItem`.
- **Expanded synthetic regression tests (`tests/synthetic-midlets/05-test-forms-audio/TestFormsAudioMIDlet.java`):** covers `CustomItem`, `ItemCommandListener`, `ContentConnection`, Nokia OTT `FORMAT_TONE`, and `Sound(int freq, long duration)`.
- **Verified live on PocketGo v1 (`696 MHz`):**
  - *Rayman 3* (`176×208`, Nokia UI/Sound): **`68–69 FPS`** (`present ~0.8 ms/f`, `3.7 MB RSS`) with splash music (`musicsplash`) and in-game/UI OTT SFX playing cleanly.
  - *Aladdin 2: The New Adventure* (`240×320`, `supplied by ismayeel`): confirmed smooth continuous movement on D-Pad hold (`keyRepeated`).
  - *JBenchmark 1.1.1* (`320×240`): completes full suite, score **`2505`** (`4.9 MB RSS`); *JBenchmark 2.1.1* (`320×240`): completes full suite, score **`1332`** (`5.0 MB RSS`).
  - Synthetic `test-suite` passes `7/7` on both `--target host` and `--target miyoo`.

## v0.2.16 — 2026-12-17

### C11 Invalid UCN String Fix (GitHub Issue #5) & `2 Fast 2 Furious` `208×208` (Issue #4)
- **Fixed Clang C11 UCN compilation failures in TeaVM `strings.c` (`src/Cli/Pipeline/TeaVmCodeRewriter.cs`, `src/Cli/Pipeline/TeaVmPostProcessor.cs`):** added `TeaVmCodeRewriter.FixTeaVmInvalidUcnStrings()` to detect `TEAVM_STRING(...)` literals containing ISO C11 §6.4.3-illegal universal character names (`\u0000`–`\u009F` excluding `$`/`@`/`` ` ``, or surrogates `U+D800`–`U+DFFF`) — e.g. obfuscated/binary data strings in *Ghouls N Ghosts* — decode all escape sequences into UTF-16 code units, and rewrite them to `TEAVM_STRING_FROM_CODES(len, hash, 0x...., ..., 0)`.
- **Added C1 control-character regression test (`tests/synthetic-midlets/01-test-gfx/TestGfxMIDlet.java`):** verifies compile-time UCN rewrite (`"\u0010\u008aQOH\u0083\u009f"`) and runtime `length()`/`charAt()` integrity across both `--target host` and `--target miyoo`.
- **Fixed right-edge clipping in *2 Fast 2 Furious* (`toolchains/quirks.json`):** updated `"2 Fast 2 Furious"` profile screen size from `176x208` to its native `208x208` (`iGameConstants.SCREEN_WIDTH = 208`, `SCREEN_HEIGHT = 208`).
- **Verified live on PocketGo v1 (`696 MHz`):** *Ghouls N Ghosts* (`240×320`) builds cleanly and plays Level 1 at **`99–100 FPS`** (`113–116 FPS` title, `present ~1.5–1.7 ms/f`, `5.6 MB RSS`); *2 Fast 2 Furious* (`208×208`) renders full unclipped menus/softkeys (`5.5 MB RSS`); synthetic `test-suite` passes `7/7` (`host` & `miyoo`).

## v0.2.15 — 2026-12-16

### Cooperative Busy-Wait Input Pump (GitHub Issue #4) & `MIDP_LOG_STDERR` (Issue #3)
- **Fixed busy-wait loop hangs on TeaVM cooperative fibers (`src/MidpShims/cldc/jar2pocketgo/MidpRuntime.java`, `src/MidpShims/midp/javax/microedition/lcdui/game/GameCanvas.java`, `src/Cli/Pipeline/JarSanitizer.cs`):** rewrites game bytecode calls to `System.currentTimeMillis()` into non-suspending `MidpRuntime.coopCurrentTimeMillis()` and polls `MidpRuntime.coopInputPoll()` / `serviceRepaintsNow()` cleanly without suspending TeaVM's fiber stack. Prevents pure `while (System.currentTimeMillis() - t < N)` spin loops (`GameScreen.run()` in *2 Fast 2 Furious*) from starving SDL input, repaints, and clean window/`SELECT+START` exit.
- **Added `MIDP_LOG_STDERR=1` / `MIDP_VERBOSE=1` terminal logging (`src/Runtime/core/midp_core.c`, `docs/RUNTIME_API.md`, `docs/RUNTIME_API.ru.md`):** keeps unbuffered `stderr` attached to the console on Linux/Miyoo while duplicating `midp_diag_log` output into `jar2pocketgo.log`, preserving terminal visibility of `[CRASH]` traces and `MIDP_PROFILE=1` output.
- **Added busy-wait spin regression test & `2Fast 2Furious` `176×208` profile (`tests/synthetic-midlets/02-test-input-threads/TestThreadsMIDlet.java`, `toolchains/quirks.json`):** verifies `keyPressed()` delivery inside a pure `System.currentTimeMillis()` busy-wait loop with zero `sleep()`/`yield()`.
- **Verified live on PocketGo v1 (`696 MHz`):** *2 Fast 2 Furious* (`176×208`) passes the language menu, main menu, and enters Miami street races at **`58–62 FPS`** (`present 0.37–0.62 ms/f`, `4.3 MB RSS`); synthetic `test-suite` passes `7/7` (`host` & `miyoo`).

## v0.2.14 — 2026-12-15

### `PlayerListener` Recursion Fix (GitHub Issue #3), CCW `ROT90` & Flicker-Free HUD
- **Fixed `SIGSEGV` stack overflow on level startup in *Gothic 3: The Beginning* (`src/MidpShims/midp/javax/microedition/media/Manager.java`):** added JSR-135 state guards in `NativePlayer.stop()` (`handle <= 0 || getState() != STARTED`), `start()` (`handle <= 0 || getState() == STARTED`), `deallocate()`, and `close()`, and dispatched `notifyListeners()` over a synchronized snapshot array outside the lock so re-entrant `player.stop()` calls inside `PlayerListener.playerUpdate()` no longer trigger infinite recursion.
- **Added re-entrant `PlayerListener` regression test (`tests/synthetic-midlets/05-test-forms-audio/TestFormsAudioMIDlet.java`):** verifies duplicate `start()`/`stop()` calls and re-entrant `p.stop()` inside `PlayerListener.STOPPED` fire each event strictly once.
- **Oriented `ROT90` bottom-toward-D-Pad (`src/Runtime/gfx/midp_present.c`, `src/Runtime/input/midp_input.c`):** flipped `MIDP_SCALE_ROTATE90` (both `blit_rot90_240x320_tiled` and generic fallback) to 90° CCW so the game bottom sits at the D-Pad (`x = 0`) and top at `A/B/X/Y` (`x = 319`), matching `apply_dpad_rotation()` 1:1.
- **Eliminated Debug HUD & `SELECT` overlay flicker under direct `/dev/fb0` (`src/Runtime/gfx/midp_present.c`):** stages HUD/overlay compositing in cached `g_hw_fb` (or only the top 10 HUD rows in 1:1 mode) before a single linear `memcpy` to `/dev/fb0`, avoiding scanout races and uncached DMA-RAM readbacks.
- **Verified live on PocketGo v1 (`696 MHz`):** *Gothic 3: The Beginning* (`240×320`) runs past intro dialogues into Level 1 at **`58–60 FPS`** (`present 0.36–0.51 ms/f`, `0.69–0.73 ms/f` in `ROT90`, `4.3 MB RSS`) with crisp non-flickering HUD/overlay and matching `ROT90` D-Pad navigation; `01`–`07` test suite passes `7/7` (`host` & `miyoo`).

## v0.2.13 — 2026-12-13

### Direct `mmap(/dev/fb0)` Presentation, 8×8-Tiled `ROT90` & VT Safety Reset
- **Direct `mmap(/dev/fb0)` output (`src/Runtime/platform/platform_miyoo.c`):** maps `/dev/fb0` (`320×240@16bpp`) directly after `SDL_SetVideoMode` and writes straight into the active framebuffer page without calling `SDL_Flip` or `FBIOPAN_DISPLAY`, keeping SDL 1.2 for input, VT, and audio. Automatically falls back to `SDL_Flip` on geometry mismatch or when `MIDP_NO_DIRECT_FB=1` is set.
- **8×8 cache-tiled `240×320 → 320×240` `ROT90` blitter (`src/Runtime/gfx/midp_present.c`):** added `blit_rot90_240x320_tiled` with `__builtin_prefetch` (`PLD`) and paired 32-bit writes, staging rotated tiles in cached RAM before a single linear `memcpy` into uncached `/dev/fb0` DMA-RAM to avoid write-buffer stalls on ARM926EJ-S.
- **Linux VT reset before `SDL_Init` (`src/Runtime/platform/platform_miyoo.c`):** added `miyoo_reset_vt()` (`VT_UNLOCKSWITCH`, `KD_TEXT`, `K_XLATE`) so an earlier abnormal process exit (`SIGABRT`/`SIGKILL`) never leaves `/dev/tty` locked for subsequent SDL games.
- **`Racing Time 2 M3G` profile (`toolchains/quirks.json`):** added `rt2.RT2Midlet` profile with `heapMb: 12` so dense 5.1 MB M3G resources load cleanly without TeaVM OOM.

### Real PocketGo v1 Verification (`696 MHz`, `MIDP_PROFILE=1`, all 15 games + `revival_2_ru`)
- **Present time cut by `28–49%` across the entire library:**
  - *S.T.A.L.K.E.R. Mobile HD* (`320×240` 3D Level 1): `present` `3.12 → 1.69 ms/f` (`-46%`), `19.0 → 19.5 FPS` avg.
  - *Tomb Raider: Underworld* (`ROT90` menu): `present` `12.64 → 8.42 ms/f` (`-4.22 ms/f`), `47.8 → 60.0 FPS` (`+25%`).
  - *Galaxy on Fire 2*: `present` `1.58 → 0.80 ms/f` (`-49%`), `57–74 FPS`; *Rally Master Pro 3D*: `1.45 → 0.98 ms/f` (`-32%`), `57–68 FPS`; *Deep 3D*: `1.36 → 0.98 ms/f` (`-28%`); *Fly & Destroy 3D*: `1.26 → 0.68 ms/f` (`-46%`); *FIFA 11*: `1.03 → 0.55 ms/f` (`-47%`, `60–70 FPS`); *Miami Nights 2*: `0.97 → 0.53 ms/f` (`-45%`, `44–47 FPS`); *Aladdin 2*: `2.02 → 1.23 ms/f` (`-39%`, `49 FPS`); *Revival 2*: `48–50 FPS`, `0.98 ms/f`.
- All 15 Tested Games + `revival_2_ru` verified crash-free with `[jar2pocketgo:FB] direct /dev/fb0 active`; `01`–`07` synthetic regression suite passes `7/7` on both `--target host` and `--target miyoo`.

## v0.2.12 — 2026-12-12

### GUI Progress Bar & Timer, Dynamic MiyooCFW `shared-musl`/`shared-uclibc` CI & `<endian.h>` Fix (GitHub Issue #1)
- **GUI live progress bar, build stages & elapsed timer (`scripts/jar2pocketgo_gui.py`, `src/Cli/Pipeline/BuildPipeline.cs`):** added a `ttk.Progressbar` and live `M:SS` elapsed timer below the action bar showing determinate `%`/MB progress during SDK downloads (`setup_sdk.py`), step-by-step `[1/6]`–`[6/6]` progress (including native runtime/codec sub-progress during cold builds) from `BuildPipeline`, and animated activity indicators for extraction and inspection.
- **Fixed `musl` sysroot `<endian.h>` & include order (`src/Cli/Pipeline/BuildPipeline.cs`):** ordered project include paths (`src/Runtime/`, `opencore-amr`) ahead of Miyoo sysroot `-I` dirs so sysroot headers never shadow project headers (e.g. `typedef.h`) while still overriding Zig's bundled `musl 1.2` headers on uClibc, and suppressed `-Wbitwise-op-parentheses` / `-Wshift-op-parentheses` for `musl` `<endian.h>` under `-Werror`.
- **Fixed canonical `/lib/ld-uClibc.so.1` dynamic linker (`PT_INTERP`) selection (`src/Cli/Config/ToolchainProfile.cs`, `scripts/setup_sdk.py`):** always prefer unversioned canonical `/lib/ld-uClibc.so.1` (or `.so.0` / `/lib/ld-musl-arm.so.1`) over ASCII-sorted versioned loaders (`ld-uClibc-1.0.28.so`), fixing `not found` launch failures when ELFs built against SDK 1.3.3 run on MiyooCFW 2.0 (`1.0.41`).
- **Dynamic MiyooCFW Docker SDK CI matrix (`.github/workflows/ci.yml`):** updated Linux CI to compile and link `test-suite --target miyoo` and verify ARM little-endian ELF headers and dynamic linkers against both `miyoocfw/toolchain-shared-uclibc:latest` (`ld-uClibc`) and `miyoocfw/toolchain-shared-musl:latest` (`ld-musl`).

## v0.2.11 — 2026-12-10

### GUI Output Path, Linux Host Compile, `/opt/miyoo` & `musl` SDK Auto-Detection, Linux CI (GitHub Issue #1)
- **Fixed GUI target output folder & completion message (`scripts/jar2pocketgo_gui.py`):** switching the `Target` dropdown between `miyoo` and `host` now updates the default `_miyoo`/`_host` suffix in `Output folder`, and host builds report running the generated binary directly instead of copying to an SD card.
- **Fixed Linux `--target host` compilation (`src/Cli/Pipeline/BuildPipeline.cs`):** added `-D_GNU_SOURCE=1` and `-D_REENTRANT` to non-Windows host C flags/link commands (`platform_host_linux.c`) and resolved `crt1.o`/`crti.o`/`crtn.o` across both `usr/lib` and `lib` sysroot layouts.
- **Fixed `/opt/miyoo` & `arm-miyoo-linux-musleabi` SDK detection (`scripts/setup_sdk.py`, `scripts/sdk_symlinks.py`, `src/Cli/Config/ToolchainProfile.cs`):** now probes `/opt/miyoo/usr` (and `<candidate>/usr`), recognizes `arm-miyoo-linux-musleabi`, prioritizes `ld-musl-arm*.so*` when choosing the dynamic linker, avoids flagging dynamic musl toolchains as broken uClibc symlinks, and exports resolved `JAR2POCKETGO_SYSROOT` / `JAR2POCKETGO_GCC_LIB` / `JAR2POCKETGO_DYNAMIC_LINKER` from Python wrappers.
- **Added Linux & MiyooCFW Docker SDK CI (`.github/workflows/ci.yml`):** automated `ubuntu-latest` CI running Python script checks, Linux `--target host` and `--target miyoo` test suites (`01`–`07`), and `miyoocfw/toolchain:latest` `/opt/miyoo` integration builds.

## v0.2.10 — 2026-12-09

### `ACC_SYNCHRONIZED` Monitor Lowering, AMR-NB SFX, MIDI Audio & `keyRepeated` Jump Controls (GitHub Issue #2)
- **Fixed `IllegalMonitorStateException` on `synchronized` methods (`toolchains/teavm/patches/SynchronizedMethodTransformer.java`, `SynchronizedMethodPlugin.java`, bundled in `teavm-spi-fix.jar`):** TeaVM 0.14.1's C backend omitted `MonitorEnter`/`MonitorExit` for methods marked with `ACC_SYNCHRONIZED`, causing `wait()`/`notify()` calls inside `synchronized` methods to throw `IllegalMonitorStateException`. Added a TeaVM C-backend plugin lowering `ACC_SYNCHRONIZED` into explicit `MonitorEnterInstruction` + return/catch-all `MonitorExitInstruction` blocks.
- **Added `audio/amr` (AMR-NB) decoding (`src/Runtime/third_party/opencore-amr/`, `midp_audio.c`, `Manager.java`, `BuildPipeline.cs`):** integrated the Apache-2.0 `opencore-amr` `0.1.6` AMR-NB decoder (`libmidp_amr.a`) to decode `#!AMR\n` SFX assets into `8000 Hz` PCM on player creation.
- **Fixed MIDI synthesizer loudness, harmonics & sustain (`src/Runtime/audio/midp_audio.c`):** increased polyphony (`8` → `12` voices), raised voice amplitude from `±2048` to `±6144` with a zero-DC triangle + 25%-duty pulse blend for PocketGo v1 speaker clarity, added smooth `vel == 0` release fade-out (`~25 ms`) instead of premature 30 ms hold decay (`~1.2 s` sustain), and tracked `0xC0` program changes.
- **Added `Canvas.keyRepeated(int)` & default `X` = Jump (`UP`) binding (`src/Runtime/input/midp_input.*`, `midp_core.c`, `midp_teavm_bridge.c`, `Canvas.java`, `Displayable.java`, `MidpRuntime.java`):** bound physical **`X`** to `MIDP_KEY_UP` (`-1`, Jump/Up) alongside D-Pad Up, implemented timed `keyRepeated` ticks (`180 ms` initial, `55 ms` interval) for directional keys, and preserved held `LEFT`/`RIGHT` horizontal movement across Jump press/release transitions so hold-and-jump forward controls work smoothly without stopping.
- **Verified on *Aladdin 2: The New Adventure* (`320×240`):** `e.c` emits full monitor enter/exit locks around all 15 `synchronized` sound methods, all 6 `.amr` game SFX and `Menu.mid` render cleanly, live PocketGo v1 runs without crashes or audio errors, and synthetic `test-suite` passes `7/7` (`host` & `miyoo`).

## v0.2.9 — 2026-12-09

### Windows 7-Zip 24.x Compatibility & Clean GUI Error Handling
- Fixed `7-Zip 24.07+` exit code `2` (`ERROR: Dangerous link path was ignored` on harmless Linux `/etc/fonts/conf.d/*` symlinks) during `toolchain.7z` extraction on Windows (`scripts/setup_sdk.py`).
- Added `CREATE_NO_WINDOW` to `7z.exe` / helper subprocesses (`scripts/setup_sdk.py`, `scripts/sdk_symlinks.py`) so no blank console window flashes during GUI SDK setup.
- Caught worker exceptions in `setup_sdk.py`, `build_game.py`, and `jar2pocketgo_gui.py` so failures print inside the GUI log pane instead of popping up PyInstaller's `Unhandled exception in script` dialog.

## v0.2.8 — 2026-12-09

### Out-of-the-Box Portable Release Bundles (No Python / `.NET 9 SDK` / `git` Required)
- **Self-contained portable archives (`jar2pocketgo-windows-x64.zip`, `jar2pocketgo-linux-x64.tar.gz`):** added `scripts/build_portable_release.py` and updated `.github/workflows/release-gui.yml` to publish ready-to-run portable folders containing the PyInstaller GUI, a self-contained single-file `bin/jar2pocketgo[.exe]`, `src/Runtime/`, `src/MidpShims/`, and `toolchains/` (TeaVM + configs).
- **Bundled CLI support (`scripts/setup_sdk.py`, `scripts/build_game.py`, `scripts/jar2pocketgo_gui.py`, `ToolchainProfile.cs`):** automatically detects `bin/jar2pocketgo[.exe]` (`Environment.ProcessPath` discovery), displays `CLI: BUNDLED` in the GUI, and skips downloading `.NET 9 SDK`.
- **Safe `repo_root()` resolution in frozen PyInstaller mode:** fixed standalone GUI fallback so running outside a repository never defaults `repo_root` or output directories into `Temp\_MEI*`, showing a clear missing-workspace diagnostic instead.

## v0.2.7 — 2026-12-09

### Windows SDK, `.bat` & GUI Fixes (GitHub Issue #1)
- **Windows `7z` symlink repair (`scripts/sdk_symlinks.py`, `scripts/setup_sdk.py`):** restores 0-byte, stub, or omitted ELF symlinks (`lib/libc.so.1`, `lib/ld-uClibc.so.1`, `usr/lib/libSDL.so`) via `7z l -slt` metadata and sibling ELF scanning (`--repair`, also auto-run on `ensure_sdk`) without requiring Admin or Developer Mode — fixing `ld.lld: undefined symbol: raise` link errors.
- **GUI logs no longer lost (`scripts/jar2pocketgo_gui.py`, `scripts/build_game.py`):** launching via `jar2pocketgo-gui.bat` (`pyw`/`pythonw`) now spawns worker scripts under console `python.exe` with `CREATE_NO_WINDOW`, preserving compiler/linker `stdout`/`stderr` inside the GUI log pane.
- **`.bat` Python 3 detection (`jar2pocketgo.bat`, `jar2pocketgo-gui.bat`):** fixed nested `cmd.exe` `%errorlevel%` bug and added multi-match probing across `py -3`, `where python`, `where python3`, and standard Windows Python folders while skipping `WindowsApps` Store aliases.
- **Static `musl` detection:** added clear diagnostics in `setup_sdk.py` and `ToolchainProfile.cs` warning when a `musl` sysroot lacks shared `.so` libraries (`MiyooCFW/toolchain v2.0.0`), guiding users to default `uclibc` or a dynamic buildroot sysroot.

### Linux `--target host` Support & Standalone PyInstaller GUI
- Added `src/Runtime/platform/platform_host_linux.c` loading `libSDL2-2.0.so.0` at runtime via `dlopen` (zero `-dev` headers needed to compile; `MIDP_HEADLESS=1` and `test-suite` run without SDL2) and enabled `--target host` on Linux `x86_64`/`aarch64` in CLI (`BuildPipeline.cs`, `Program.cs`) and GUI, plus `#if defined(__arm__)` guard in `src/Runtime/core/midp_core.c`.
- Added PyInstaller worker dispatch (`--worker-setup` / `--worker-build`), `scripts/build_gui_release.py`, and `.github/workflows/release-gui.yml` to automatically build and attach standalone `jar2pocketgo-gui-windows-x64.exe` and `jar2pocketgo-gui-linux-x64` binaries on release tags.
- Added env-gated `MIDP_PROFILE_3D` rasterizer micro-profiler (`src/Runtime/m3g/`).

## v0.2.6 — 2026-12-09

### Native C++ Skeletal Skinning & Division-Free 3D Pipeline
- Ported M3G `SkinnedMesh` (`midp_3d_m3g_skin`) and Mascot Capsule v3 `.mbac`/`.mtra` action evaluation & skeletal skinning (`midp_3d_mascot_eval_action`, `midp_3d_mascot_skin`) to native ARMv5TE C++ (`-marm`), eliminating per-bone software floats via integer `isqrt64`, register polynomial trig, and vertex deduplication.
- Removed remaining hot divisions in triangle setup and projection using `CLZ` + Newton-Raphson (`rcp_q30` / `mul_rcp_q30_sh_s64`), added zero-copy `SDL_LockSurface` direct framebuffer presentation (`midp_present.c`), SWAR 5-bit RGB565 alpha blending (`midp_blend_rgb565_a8`), 32-bit aligned `midp_fill_span_565`, and 1:1 `memcpy` scrolling `Background` fast path.

### Per-Mesh AABB Frustum Culling, Mipmaps & ARM9 I-Cache Split
- Added native 5-plane AABB frustum culling before vertex transform (`midp_3d_aabb_visible`, cached `VertexBuffer.getLocalBoundsQ16()`), lazy PoT mipmaps (`512→256→128→64`) with `0xF81F` 1-bit colorkey sentinel, `fast_path 10/11` (`ALPHA_ADD` and clamped `Sprite3D`), paired 32-bit early-Z checks, and `<=12×12` affine bypass.
- Split the 11 rasterizer `fast_path` loops out of an inlined `10.9 KB` function into 9 compact `__attribute__((noinline))` 4-register ABI `chunk_fp*` functions (`528–2012 B` each) sized for the ARM926EJ-S `16 KB` L1 I-Cache.

### Codebase Modularization & Deduplication (`<= 799` LOC per Source File)
- Split monolithic `midp_m3g.cpp` (`3125` LOC) into 6 modules (`midp_m3g_internal.h`, `midp_m3g_context.cpp`, `midp_m3g_chunks.cpp`, `midp_m3g_raster.cpp`, `midp_m3g_pipeline.cpp`, `midp_m3g_skinning.cpp`).
- Split `midp_gfx.c` into `midp_gfx.c` + `midp_present.c` with shared helpers in `midp_gfx.h`; split `BuildPipeline.cs` into `BuildPipeline.cs`, `TeaVmPostProcessor.cs`, and `TeaVmCodeRewriter.cs` (fixing stale `.o`/`.a` cleanup in `EnsureRuntimeLib`/`Ensure3DLib` and header rebuild tracking); split `JarSanitizer.cs` into `JvmClassReader.cs`, `JarStubSynthesizer.cs`, and `JarSanitizer.cs`; deduplicated `Figure.java`.

### Real PocketGo v1 Verification (`696 MHz`, `MIDP_PROFILE=1`)
- **S.T.A.L.K.E.R. Mobile HD** (`320×240`): `15.2–15.4 FPS` campfire (`3d=54.5–55.6 ms`, `-36%` draw calls / `-33%` tris), `18.8 FPS` camp turned left, `20.2–20.4 FPS` road, `25.4 FPS` open turn.
- **Tomb Raider: Underworld** (`360×400`): `21.7 FPS` Level 1 start (`3d=31.8–32.6 ms`), `15.5–17.1 FPS` corridor (`12 calls / 1519 tris`, down from `17 / 1784`).
- **Devil May Cry 3D** (`240×320`): `18–20 FPS` combat cap with native C++ skinning and vertex deduplication.
- Updated `README.md` / `README.ru.md` with a symmetric 3×3 screenshot gallery (`docs/media/tomb_raider_underworld.png`); synthetic `test-suite` passes `7/7` on both `--target host` and `--target miyoo`.

## v0.2.5 — 2026-12-08

### GC-Coupled Native Image Reclamation & TeaVM `fixHeap` Fix
- Added mark-and-sweep reclamation for native off-heap `MidpImage` surfaces coupled to TeaVM full GC (`midp_image.c`, `Image.java`, `Graphics.java`, `HookNativeImageGc` in `BuildPipeline.cs`), with adaptive thresholds (`2 MB` / `512` handles, `250 ms` cooldown), `System.gc()` retry on allocation failure, and array root retention (`Image.java`).
  - *Miami Nights 2* (`320×240` E71, PocketGo v1 `696 MHz`): native `IMG` pool dropped from `4289 KB (5627)` to **`607 KB (448)`** (`7.1×` less pixel memory), reducing `VmSwap` from `3.4 MB` to `0.19 MB` (`40.4 FPS`).
- Fixed TeaVM 0.14.1 C backend `teavm_gc_fixHeap()` heap corruption (`FixTeaVmGcFixHeapBug` in `BuildPipeline.cs`): missing bounds check against `currentChunkLimit` allowed `System.gc()` after exact-fit chunk allocations to overwrite the next live object's header with `{0, 0}` and `SIGSEGV` in `GC_markObjectData` (fixing *Asphalt 4* track-load crash).
- Verified all 13 listed J2ME games on real **BittBoy PocketGo v1** hardware (`696–720 MHz`, `MiyooCFW 2.0.0-beta`), plus `7/7 PASS` on `test-suite` (`host` & `miyoo`), and streamlined the `Tested Games` table in `README.md` and `README.ru.md`.

## v0.2.4 — 2026-12-08

### ARMv5TE Java Shift Semantics Fix
- Fixed TeaVM C backend shift emission on ARM9/ARMv5TE in `BuildPipeline.cs` (`FixTeaVmJavaShiftSemantics`): raw C `<<`/`>>` shifts with negative or `>= 32` counts saturate to `0` on ARM instead of masking `& 31`/`& 63` per JLS §15.19.
- Added C11 `_Generic` `TEAVM_SHL`/`TEAVM_SHR` helpers in generated `core.h` and rewrote non-constant/out-of-range shifts in `classes/*.c`, fixing `ArrayIndexOutOfBoundsException` freezes on PocketGo v1 (verified on *Miami Nights 2* `320×240` Nokia E71 `v1.0.8`: `37–47 FPS`, `~8 MB` RSS).

## v0.2.3 — 2026-12-07

### Cross-Platform SDK Auto-Setup, One-Click Build & `tkinter` GUI
- Replaced hardcoded SDK paths in `RepoPaths` (`ToolchainProfile.cs`) with automatic discovery across environment variables (`JAR2POCKETGO_*`, `JAVA_HOME`, `ZIG_EXE`, `MIYOO_TOOLCHAIN`), `.sdk/`, `/opt/miyoo`, and `PATH`, supporting both `uClibc` (`/lib/ld-uClibc.so.0`) and `musl` (`/lib/ld-musl-arm.so.1`) MiyooCFW toolchains and arbitrary GCC versions.
- Added `jar2pocketgo doctor` CLI command and upfront target validation (`ValidateForTarget`).
- Added stdlib-only Python tooling in `scripts/`:
  - `setup_sdk.py` — detects or downloads `.NET 9`, `Temurin JDK 21`, `Zig 0.13.0`, and the `MiyooCFW` toolchain into `.sdk/` (including automatic Windows symlink-stub repair for `ld.lld`).
  - `build_game.py` — one-click wrapper that ensures SDKs and builds a `.jar` for `--target miyoo` or `host`.
  - `jar2pocketgo_gui.py` — cross-platform `tkinter` desktop GUI with SDK status, JAR inspection, build options, and live log console.
- Added root launchers (`jar2pocketgo.bat`, `jar2pocketgo.sh`, `jar2pocketgo-gui.bat`, `jar2pocketgo-gui.sh`).

## v0.2.2 — 2026-12-01

### ARM9 / MiyooCFW Memory, Codegen & `MIDP_PROFILE=1`
- Switched TeaVM AOT C output (`all.c`) on `--target miyoo` to real 16-bit Thumb-1 (`-target thumb-linux-musleabi -mcpu=arm926ej_s -O2`) with EABI interworking against 32-bit `-marm` native 2D/3D libraries (`libmidp_sdl.a`, `libmidp_3d.a`), cutting executable `.text` by `40–58%` without slowing down Java code paths.
- Enabled TeaVM `-m` (`--minify`) and added `BuildPipeline` post-processing passes: `const` callsite/stack descriptors, `CompactCallSitesIfObfuscated()` (`teavm_sparse_callsites[]` + binary search `teavm_find_callsite`), `StripDeadCallSites()` in all functions without `TEAVM_TRY` (shrinking `RW_DATA` by up to `89%`), and `MADV_DONTNEED` inside `teavm_virtualUncommit` (`memory.c`, guarded by `teavm_mmap_fallback`).
- Added zero-overhead env-gated runtime + GC profiler (`MIDP_PROFILE=1` + `InstrumentTeaVmGcProfiler`), printing 2-second `[PROF]` breakdowns (`fps`, `3d` calls/tris, `drawrgb`, `present`/`blit`, `gc`, `other`) to `stderr` / `jar2pocketgo.log`.

### 2D Runtime & M3G Shim Optimizations
- Split `midp_draw_rgb` in `midp_gfx.c` into dedicated opaque and alpha loops with early skip (`a <= 3`) before `midp_argb_to_565()`, and added dirty-flag border clearing (`g_hw_fb_border_dirty`) in `midp_gfx_present()`.
- Added bit-exact integer `Transform.floatToQ16()` / `floatToQ32()` conversions (`Float.floatToRawIntBits`), cached `Camera.internalProjQ16()`, and integer `Q32 -> Q16` `VertexBuffer` position/UV flattening (eliminating software `__aeabi_fmul` overhead per vertex on ARM9).

### Obfuscated & Dynamic-Reflection MIDlet Compatibility
- Added `SimpleFileNameProvider.java` SPI patch (`toolchains/teavm/patches/SimpleFileNameProvider.java`, bundled in `teavm-spi-fix.jar`) escaping uppercase ASCII letters as `@u<lower>` so obfuscated classes differing only by case (`A.class` vs `a.class`) never overwrite each other on Windows NTFS.
- Added automatic dynamic reflection registry across `JarSanitizer` → `BootstrapCodegen` → `PakResources.registerClass()` / `forName()` / `newInstance()` so obfuscated/ported MIDlets using `Class.forName(lit).newInstance()` instantiate cleanly under TeaVM AOT.

### Real PocketGo v1 Verification
- **Racing Time 2** (`240×320`, `720 MHz`): ELF reduced `3200 → 1163 KB` (`-63.7%`), `.text` `2543 → 1070 KB`, `RW_DATA` `626 → 68 KB`, `VmSwap` `8964 → 3364 kB` (`0` swap faults in race); frame rate jumped from `6.7 → 10.8 FPS` peak and `0.1–0.4 → 3.1–4.7 FPS` in dense city & tunnel scenes ([`docs/media/racing_time_2.png`](docs/media/racing_time_2.png)).
- **MeCraft** (`320×240`, `720 MHz`): ELF reduced `2373 → 1270 KB` (`-46.5%`), `RW_DATA` `590 → 208 KB` (`-64.8%`), `VmPeak` `34.5 → 19.6 MB`; `30–33 FPS` spawn cap and `0` Thumb-1 slowdown confirmed via `[PROF]` ARM vs Thumb-1 benchmark (`18.8–19.3 ms/frame` Java time in both modes).

## v0.2.1 — 2026-12-01

### Subpixel M3G Rasterizer, `WRAP_CLAMP`, `SELECT`-Chords & MeCraft Example
- Upgraded `midp_m3g.cpp` rasterizer to **Q28.4 subpixel screen coordinates** (`sx_q4, sy_q4`), 64-bit `EdgeDDA::x/dx` (`Q47.16`), and a **watertight top-left pixel-center fill rule** (`ceil_pixel_center_q4`/`q16`, removing `inclusive_right`), eliminating voxel block seams and atlas tile-edge color bleed.
- Wired `Texture2D.WRAP_CLAMP` flags (`0x100`/`0x200` in `Graphics3D.java`, applied after lighting evaluation so `MODULATE` never clears wrap bits) and added `fast_path == 8` (PoT clamped opaque ZRW) and `fast_path == 9` (PoT clamped alpha ZRW with flat/Gouraud `MODULATE` support) in `midp_m3g.cpp`, fixing skybox wrap artifacts while preserving ARM9 frame times.
- Added `SELECT`-chord bindings (`sel_up`, `sel_down`, `sel_left`, `sel_right`, `sel_a`, `sel_b`, `sel_x`, `sel_y`) in `midp_input.h`/`.c` and `"keys"` quirk overrides in `ToolchainProfile.cs`/`BuildPipeline.cs`/`toolchains/quirks.json`, giving MeCraft full PocketGo v1 FPS controls (D-Pad walk/strafe, `X/B/Y/A` look, `L1/R1` mine/use, `START` jump, `SELECT+A` Main Menu confirm, `SELECT+B/X/Y/Left/Right/Up` actions).
- Added verified PocketGo v1 configuration example in [`examples/mecraft-pocketgo/`](examples/mecraft-pocketgo/) and refreshed [`docs/media/mecraft.png`](docs/media/mecraft.png) (`25–29 FPS` on live PocketGo v1 at `696 MHz`).

### TeaVM ARM32 Alignment, `TypeInferer` & Compiler Hygiene
- Fixed TeaVM 0.14.1 `TypeInferer` array element propagation (`toolchains/teavm/patches/TypeInferer.java`, bundled in `toolchains/teavm/teavm-spi-fix.jar`): after `CoroutineTransformation` restores locals via `Fiber.popObject()`, primitive `ArrayElementType` loads are respected directly instead of propagating degree `-1` into `VariableType.OBJECT_ARRAY`, allowing `-Wno-int-conversion` to be removed for both `host` and `miyoo`.
- Added permanent TeaVM 32-bit ARM alignment post-processing (`FixTeaVmArm32AlignmentBug` in `src/Cli/Pipeline/BuildPipeline.cs`): rewrote `TEAVM_ARRAY_DATA` (`core.h`, `reflection.c`) to use fixed byte offsets from the array header instead of aligning `(array + sizeof(TeaVM_Array))`, and aligned heap object/array allocation sizes to `8` bytes (`Allocator.c`, `GC.c`, `heaptrace.c`, class `.size`). This eliminates 4-byte element shifts in `long[]`/`double[]` across compacting GC on 32-bit ARM (fixing gameplay freeze / intermittent `SIGSEGV`) while keeping `GC.markArray` / `GC.updatePointersInArray` reference strides intact.

### M3G 1.1, Storage (`RecordStore`) & GCF Additions
- Added M3G `Background.setImage()`, `setImageMode()`, and `setCrop()` support wired to `Native3DBridge.drawBackground` / `midp_3d_draw_background`, `Image2D.set(x, y, width, height, byte[])` backed by `midp_c_img_set_m3g_bytes`, and a zero-intensity directional `Light` guard in `Graphics3D.addLight()`.
- Implemented `RecordStore.listRecordStores()` backed by `midp_c_rms_list_stores` (`midp_rms.c`) and persistent store enumeration in `rms/`.
- Added JSR-75 `javax.microedition.io.file.*` stubs and GCF socket/datagram interfaces (`SocketConnection`, `ServerSocketConnection`, `StreamConnectionNotifier`, `Datagram`, `DatagramConnection`).

### MeCraft Verification on Real PocketGo v1
- Added **MeCraft** profile in `toolchains/quirks.json` (`320×240`, `heapMb: 6`) and verified `MeCraft` (v2.2) end-to-end on both Windows `--target host` (world save/load persistence via `RecordStore.listRecordStores()`) and live **BittBoy PocketGo v1** hardware (`696 MHz`, **25–29 FPS**, `~18.5 MB` system RAM, `IMG ~4.5 MB`, `JVM 3.1–4.5 MB`, `docs/media/mecraft.png`).

## v0.2.0 — 2026-11-30

### TeaVM C Backend, M3G `SkinnedMesh` & Headless Tooling
- Fixed TeaVM 0.14.1 C backend `setjmp`/exception handling (`FixTeaVmVolatileSpillPtrBug` rewrites `volatile T*` to `T* volatile` so Clang `-O2` preserves spill pointers across `setjmp()`, plus `TEAVM_ZERO_JMP` initialization in `stack.h`).
- Added `-fwrapv -fno-strict-aliasing` to TeaVM `all.c` compilation flags (`host` & `miyoo`), matching JVM 32-bit two's-complement wrap semantics and fixing Clang `-O2` red-channel bit-23 truncation (`0x00FF0000 -> 0x007F0000`) in Gameloft's RGB blend helper (*Driver: L.A. Undercover*, *Asphalt 4*).
- Added `-ftrivial-auto-var-init=zero` to TeaVM `all.c` compilation flags (`host` & `miyoo`), eliminating uninitialized volatile spill reads across TeaVM `try/catch` (`NumberFormatException`) blocks such as station data loading in *Deep 3D*.
- Implemented M3G `SkinnedMesh` skeletal bone skinning in `Q16.16` fixed-point (`SkinnedMesh.java` + `Graphics3D.java`), general 4×4 `Transform.invert()`, full ancestor chain traversal in `Node.getTransformTo()`, and shortest-arc normalized quaternion interpolation for `SLERP`/`SQUAD` in `KeyframeSequence.java`.
- Added **Tomb Raider: Underworld** quirk profile (`360×400`, `heapMb: 6`) in `toolchains/quirks.json` and deterministic headless input/snapshot scripting (`MIDP_HEADLESS_KEYS`, `MIDP_HEADLESS_SNAP_PREFIX`, `MIDP_HEADLESS_SNAPS`) in `midp_core.c`.
- Verified **Tomb Raider: Underworld** (`32–37 FPS` on `host`, `tr_underworld.elf` built) and **Driver: L.A. Undercover** (`host` & `driver.elf`), and refreshed clean gameplay screenshots in `docs/media/` (`asphalt_4.png`, `deep_3d.png`, `devil_may_cry_3d.png`).

### M3G 1.1 & ARM9 Performance
- Implemented full M3G 1.1 scene graph & ray-picking support: `RayIntersection`, local-space Möller–Trumbore `Group.pick()` with cached per-mesh AABB culling, `Object3D/Group/World.find(int)`, `Mesh/Group.duplicate()`, `Light.getIntensity()`, and `Loader.load(String)` via `PakResources` with `ExternalReference` (`case 255`).
- Upgraded `Transformable` to unit quaternion orientation with direct matrix construction, `compositeDirty` caching, and identity-parent zero-copy traversal in `Graphics3D`.
- Fixed M3G `Material.isVertexColorTrackingEnabled()` handling (ignoring editor default vertex colors when disabled) and light intensity scaling in `Graphics3D`.
- Added lossless M3G rasterizer fast paths in `midp_m3g.cpp`: white-modulate bypass, `fast_path == 6` (PoT 8-bit alpha with Z-write), `fast_path == 7` (PoT `MODULATE` with flat-span & Gouraud paths), redundant Z-buffer double-clear elimination, and adaptive 60 Hz frame pacing in `MidpRuntime` (`16 - elapsed`).
- Added division-free Quake-style 16px/32px adaptive subspan perspective correction (`CLZ` + Newton-Raphson `1/W`, adaptive `w_near`, 24-bit near-plane clipping) and opaque `inclusive_right` seam sealing in `midp_m3g.cpp`.
- Verified **S.T.A.L.K.E.R. Mobile HD** (fan `ae-mods.ru` HD mod, not the original low-res release; `320×240`, `512×512 RGBA` textures) with perspective correction on real BittBoy PocketGo v1 (`720 MHz`, `~6.7 MB VmRSS`): **31–33 FPS average**, **18–19 FPS** in heavy scenes with houses and multiple characters around the campfire (`18–20 FPS` at `408 MHz`).

## v0.1.0 — Initial Public Release

### AOT Pipeline & Tooling
- .NET 9 CLI (`inspect`, `build`, `test-suite`) targeting `--target host` (Windows x86_64) and `--target miyoo` (ARM926EJ-S / MiyooCFW 2.0.0-beta & 1.3.3).
- `JarSanitizer` bytecode patching for obfuscated MIDlets (ProGuard `ifnull`/`ifnonnull` null-check patterns, stubbing stripped online/vendor classes).
- Bundled TeaVM `0.14.1` with `CoroutineTransformation` fix (`teavm-spi-fix.jar`) for irreducible loops.
- `PAK0` asset packer (`data.pak`) and `RMS0` persistent `RecordStore` storage.

### Native Runtime & 3D
- Fixed-point Q16.16 software 3D rasterizer (`libmidp_3d.a`) with Z-buffer, `CLZ`-based perspective approximation, vertex cache, DDA edge stepping, and PoT texture fast paths.
- JSR-184 (M3G) support including binary `.m3g` `Loader`, `SkinnedMesh`, `Sprite3D`, `Camera`, `Fog`, and keyframe animations.
- Mascot Capsule v3 support: `.mbac` (v2–v5) and `.mtra` (v2–v5) skeletal bone skinning, Z-strip quad triangulation, per-polygon material blend buckets (`HALF`, `ADD`, `SUB`), backface culling, and 8-bit BMP opaque/colorkey split.
- 2D scaling modes (`FIT`, `CTR`, `ROT90`, `FULL`) with contrast-preserving 2×2 RGB565 downscaling for portrait `240×320` games and in-game overlay (`SELECT+L1`).
- 8-voice integer MIDI synthesizer, PCM WAV, and `playTone` audio support.
