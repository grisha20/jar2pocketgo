# jar2pocketgo

**English** | [Русский](README.ru.md)

Ahead-of-time (AOT) compiler that converts J2ME MIDlet games (`.jar` / `.jad`) into standalone native ARMv5TE ELF binaries for **Allwinner F1C100s** handhelds running **MiyooCFW 2.0.0-beta** (32 MB RAM, 320×240 RGB565, no FPU, no GPU), as well as standalone Windows x86_64 executables (`--target host`) for debugging.

## Supported Hardware

Any handheld on the **Allwinner F1C100s / ARM926EJ-S** platform running **MiyooCFW 2.0.0-beta** (or compatible MiyooCFW 1.3.3+ / uClibc + SDL 1.2 environment):
- **BittBoy PocketGo v1** (tested on real hardware, MiyooCFW 2.0.0-beta)
- **BittBoy v3 / v3.5**
- **PowKiddy Q90 / V90 / Q20 mini**

## How It Works

Instead of running a JVM on 32 MB RAM, `jar2pocketgo` compiles Java bytecode ahead of time to C99 and links it against a fixed-point C/C++ runtime:

```
  game.jar / .jad
        │
        ├──► JarSanitizer (C# ASM/bytecode patcher: stubs missing online/vendor APIs, fixes obfuscator quirks)
        ├──► PakBuilder   (packs non-class assets into indexed data.pak [PAK0], strips unused files)
        │
        ▼
  TeaVM 0.14.1 AOT (merges game classes + MidpShims -> C99 sources)
        │
        ├──► --target host  ──► zig cc (x86_64-windows) + Win32 GDI/DIB + WaveOut -> <game>.exe
        └──► --target miyoo ──► zig cc (Thumb-1 all.c + ARMv5TE -marm runtime, arm926ej_s) + SDL 1.2 -> <game>.elf
```

### Runtime Highlights
- **No JVM overhead:** compiles TeaVM C99 (`all.c`) to compact 16-bit **Thumb-1** (`thumb-linux-musleabi`, with `-m`, `teavm_sparse_callsites[]`, stripped dead callsites, `MADV_DONTNEED` heap uncommit) linked via EABI interworking against 32-bit **ARMv5TE (`-marm`)** 2D/3D runtime libraries, plus zero-cost env-gated **`MIDP_PROFILE=1`** telemetry.
- **Fixed-point software 3D (`libmidp_3d.a`):** `Q28.4` subpixel rasterizer with `Q16.16` transforms, Z-buffer, `CLZ`-based perspective approximation, vertex cache, DDA edge stepping, `WRAP_CLAMP`, and 9 PoT texture fast paths.
- **3D & Vendor APIs:**
  - **JSR-184 (M3G):** `World`, `Mesh`, `SkinnedMesh`, `Sprite3D`, `VertexBuffer`, `TriangleStripArray`, binary `.m3g` `Loader` (with zlib decompression), `Camera`, `Fog`, keyframe animation.
  - **Mascot Capsule v3:** `.mbac` (v2–v5) parser, `.mtra` (v2–v5) `ActionTable` skeletal bone skinning, 8-bit BMP colorkey/opaque split, `renderFigure`, `drawCommandList`, `renderPrimitives` (`BLEND_HALF`, `BLEND_ADD`, `BLEND_SUB`, backface culling).
  - **2D & Vendor:** MIDP 1.0/2.0 (`Canvas`, `GameCanvas`, `Graphics`, LCDUI forms), Nokia UI (`FullCanvas`, `DirectGraphics`), `RecordStore` (`RMS0` binary persistence), 8-voice integer MIDI synthesizer + PCM WAV + `playTone`.
- **Portrait 240×320 support:** 2×2 contrast-preserving RGB565 downscale (`fit` mode) and 1:1 `ROT90` mode with automatic D-Pad rotation.

---

## Tested Games

