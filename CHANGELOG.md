# Changelog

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
