# jar2pocketgo

**English** | [Русский](README.ru.md)

Ahead-of-time (AOT) compiler that converts J2ME MIDlet games (`.jar` / `.jad`) into standalone native ARMv5TE ELF binaries for **Allwinner F1C100s** handhelds running **MiyooCFW 2.0.0-beta** (32 MB RAM, 320×240 RGB565, no FPU, no GPU), as well as standalone desktop executables (`--target host` on Windows x86_64/arm64 and Linux x86_64/arm64) for debugging.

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
        ├──► --target host  ──► zig cc (Win32 GDI/WaveOut on Windows; dlopen SDL2 on Linux) -> <game>[.exe]
        └──► --target miyoo ──► zig cc (Thumb-1 all.c + ARMv5TE -marm runtime, arm926ej_s) + SDL 1.2 -> <game>.elf
```

### Runtime Highlights
- **Native AOT, no JVM:** TeaVM compiles game bytecode to compact 16-bit **Thumb-1** (`all.c`) linked with a 32-bit **ARMv5TE (`-marm`)** fixed-point runtime (`MADV_DONTNEED` heap uncommit, GC-coupled `MidpImage` reclamation, direct `mmap(/dev/fb0)` zero-copy display output with automatic `SDL_Flip` fallback via `MIDP_NO_DIRECT_FB=1`, Linux VT reset before `SDL_Init`, and env-gated `MIDP_PROFILE=1` telemetry).
- **Fixed-point software 3D (`libmidp_3d.a`):** `Q28.4` subpixel rasterizer, `Q16.16` transforms, Z-buffer, division-free `CLZ` + Newton–Raphson `rcp_q30` projection & `TriGrads`, model-space lighting (`M^T·L`), `4096`-entry vertex cache, DDA edge stepping, `WRAP_CLAMP`, and 9 PoT texture fast paths.
- **3D & Vendor APIs:**
  - **JSR-184 (M3G):** `World`, `Mesh`, `SkinnedMesh` (native ARMv5TE C++ skeletal skinning), `Sprite3D`, `VertexBuffer`, `TriangleStripArray`, binary `.m3g` `Loader` (zlib), `Camera`, `Fog`, keyframe animation.
  - **Mascot Capsule v3:** `.mbac` / `.mtra` (v2–v5) native C++ track eval & skeletal skinning, vertex deduplication (`g_vcache` + bucket cache), integer `AffineTrans` trig, 8-bit BMP colorkey/opaque split, `renderFigure`, `drawCommandList`, `renderPrimitives` (`BLEND_HALF`/`ADD`/`SUB`, backface culling).
  - **2D & Audio:** MIDP 1.0/2.0 (`Canvas`, `GameCanvas`, `Graphics`, LCDUI incl. `CustomItem`), Nokia UI (`FullCanvas`, `DirectGraphics`, `Sound` OTT `FORMAT_TONE`), `RecordStore` (`RMS0` saves), 12-voice integer MIDI synth + WAV + AMR-NB (`opencore-amr`) + `playTone`.
- **Portrait 240×320 games:** contrast-preserving 2×2 RGB565 downscale (`FIT`) and cache-tiled 8×8 `ROT90` (`PLD` prefetch + linear `/dev/fb0` stream) with automatic D-Pad rotation.

---

## Tested Games

| Game | Engine / API | Res | PocketGo v1 | Notes |
| :--- | :--- | :--- | :--- | :--- |
| **Galaxy on Fire 2** | M3G (Fishlabs ABYSS) | 320×240 | **57–74 FPS** | 6.7 MB RSS, `present 0.80 ms/f` (-49%) |
| **Deep 3D: Submarine Odyssey** | M3G (Fishlabs ABYSS) | 320×240 | **59–70 FPS** | 5.8 MB RSS, `present 0.98 ms/f` (-28%) |
| **Rally Master Pro 3D** | M3G (Fishlabs ABYSS) | 320×240 | **57–68 FPS** | 5.1 MB RSS, `present 0.98 ms/f` (-32%) |
| **S.T.A.L.K.E.R. Mobile HD** | M3G (ae-mods.ru HD mod) | 320×240 | **20–25 FPS** | 696 MHz; 19.2–19.7 Lv1, 15–19 campfire, 33–37 terrain; `present -46%` |
| **MeCraft 2.2** | M3G | 320×240 | **25–33 FPS** | 6.8 MB RSS, `present 0.76 ms/f`, [controls](examples/mecraft-pocketgo/) |
| **Tomb Raider: Underworld** | M3G (`SkinnedMesh`) | 360×400 | **16–22 FPS** | Corridor 16–18, start 21.7; `ROT90` menu 60 FPS (+25%) |
| **Racing Time 2** | M3G (LG GD330 port) | 240×320 | **3.1–10.8 FPS** | 8.5 MB RSS, dense city geometry (`heapMb=12`) |
| **Fly & Destroy 3D** | Mascot Capsule v3 | 320×240 | **21–22 FPS** | 36–50 FPS light scenes, 6.1 MB RSS, `present 0.68 ms/f` (-46%) |
| **Devil May Cry 3D** | Mascot Capsule v3 | 240×320 | **18–20 FPS** | Hits 20 FPS combat cap (25 FPS menu), 6.0 MB RSS |
| **FIFA 11** | MIDP 2.0 | 320×240 | **60–70 FPS** | 8.0 MB RSS, `present 0.55 ms/f` (-47%) |
| **Ghouls N Ghosts** | MIDP 2.0 (Capcom) | 240×320 | **99–100 FPS** | 5.6 MB RSS, `present 1.5–1.7 ms/f`, 113–116 FPS menu |
| **Rayman 3** | MIDP 1.0 / Nokia Sound OTT | 176×208 | **68–69 FPS** | 3.7 MB RSS, `present ~0.8 ms/f`, OTT splash music & SFX |
| **2 Fast 2 Furious** | MIDP 2.0 / Nokia UI | 208×208 | **58–62 FPS** | 4.3–5.5 MB RSS, `present 0.37–0.62 ms/f`, busy-wait loop |
| **Gothic 3: The Beginning** | MIDP 2.0 (HandyGames) | 240×320 | **58–60 FPS** | 4.3 MB RSS, `present 0.36–0.51 ms/f` (`0.7 ms/f` `ROT90`) |
| **Aladdin 2: The New Adventure** | MIDP 2.0 + AMR-NB + MIDI | 320×240 | **49 FPS** | 5.1 MB RSS, `present 1.23 ms/f` (-39%), full SFX/MIDI |
| **Revival 2** | MIDP 2.0 (Herocraft 4X) | 320×240 | **48–50 FPS** | 5.1 MB RSS, `present 0.98 ms/f` |
| **Miami Nights 2** | Gameloft 2D (E71) | 320×240 | **44–47 FPS** | 6.0 MB RSS, `present 0.53 ms/f` (-45%) |
| **Driver: L.A. Undercover** | Gameloft 2.5D | 240×320 | **25–32 FPS** | 4.0–5.9 MB RSS, `present 1.74 ms/f` |
| **Asphalt 4 (S40)** | Gameloft BSprite 2D | 128×160 | **9.8 FPS** | 4.5 MB RSS, `present 1.63 ms/f` (game cap) |

> All 19 games (plus JBenchmark 1.1.1 = **2505** & 2.1.1 = **1332**) verified on real **BittBoy PocketGo v1** hardware (`MiyooCFW 2.0.0-beta`, `696–720 MHz`, direct `/dev/fb0`); `01`–`07` synthetic regression suite passes **7/7** on both `--target host` and `--target miyoo`. Note: *S.T.A.L.K.E.R. Mobile HD* above is the fan-made `ae-mods.ru` HD mod, not the original low-res release.

### Screenshots

<table align="center">
  <tr>
    <td align="center" width="33%">
      <img src="docs/media/stalker_hd.png" width="260" alt="S.T.A.L.K.E.R. Mobile HD" /><br />
      <b>S.T.A.L.K.E.R. Mobile HD</b><br />
      <sub>M3G (ae-mods HD) · 20–25 FPS (15–19 campfire)</sub>
    </td>
    <td align="center" width="33%">
      <img src="docs/media/tomb_raider_underworld.png" width="260" alt="Tomb Raider: Underworld" /><br />
      <b>Tomb Raider: Underworld</b><br />
      <sub>M3G (SkinnedMesh) · 16–22 FPS</sub>
    </td>
    <td align="center" width="33%">
      <img src="docs/media/mecraft.png" width="260" alt="MeCraft 2.2" /><br />
      <b>MeCraft 2.2</b><br />
      <sub>M3G (320×240) · 25–33 FPS</sub>
    </td>
  </tr>
  <tr>
    <td align="center" width="33%">
      <img src="docs/media/rally_master_pro.png" width="260" alt="Rally Master Pro 3D" /><br />
      <b>Rally Master Pro 3D</b><br />
      <sub>M3G ABYSS · 57–68 FPS</sub>
    </td>
    <td align="center" width="33%">
      <img src="docs/media/deep_3d.png" width="260" alt="Deep 3D: Submarine Odyssey" /><br />
      <b>Deep 3D: Submarine Odyssey</b><br />
      <sub>M3G ABYSS · 59–70 FPS</sub>
    </td>
    <td align="center" width="33%">
      <img src="docs/media/racing_time_2.png" width="260" alt="Racing Time 2" /><br />
      <b>Racing Time 2</b><br />
      <sub>M3G (240×320) · 3.1–10.8 FPS</sub>
    </td>
  </tr>
  <tr>
    <td align="center" width="33%">
      <img src="docs/media/devil_may_cry_3d.png" width="260" alt="Devil May Cry 3D" /><br />
      <b>Devil May Cry 3D</b><br />
      <sub>Mascot Capsule v3 · 18–20 FPS</sub>
    </td>
    <td align="center" width="33%">
      <img src="docs/media/fly_and_destroy_3d.png" width="260" alt="Fly &amp; Destroy 3D" /><br />
      <b>Fly &amp; Destroy 3D</b><br />
      <sub>Mascot Capsule v3 · 21–22 FPS (36–50 light)</sub>
    </td>
    <td align="center" width="33%">
      <img src="docs/media/asphalt_4.png" width="260" alt="Asphalt 4 (S40)" /><br />
      <b>Asphalt 4 (S40)</b><br />
      <sub>Gameloft 2D · 9.8 FPS (game cap)</sub>
    </td>
  </tr>
</table>

---

## Quick Start (Windows / Linux / macOS)

- **Easiest (zero dependencies):** download `jar2pocketgo-windows-x64.zip` or `jar2pocketgo-linux-x64.tar.gz` from [GitHub Releases](https://github.com/grisha20/jar2pocketgo/releases), extract anywhere, and run `jar2pocketgo-gui` (`jar2pocketgo-gui.exe` on Windows) — no Python, `tkinter`, `git`, or `.NET 9 SDK` needed (clicks **Setup / Download SDK** for JDK, Zig, and Miyoo toolchain).
- **From source (requires Python 3.8+):** missing SDKs (`.NET 9`, `Temurin JDK 21`, `Zig 0.13.0`, `MiyooCFW` toolchain) are auto-detected (`PATH`, `/opt/miyoo`, `.sdk/`) or downloaded into `.sdk/` on first run:
  - **GUI (`tkinter`, stdlib only):** run `jar2pocketgo-gui.bat` (Windows) or `./jar2pocketgo-gui.sh` (Linux/macOS).
  - **One-click CLI:** drag-and-drop a `.jar` onto `jar2pocketgo.bat`, or run:
```bash
# Windows:  .\jar2pocketgo.bat path\to\game.jar
# Linux/macOS:
./jar2pocketgo.sh path/to/game.jar
```
- **SDK check / pre-download / Windows symlink repair:**
```bash
python3 scripts/setup_sdk.py --check          # or: dotnet run --project src/Cli -- doctor
python3 scripts/setup_sdk.py                  # downloads missing SDKs into .sdk/ (default: uclibc; MiyooCFW v2.0.0 musl archive is static-only)
python3 scripts/setup_sdk.py --repair         # Windows: repairs 0-byte/stub ELF symlinks without Admin/DevMode
```

Custom SDK paths can be set via `JAR2POCKETGO_JAVA_HOME` (`JAVA_HOME`), `JAR2POCKETGO_ZIG`, `JAR2POCKETGO_MIYOO_TOOLCHAIN`, `JAR2POCKETGO_SYSROOT`, `JAR2POCKETGO_GCC_LIB`, and `JAR2POCKETGO_DYNAMIC_LINKER`.

> TeaVM `0.14.1` and SPI patches (`SynchronizedMethodTransformer`, `CoroutineTransformation`, `TypeInferer`, `SimpleFileNameProvider` in `teavm-spi-fix.jar`) are bundled in `toolchains/teavm/`.

---

## CLI Usage

Run from the repository root:

```powershell
# 0. Verify detected SDK paths
dotnet run --project src/Cli -- doctor

# 1. Inspect a .jar (detects MIDlet class, screen size, required APIs, quirks)
dotnet run --project src/Cli -- inspect path/to/game.jar

# 2. Build for desktop host (testing & debugging on Windows or Linux; Linux GUI needs runtime libsdl2-2.0-0, headless needs none)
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
| **D-Pad / A / B / X / Y / L1 / R1 / START** | Mapped to J2ME keys via `game.cfg` (defaults: `A` = Fire, `X` = Up / Jump, `START`/`B` = Softkeys, `Y` = `9`, `L1`/`R1` = `*`/`#`; D-Pad auto-rotated in `ROT90` mode) |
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
