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
- **Без JVM:** компиляция TeaVM C99 (`all.c`) в компактный 16-битный **Thumb-1** (`thumb-linux-musleabi` с `-m`, `teavm_sparse_callsites[]`, вырезанием мёртвых call-site и `MADV_DONTNEED`) и линковка по EABI с 32-битным **ARMv5TE (`-marm`)** рантаймом 2D/3D, плюс встроенный zero-cost профилировщик **`MIDP_PROFILE=1`**.
- **Софтверный 3D-растеризатор (`libmidp_3d.a`):** субпиксельные координаты `Q28.4`, трансформации в `Q16.16`, Z-буфер, аппроксимация `1/w` через `CLZ`, вершинный кэш, DDA-рёбра, `WRAP_CLAMP` и 9 быстрых PoT-конвейеров.
- **3D и вендорные API:**
  - **JSR-184 (M3G):** `World`, `Mesh`, `SkinnedMesh`, `Sprite3D`, `VertexBuffer`, `TriangleStripArray`, бинарный загрузчик `.m3g` (`Loader` с zlib), `Camera`, `Fog`, ключевая анимация.
  - **Mascot Capsule v3:** парсер `.mbac` (v2–v5), `.mtra` (v2–v5) `ActionTable` со скелетным скиннингом костей, раздельный opaque/colorkey декодер 8-bit BMP, `renderFigure`, `drawCommandList`, `renderPrimitives` (`BLEND_HALF`, `BLEND_ADD`, `BLEND_SUB`, backface culling).
  - **2D и остальное:** MIDP 1.0/2.0 (`Canvas`, `GameCanvas`, `Graphics`, LCDUI), Nokia UI (`FullCanvas`, `DirectGraphics`), сохранения `RecordStore` (`RMS0`), 8-голосый целочисленный MIDI-синтезатор + PCM WAV + `playTone`.
- **Поддержка портретных игр `240×320`:** контраст-сохраняющий downscale 2×2 в режиме `fit` и режим `ROT90` (1:1 во весь экран с автоповоротом крестовины).

---

## Проверенные игры

| Игра | Движок / API | Экран | Результат | Примечания |
| :--- | :--- | :--- | :--- | :--- |
| **S.T.A.L.K.E.R. Mobile HD** | Qplaze / M3G (JSR-184, фан HD-мод) | 320×240 | **31–33 FPS в среднем на PocketGo v1** | Фанатский HD-мод (`ae-mods.ru`, **не** оригинальная версия; текстуры `512×512 RGBA`) с перспективной коррекцией 16/32px. Реальная консоль (`720 МГц`, `~6.7 МБ VmRSS`): `31–33 FPS` в среднем, `18–19 FPS` в тяжёлых сценах с домами и группой NPC у костра (`18–20 FPS` на `408 МГц`) |
| **Rally Master Pro 3D** | Fishlabs ABYSS / M3G (JSR-184) | 320×240 | **49–56 FPS на PocketGo v1** | Замер на реальной консоли (`clock=702` в ярлыке `gmenu2x`); до оптимизаций было `28–33 FPS` |
| **MeCraft** | MeCraft 2.2 / M3G (JSR-184) | 320×240 | **25–33 FPS на PocketGo v1** | Замер на реальной консоли (`696–720 МГц`, **`1270 КБ` ELF `-46.5%`**, `-64.8% RW_DATA`, `~19.6 МБ VmPeak`, `30–33 FPS` в лимите спавна / `25–29 FPS` на плотном рельефе, `0` потерь от Thumb-1); субпиксельный растеризатор `Q28.4`, `WRAP_CLAMP`, FPS-раскладка на `SELECT`-комбинациях ([`examples/mecraft-pocketgo/`](examples/mecraft-pocketgo/)), сохранение/загрузка миров через `RecordStore.listRecordStores()`, M3G `Background` image/crop и `Image2D.set`, фиксы TeaVM `TypeInferer` и 8-байтного выравнивания кучи ARM32 |
| **Racing Time 2** | Порт с LG GD330 ARM → J2ME / M3G | 240×320 | **10.8 FPS пик / 3.1–4.7 FPS в городе на PocketGo v1** | Замер на реальной консоли (`720 МГц`): Thumb-1 `all.c`, `-m`, `teavm_sparse_callsites[]`, вырезание мёртвых call-site, `MADV_DONTNEED` и целочисленные Q16/Q32 пути M3G сжали ELF **`3200 → 1163 КБ` (`-63.7%`)** и `VmSwap` **`8.9 → 3.3 МБ`** с **`0` своп-фолтов** в гонке (вместо `6.7 FPS` пика и `0.1–0.4 FPS` в плотном городе/тоннеле); регистробезопасный `SimpleFileNameProvider` и реестр `Class.forName`/`newInstance` |
| **Galaxy on Fire 2** | Fishlabs ABYSS / M3G (115 `.m3g` сцен) | 320×240 | Проверено на host (`103–111 FPS`), ELF собран | Полный бинарный `.m3g` `Loader` + автосинтез заглушек вырезанных онлайн-классов |
| **Deep 3D: Submarine Odyssey** | Fishlabs ABYSS / M3G (73 `.m3g` сцены) | 320×240 | Проверено на host (`~111 FPS`), ELF собран | Собирается с первой попытки без правок |
| **Fly & Destroy 3D** | Mascot Capsule v3 (25 `.mbac`, 5 `.mtra`) | 320×240 | Проверено на host (`~32 FPS` лимит игры), ELF собран | Полная иерархия костей `.mbac` и таймеры `MidpTimer` |
| **Devil May Cry 3D** | Mascot Capsule v3 (26 `.mbac`, 16 `.mtra`) | 240×320 | Проверено на host (`18.4 FPS` лимит игры), ELF собран | Скиннинг 123 костей Данте, пополигонные бакеты смешивания, backface culling |
| **Tomb Raider: Underworld** | EA / Metaflow / M3G (JSR-184, `SkinnedMesh`) | 360×400 | Проверено на host (`32–37 FPS`), ELF собран | Скиннинг костей `SkinnedMesh` в `Q16.16`, `SLERP`-кватернионы, профиль `360×400` (`6 MB` heap) в `quirks.json` |
| **Driver: L.A. Undercover** | Gameloft 2.5D / `fillTriangle` / Nokia UI | 240×320 | Проверено на host (`16.1 FPS` лимит игры), ELF собран | Фикс `setjmp`/`volatile` spill-указателей TeaVM (`stack.h` + пост-обработка) и `-fwrapv` для смешивания RGB |
| **Asphalt 4 (2D S40)** | Gameloft BSprite (2D OutRun) | 128×160 | Проверено на host, ELF собран | Увеличен пул изображений (`MIDP_MAX_IMAGES = 8192`) + фикс цвета `-fwrapv` (без бирюзовой каймы) |
| **FIFA 11** | MIDP 2.0 / LCDUI | 320×240 | Проверено на host (`~62–64 FPS`), ELF собран | Переназначены клавиши в `game.cfg` (`Y=48`, `R1=42`) |
| **Тест-сьют (`01`–`07`)** | `gfx`, `input-threads`, `rms-pak`, `nokia-ui`, `forms-audio`, `m3g-3d`, `mascot-3d` | 240×320 | **7/7 PASS** (`host` и `miyoo`) | Автопроверка 2D, потоков/GC, `PAK0`/`RMS0`, M3G и Mascot Capsule |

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
