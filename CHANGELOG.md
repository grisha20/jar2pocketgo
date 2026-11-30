# Changelog

## Unreleased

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