| Game | Engine / API | Screen | Status | Notes |
| :--- | :--- | :--- | :--- | :--- |
| **S.T.A.L.K.E.R. Mobile HD** | Qplaze / M3G (JSR-184, fan HD mod) | 320×240 | **31–33 FPS avg on PocketGo v1** | Fan HD mod (`ae-mods.ru`, **not** the original low-res release; `512×512 RGBA` textures) with 16/32px perspective correction. Real hardware (`720 MHz`, `~6.7 MB VmRSS`): `31–33 FPS` avg, `18–19 FPS` in heavy campfire scenes with houses & NPCs (`18–20 FPS` at `408 MHz`) |
| **Rally Master Pro 3D** | Fishlabs ABYSS / M3G (JSR-184) | 320×240 | **49–56 FPS on PocketGo v1** | Measured on real hardware (`clock=702` in `gmenu2x` shortcut); `28–33 FPS` before Q20 LUT & vertex cache optimizations |
| **MeCraft** | MeCraft 2.2 / M3G (JSR-184) | 320×240 | **25–33 FPS on PocketGo v1** | Measured on real hardware (`696–720 MHz`, **`1270 KB` ELF `-46.5%`**, `-64.8% RW_DATA`, `~19.6 MB VmPeak`, `30–33 FPS` spawn cap / `25–29 FPS` heavy terrain, `0` Thumb-1 overhead); `Q28.4` subpixel rasterizer, `WRAP_CLAMP`, `SELECT`-chord FPS controls ([`examples/mecraft-pocketgo/`](examples/mecraft-pocketgo/)), `RecordStore.listRecordStores()` world save/load, M3G `Background` image/crop & `Image2D.set`, TeaVM `TypeInferer` & ARM32 8-byte heap alignment fixes |
| **Racing Time 2** | LG GD330 ARM binary → J2ME / M3G port | 240×320 | **10.8 FPS peak / 3.1–4.7 FPS dense city on PocketGo v1** | Measured on real hardware (`720 MHz`): Thumb-1 `all.c`, `-m`, `teavm_sparse_callsites[]`, stripped dead callsites, `MADV_DONTNEED`, and integer Q16/Q32 M3G paths cut ELF from **`3200 → 1163 KB` (`-63.7%`)** and `VmSwap` from **`8.9 → 3.3 MB`** with **`0` swap faults** during racing (up from `6.7 FPS` peak and `0.1–0.4 FPS` in dense city/tunnel); case-safe `SimpleFileNameProvider` & `Class.forName`/`newInstance` registry |
| **Galaxy on Fire 2** | Fishlabs ABYSS / M3G (115 `.m3g` scenes) | 320×240 | Verified on host (`103–111 FPS`), ELF built | Binary `.m3g` `Loader` + synthesized stubs for stripped online classes |
| **Deep 3D: Submarine Odyssey** | Fishlabs ABYSS / M3G (73 `.m3g` scenes) | 320×240 | Verified on host (`~111 FPS`), ELF built | Builds cleanly out of the box |
| **Fly & Destroy 3D** | Mascot Capsule v3 (25 `.mbac`, 5 `.mtra`) | 320×240 | Verified on host (`~32 FPS` game cap), ELF built | Full `.mbac` skeletal hierarchy & `MidpTimer` support |
| **Devil May Cry 3D** | Mascot Capsule v3 (26 `.mbac`, 16 `.mtra`) | 240×320 | Verified on host (`18.4 FPS` game cap), ELF built | 123-bone skeletal skinning, per-polygon material blend buckets, backface culling |
| **Tomb Raider: Underworld** | EA / Metaflow / M3G (JSR-184, `SkinnedMesh`) | 360×400 | Verified on host (`32–37 FPS`), ELF built | `Q16.16` `SkinnedMesh` skeletal bone skinning, shortest-arc `SLERP`, `quirks.json` profile (`360×400`, `6 MB` heap) |
| **Driver: L.A. Undercover** | Gameloft 2.5D scanlines / `fillTriangle` / Nokia UI | 240×320 | Verified on host (`16.1 FPS` game cap), ELF built | Fixed TeaVM `setjmp` volatile spill pointers (`stack.h` + post-pass) & `-fwrapv` red-channel RGB interpolation |
| **Asphalt 4 (2D S40)** | Gameloft BSprite (2D OutRun) | 128×160 | Verified on host, ELF built | Expanded native image pool (`MIDP_MAX_IMAGES = 8192`) & `-fwrapv` RGB blend fix (no cyan border) |
| **FIFA 11** | MIDP 2.0 / LCDUI | 320×240 | Verified on host (`~62–64 FPS`), ELF built | Custom keymap in `game.cfg` (`Y=48`, `R1=42`) |
| **Synthetic Test Suite (`01`–`07`)** | `gfx`, `input-threads`, `rms-pak`, `nokia-ui`, `forms-audio`, `m3g-3d`, `mascot-3d` | 240×320 | **7/7 PASS** (`host` & `miyoo`) | Regression suite covering 2D, threads/GC, `PAK0`/`RMS0`, M3G, Mascot Capsule |

