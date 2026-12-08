# jar2pocketgo

[English](README.md) | **Русский**

AOT-компилятор (Ahead-of-Time), который переводит J2ME-игры (`.jar` / `.jad`) в автономные нативные ARMv5TE ELF-бинарники для портативных консолей на базе **Allwinner F1C100s** под управлением **MiyooCFW 2.0.0-beta** (32 МБ RAM, экран 320×240 RGB565, без FPU и GPU), а также в обычные `.exe` под Windows x86_64 (`--target host`) для быстрой отладки.

## Поддерживаемые устройства

Любые консоли на платформе **Allwinner F1C100s / ARM926EJ-S** с прошивкой **MiyooCFW 2.0.0-beta** (или совместимым окружением MiyooCFW 1.3.3+ / uClibc + SDL 1.2):
- **BittBoy PocketGo v1** (проверено на реальном железе, MiyooCFW 2.0.0-beta)
- **BittBoy v3 / v3.5**
- **PowKiddy Q90 / V90 / Q20 mini**

## Как это работает

Вместо тяжёлой JVM на 32 МБ оперативной памяти `jar2pocketgo` на этапе сборки переводит Java-байткод в C99 и линкует его с целочисленным C/C++ рантаймом:

```
  game.jar / .jad
        │
        ├──► JarSanitizer (патчер байткода на C#: заглушки онлайн/вендорных API, фиксы обфускации)
        ├──► PakBuilder   (упаковка ресурсов в индексный data.pak [PAK0])
        │
        ▼
  TeaVM 0.14.1 AOT (классы игры + MidpShims -> код на C99)
        │
        ├──► --target host  ──► zig cc (x86_64-windows) + Win32 GDI/DIB + WaveOut -> <game>.exe
        └──► --target miyoo ──► zig cc (Thumb-1 all.c + ARMv5TE -marm рантайм, arm926ej_s) + SDL 1.2 -> <game>.elf
```

### Возможности рантайма
- **Нативный AOT без JVM:** TeaVM переводит байткод в компактный 16-битный **Thumb-1** (`all.c`), который линкуется с 32-битным целочисленным рантаймом **ARMv5TE (`-marm`)** (возврат памяти `MADV_DONTNEED`, сборка пула `MidpImage` при полном GC и профилировщик `MIDP_PROFILE=1`).
- **Целочисленный софтверный 3D (`libmidp_3d.a`):** субпиксельный растеризатор `Q28.4`, трансформации в `Q16.16`, Z-буфер, перспективная коррекция на базе `CLZ`, вершинный кэш, DDA-рёбра, `WRAP_CLAMP` и 9 быстрых PoT-конвейеров.
- **3D и вендорные API:**
  - **JSR-184 (M3G):** `World`, `Mesh`, `SkinnedMesh`, `Sprite3D`, `VertexBuffer`, `TriangleStripArray`, бинарный `Loader` `.m3g` (с zlib), `Camera`, `Fog`, ключевая анимация.
  - **Mascot Capsule v3:** `.mbac` / `.mtra` (v2–v5) скелетный скиннинг, раздельный opaque/colorkey декодер 8-bit BMP, `renderFigure`, `drawCommandList`, `renderPrimitives` (`BLEND_HALF`/`ADD`/`SUB`, backface culling).
  - **2D и звук:** MIDP 1.0/2.0 (`Canvas`, `GameCanvas`, `Graphics`, LCDUI), Nokia UI (`FullCanvas`, `DirectGraphics`), сохранения `RecordStore` (`RMS0`), 8-голосый целочисленный MIDI-синтезатор + WAV + `playTone`.
- **Портретные игры `240×320`:** контраст-сохраняющий downscale 2×2 в режиме `FIT` и полноэкранный `ROT90` с автоповоротом крестовины.

---

## Проверенные игры

