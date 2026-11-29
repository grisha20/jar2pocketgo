# Changelog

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