### Screenshots

| S.T.A.L.K.E.R. Mobile HD (PocketGo v1) | Rally Master Pro 3D | Deep 3D |
| :---: | :---: | :---: |
| ![S.T.A.L.K.E.R. Mobile HD](docs/media/stalker_hd.png) | ![Rally Master Pro 3D](docs/media/rally_master_pro.png) | ![Deep 3D](docs/media/deep_3d.png) |

| Fly & Destroy 3D | Devil May Cry 3D | Asphalt 4 (2D) |
| :---: | :---: | :---: |
| ![Fly & Destroy 3D](docs/media/fly_and_destroy_3d.png) | ![Devil May Cry 3D](docs/media/devil_may_cry_3d.png) | ![Asphalt 4](docs/media/asphalt_4.png) |

| MeCraft (PocketGo v1) | Racing Time 2 |
| :---: | :---: |
| ![MeCraft on PocketGo v1](docs/media/mecraft.png) | ![Racing Time 2](docs/media/racing_time_2.png) |

---

## Quick Start (Windows / Linux / macOS)

Requires **Python 3.8+**. Missing SDKs (`.NET 9`, `Temurin JDK 21`, `Zig 0.13.0`, `MiyooCFW` toolchain) are auto-detected (`PATH`, `/opt/miyoo`, `.sdk/`) or downloaded into `.sdk/` on first run:

- **GUI (`tkinter`, stdlib only):** run `jar2pocketgo-gui.bat` (Windows) or `./jar2pocketgo-gui.sh` (Linux/macOS).
- **One-click CLI:** drag-and-drop a `.jar` onto `jar2pocketgo.bat`, or run:
```bash
# Windows:  .\jar2pocketgo.bat path\to\game.jar
# Linux/macOS:
./jar2pocketgo.sh path/to/game.jar
```
- **SDK check / pre-download:**
```bash
python3 scripts/setup_sdk.py --check          # or: dotnet run --project src/Cli -- doctor
python3 scripts/setup_sdk.py                  # downloads missing SDKs into .sdk/ (add --miyoo-libc musl for musl)
```

Custom SDK paths can be set via `JAR2POCKETGO_JAVA_HOME` (`JAVA_HOME`), `JAR2POCKETGO_ZIG`, `JAR2POCKETGO_MIYOO_TOOLCHAIN`, `JAR2POCKETGO_SYSROOT`, `JAR2POCKETGO_GCC_LIB`, and `JAR2POCKETGO_DYNAMIC_LINKER`.

> TeaVM `0.14.1` and the `CoroutineTransformation` / `TypeInferer` / `SimpleFileNameProvider` SPI patches (`teavm-spi-fix.jar`) are bundled in `toolchains/teavm/`.