| Игра | Движок / API | Экран | PocketGo v1 | Примечания |
| :--- | :--- | :--- | :--- | :--- |
| **Galaxy on Fire 2** | M3G (Fishlabs ABYSS) | 320×240 | **65–69 FPS** | 6.7 МБ RSS, 0 swap |
| **Deep 3D: Submarine Odyssey** | M3G (Fishlabs ABYSS) | 320×240 | **59–70 FPS** | 6.0 МБ RSS |
| **Rally Master Pro 3D** | M3G (Fishlabs ABYSS) | 320×240 | **49–56 FPS** | 702 МГц, Q20 LUT + вершинный кэш |
| **S.T.A.L.K.E.R. Mobile HD** | M3G (мод ae-mods.ru) | 320×240 | **31–33 FPS** | 6.7 МБ RSS, 18–19 у костра |
| **MeCraft 2.2** | M3G | 320×240 | **25–33 FPS** | 1.27 МБ ELF, [раскладка](examples/mecraft-pocketgo/) |
| **Tomb Raider: Underworld** | M3G (`SkinnedMesh`) | 360×400 | **17–19 FPS** | 7.8 МБ RSS, скелетный скиннинг |
| **Racing Time 2** | M3G (порт с LG GD330) | 240×320 | **3.1–10.8 FPS** | 1.16 МБ ELF, плотный трафик/город |
| **Fly & Destroy 3D** | Mascot Capsule v3 | 320×240 | **21–22 FPS** | 5.9 МБ RSS, 0 swap |
| **Devil May Cry 3D** | Mascot Capsule v3 | 240×320 | **14.2 FPS** | 6.7 МБ RSS, скиннинг 123 костей |
| **FIFA 11** | MIDP 2.0 | 320×240 | **60 FPS** | 8.2 МБ RSS, полная скорость |
| **Miami Nights 2** | Gameloft 2D (E71) | 320×240 | **37–47 FPS** | 7.4 МБ RSS, пул IMG 607 КБ |
| **Driver: L.A. Undercover** | Gameloft 2.5D | 240×320 | **31–32 FPS** | 5.9 МБ RSS |
| **Asphalt 4 (S40)** | Gameloft BSprite 2D | 128×160 | **9.8 FPS** | 5.2 МБ RSS, 0 swap (лимит игры) |

> Все 13 игр замерены на реальном железе **BittBoy PocketGo v1** (`MiyooCFW 2.0.0-beta`, `696–720 МГц`); синтетический тест-сьют `01`–`07` проходит **7/7 PASS** для `--target host` и `--target miyoo`. Для *S.T.A.L.K.E.R. Mobile HD* показан фанатский HD-мод с `ae-mods.ru`, а не оригинальный релиз.

### Скриншоты

| S.T.A.L.K.E.R. Mobile HD (PocketGo v1) | Rally Master Pro 3D | Deep 3D |
| :---: | :---: | :---: |
| ![S.T.A.L.K.E.R. Mobile HD](docs/media/stalker_hd.png) | ![Rally Master Pro 3D](docs/media/rally_master_pro.png) | ![Deep 3D](docs/media/deep_3d.png) |

| Fly & Destroy 3D | Devil May Cry 3D | Asphalt 4 (2D) |
| :---: | :---: | :---: |
| ![Fly & Destroy 3D](docs/media/fly_and_destroy_3d.png) | ![Devil May Cry 3D](docs/media/devil_may_cry_3d.png) | ![Asphalt 4](docs/media/asphalt_4.png) |

| MeCraft (PocketGo v1) | Racing Time 2 |
| :---: | :---: |
| ![MeCraft на PocketGo v1](docs/media/mecraft.png) | ![Racing Time 2](docs/media/racing_time_2.png) |

---

## Быстрый старт (Windows / Linux / macOS)

Нужен **Python 3.8+**. Недостающие SDK (`.NET 9`, `Temurin JDK 21`, `Zig 0.13.0`, тулчейн `MiyooCFW`) подхватываются из системы (`PATH`, `/opt/miyoo`, `.sdk/`) или автоматически скачиваются в `.sdk/` при первом запуске:

- **GUI (`tkinter`, без `pip`):** `jar2pocketgo-gui.bat` (Windows) или `./jar2pocketgo-gui.sh` (Linux/macOS).
- **Сборка в один клик:** перетащите `.jar` на `jar2pocketgo.bat` или выполните:
```bash
# Windows:  .\jar2pocketgo.bat path\to\game.jar
# Linux/macOS:
./jar2pocketgo.sh path/to/game.jar
```
- **Проверка / установка SDK:**
```bash
python3 scripts/setup_sdk.py --check          # или: dotnet run --project src/Cli -- doctor
python3 scripts/setup_sdk.py                  # скачает недостающее в .sdk/ (для musl: --miyoo-libc musl)
```

Свои пути можно задать переменными `JAR2POCKETGO_JAVA_HOME` (`JAVA_HOME`), `JAR2POCKETGO_ZIG`, `JAR2POCKETGO_MIYOO_TOOLCHAIN`, `JAR2POCKETGO_SYSROOT`, `JAR2POCKETGO_GCC_LIB`, `JAR2POCKETGO_DYNAMIC_LINKER`.

> TeaVM `0.14.1` и патчи SPI (`CoroutineTransformation`, `TypeInferer`, `SimpleFileNameProvider` в `teavm-spi-fix.jar`) уже включены в `toolchains/teavm/`.

---

## Использование CLI

Запуск из корня репозитория:

```powershell
# 0. Проверка всех путей SDK
dotnet run --project src/Cli -- doctor

# 1. Инспекция .jar (класс запуска, разрешение экрана, API, quirks)
dotnet run --project src/Cli -- inspect path/to/game.jar

# 2. Сборка под Windows (отладка; только Windows)
dotnet run --project src/Cli -- build path/to/game.jar -o build/my_game_host --target host --debug-hud

# 3. Сборка под PocketGo v1 / MiyooCFW 2.0.0-beta (ARMv5TE ELF; Windows, Linux и macOS)
dotnet run --project src/Cli -- build path/to/game.jar -o build/my_game_miyoo --target miyoo

# 4. Прогон 7 встроенных тестовых мидлетов
dotnet run --project src/Cli -- test-suite --target host
dotnet run --project src/Cli -- test-suite --target miyoo
```

### Установка на консоль

Скопируйте сгенерированные папки `games/<slug>/` и `gmenu2x/sections/games/<slug>` в корень раздела `main` на SD-карте MiyooCFW. Сохранения (`RecordStore`) создаются рядом с бинарником в виде `rms_<name>.bin`.

### Управление и оверлей

| Комбинация / кнопка | Действие |
| :--- | :--- |
| **D-Pad / A / B / X / Y / L1 / R1 / START** | Раскладка J2ME из `game.cfg` (в режиме `ROT90` крестовина поворачивается автоматически) |
| **`SELECT + <кнопка>` (`sel_*` в `game.cfg`)** | Второе игровое действие по аккорду (например, [`examples/mecraft-pocketgo/`](examples/mecraft-pocketgo/)) |
| **Короткий `SELECT`** | Оверлей-меню (виртуальная клавиатура `0`–`9`, `*`, `#`, режим масштаба, Debug HUD, выход) |
| **`SELECT + L1` / `SELECT + R1`** | Переключение масштабирования: `FIT` → `CTR` → `ROT90` → `FULL` |
| **`SELECT + START`** | Быстрый выход в GMenu2X |

---

## Структура проекта

- [`src/Cli/`](src/Cli/) — сборщик на .NET 9 (`JarInspector`, `JarSanitizer`, `PakBuilder`, `BootstrapCodegen`, `BuildPipeline`, `doctor`)
- [`scripts/`](scripts/) — кроссплатформенные Python-скрипты без внешних зависимостей (`setup_sdk.py`, `build_game.py`, `jar2pocketgo_gui.py`) и лаунчеры `.bat`/`.sh` в корне
- [`src/MidpShims/`](src/MidpShims/) — Java-прослойка (`cldc/`, `midp/`, `vendor/`, `m3g/`, `mascotcapsule/`)
- [`src/Runtime/`](src/Runtime/) — нативный рантайм на C99/C++17 (`core/`, `gfx/`, `input/`, `storage/`, `audio/`, `platform/`, `m3g/`)
- [`toolchains/`](toolchains/) — `profiles.json`, `quirks.json`, комплект TeaVM `0.14.1`
- [`examples/`](examples/) — готовые примеры конфигураций игр (например, [`examples/mecraft-pocketgo/`](examples/mecraft-pocketgo/))
- [`tests/synthetic-midlets/`](tests/synthetic-midlets/) — 7 эталонных тест-MIDlet'ов (`01`–`07`)
- [`docs/`](docs/) — [`PAK0_FORMAT.ru.md`](docs/PAK0_FORMAT.ru.md), [`RUNTIME_API.ru.md`](docs/RUNTIME_API.ru.md), скриншоты

---

## Лицензия

Copyright © 2026 **Grisha Goncharenko**.  
Распространяется по лицензии **PolyForm Noncommercial License 1.0.0** — разрешено бесплатное личное, исследовательское и некоммерческое использование с обязательным указанием авторства. Полный текст: [`LICENSE`](LICENSE).

Сторонние компоненты в составе тулчейна:
- **TeaVM 0.14.1** — Apache License 2.0
- **stb_image.h** — Public Domain / MIT