---

## CLI Usage

Run from the repository root:

```powershell
# 0. Verify detected SDK paths
dotnet run --project src/Cli -- doctor

# 1. Inspect a .jar (detects MIDlet class, screen size, required APIs, quirks)
dotnet run --project src/Cli -- inspect path/to/game.jar

# 2. Build for Windows (testing & debugging; Windows only)
dotnet run --project src/Cli -- build path/to/game.jar -o build/my_game_host --target host --debug-hud

# 3. Build for PocketGo v1 / MiyooCFW 2.0.0-beta (ARMv5TE ELF; works on Windows, Linux & macOS)
dotnet run --project src/Cli -- build path/to/game.jar -o build/my_game_miyoo --target miyoo

# 4. Run the built-in 7-MIDlet regression suite
dotnet run --project src/Cli -- test-suite --target host
dotnet run --project src/Cli -- test-suite --target miyoo
```

### Installing on the Handheld

Copy the generated `games/<slug>/` and `gmenu2x/sections/games/<slug>` folders onto your MiyooCFW SD card (`main` partition root). Saves (`RecordStore`) are stored right next to the binary as `rms_<name>.bin`.

### Controls & In-Game Overlay

| Combo / Button | Action |
| :--- | :--- |
| **D-Pad / A / B / X / Y / L1 / R1 / START** | Mapped to J2ME keys via `game.cfg` (auto-rotated in `ROT90` mode) |
| **`SELECT + <button>` (`sel_*` in `game.cfg`)** | Custom chord action (for example, [`examples/mecraft-pocketgo/`](examples/mecraft-pocketgo/)) |
| **Short tap `SELECT`** | Open PocketGo J2ME Overlay Menu (virtual `0`–`9`, `*`, `#` Numpad, Scale mode, Debug HUD toggle, Exit) |
| **`SELECT + L1` / `SELECT + R1`** | Cycle screen scaling mode: `FIT` → `CTR` → `ROT90` → `FULL` |
| **`SELECT + START`** | Quick exit to GMenu2X |

---

## Repository Layout

- [`src/Cli/`](src/Cli/) — .NET 9 build orchestrator (`JarInspector`, `JarSanitizer`, `PakBuilder`, `BootstrapCodegen`, `BuildPipeline`, `doctor`)
- [`scripts/`](scripts/) — Cross-platform stdlib Python tooling (`setup_sdk.py`, `build_game.py`, `jar2pocketgo_gui.py`) plus root `.bat`/`.sh` launchers
- [`src/MidpShims/`](src/MidpShims/) — Java API shims (`cldc/`, `midp/`, `vendor/`, `m3g/`, `mascotcapsule/`)
- [`src/Runtime/`](src/Runtime/) — C99/C++17 native runtime (`core/`, `gfx/`, `input/`, `storage/`, `audio/`, `platform/`, `m3g/`)
- [`toolchains/`](toolchains/) — `profiles.json`, `quirks.json`, bundled TeaVM `0.14.1` JARs
- [`examples/`](examples/) — Game configuration examples (e.g. [`examples/mecraft-pocketgo/`](examples/mecraft-pocketgo/))
- [`tests/synthetic-midlets/`](tests/synthetic-midlets/) — 7 synthetic MIDlets (`01`–`07`) for automated verification
- [`docs/`](docs/) — [`PAK0_FORMAT.md`](docs/PAK0_FORMAT.md), [`RUNTIME_API.md`](docs/RUNTIME_API.md), screenshots

---

## License

Copyright © 2026 **Grisha Goncharenko**.  
Licensed under the **PolyForm Noncommercial License 1.0.0** — free for personal, research, and noncommercial use with attribution. See [`LICENSE`](LICENSE) for full terms.

Third-party components included or used by the toolchain:
- **TeaVM 0.14.1** — Apache License 2.0
- **stb_image.h** — Public Domain / MIT
