# jar2pocketgo

[English](README.md) | **Русский**

AOT-компилятор (Ahead-of-Time), который переводит J2ME-игры (`.jar` / `.jad`) в автономные нативные ARMv5TE ELF-бинарники для портативных консолей на базе **Allwinner F1C100s** под управлением **MiyooCFW 2.0.0-beta** (32 МБ RAM, экран 320×240 RGB565, без FPU и GPU), а также в десктопные бинарники для Windows и Linux (`--target host`) для быстрой отладки.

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
        ├──► --target host  ──► zig cc (Win32 GDI/WaveOut на Windows; dlopen SDL2 на Linux) -> <game>[.exe]
        └──► --target miyoo ──► zig cc (Thumb-1 all.c + ARMv5TE -marm рантайм, arm926ej_s) + SDL 1.2 -> <game>.elf
```

### Возможности рантайма
- **Нативный AOT без JVM:** TeaVM переводит байткод в компактный 16-битный **Thumb-1** (`all.c`), который линкуется с 32-битным целочисленным рантаймом **ARMv5TE (`-marm`)** (возврат памяти `MADV_DONTNEED`, сборка пула `MidpImage` при полном GC, прямой zero-copy вывод через `mmap(/dev/fb0)` с автофолбэком в `SDL_Flip` по `MIDP_NO_DIRECT_FB=1`, сброс Linux VT перед `SDL_Init` и профилировщик `MIDP_PROFILE=1`).
- **Целочисленный софтверный 3D (`libmidp_3d.a`):** субпиксельный растеризатор `Q28.4`, трансформации в `Q16.16`, Z-буфер, перспективная коррекция и по-треугольные градиенты `TriGrads` без деления (`CLZ` + `rcp_q30` Ньютона — Рафсона), освещение в model-space (`M^T·L`), вершинный кэш на `4096` вершин, DDA-рёбра, `WRAP_CLAMP` и 9 быстрых PoT-конвейеров.
- **3D и вендорные API:**
  - **JSR-184 (M3G):** `World`, `Mesh`, `SkinnedMesh` (нативный скиннинг на ARMv5TE C++), `Sprite3D`, `VertexBuffer`, `TriangleStripArray`, бинарный `Loader` `.m3g` (с zlib), `Camera`, `Fog`, ключевая анимация.
  - **Mascot Capsule v3:** `.mbac` / `.mtra` (v2–v5) нативная оценка треков и скиннинг на C++, дедупликация вершин (`g_vcache` + кэш бакетов), целочисленная тригонометрия `AffineTrans`, раздельный opaque/colorkey декодер 8-bit BMP, `renderFigure`, `drawCommandList`, `renderPrimitives` (`BLEND_HALF`/`ADD`/`SUB`, backface culling).
  - **2D и звук:** MIDP 1.0/2.0 (`Canvas`, `GameCanvas`, `Graphics`, LCDUI вкл. `CustomItem`), Nokia UI (`FullCanvas`, `DirectGraphics`, `Sound` OTT `FORMAT_TONE`), сохранения `RecordStore` (`RMS0`), 12-голосый целочисленный MIDI-синтезатор + WAV + AMR-NB (`opencore-amr`) + `playTone`.
- **Портретные игры `240×320`:** контраст-сохраняющий downscale 2×2 в режиме `FIT` и кэш-тайловый 8×8 поворот `ROT90` (`PLD` префетч + линейный стрим в `/dev/fb0`) с автоповоротом крестовины.

---

## Проверенные игры

| Игра | Движок / API | Экран | PocketGo v1 | Примечания |
| :--- | :--- | :--- | :--- | :--- |
| **Galaxy on Fire 2** | M3G (Fishlabs ABYSS) | 320×240 | **57–74 FPS** | 6.7 МБ RSS, `present 0.80 мс/к` (-49%) |
| **Deep 3D: Submarine Odyssey** | M3G (Fishlabs ABYSS) | 320×240 | **59–70 FPS** | 5.8 МБ RSS, `present 0.98 мс/к` (-28%) |
| **Rally Master Pro 3D** | M3G (Fishlabs ABYSS) | 320×240 | **57–68 FPS** | 5.1 МБ RSS, `present 0.98 мс/к` (-32%) |
| **S.T.A.L.K.E.R. Mobile HD** | M3G (мод ae-mods.ru) | 320×240 | **20–25 FPS** | 696 МГц; 19.2–19.7 Ур.1, 15–19 лагерь, 33–37 земля; `present -46%` |
| **MeCraft 2.2** | M3G | 320×240 | **25–33 FPS** | 6.8 МБ RSS, `present 0.76 мс/к`, [раскладка](examples/mecraft-pocketgo/) |
| **Tomb Raider: Underworld** | M3G (`SkinnedMesh`) | 360×400 | **16–22 FPS** | Коридор 16–18, старт 21.7; меню `ROT90` 60 FPS (+25%) |
| **Racing Time 2** | M3G (порт с LG GD330) | 240×320 | **3.1–10.8 FPS** | 8.5 МБ RSS, плотный трафик/город (`heapMb=12`) |
| **Fly & Destroy 3D** | Mascot Capsule v3 | 320×240 | **21–22 FPS** | 36–50 FPS лёгкие сцены, 6.1 МБ RSS, `present 0.68 мс/к` (-46%) |
| **Devil May Cry 3D** | Mascot Capsule v3 | 240×320 | **18–20 FPS** | Кап 20 FPS в бою (25 FPS меню), 6.0 МБ RSS |
| **FIFA 11** | MIDP 2.0 | 320×240 | **60–70 FPS** | 8.0 МБ RSS, `present 0.55 мс/к` (-47%) |
| **Ghouls N Ghosts** | MIDP 2.0 (Capcom) | 240×320 | **99–100 FPS** | 5.6 МБ RSS, `present 1.5–1.7 мс/к`, 113–116 FPS в меню |
| **Rayman 3** | MIDP 1.0 / Nokia Sound OTT | 176×208 | **68–69 FPS** | 3.7 МБ RSS, `present ~0.8 мс/к`, OTT-музыка заставки и SFX |
| **2 Fast 2 Furious** | MIDP 2.0 / Nokia UI | 208×208 | **58–62 FPS** | 4.3–5.5 МБ RSS, `present 0.37–0.62 мс/к`, busy-wait цикл |
| **Gothic 3: The Beginning** | MIDP 2.0 (HandyGames) | 240×320 | **58–60 FPS** | 4.3 МБ RSS, `present 0.36–0.51 мс/к` (`0.7 мс/к` в `ROT90`) |
| **Aladdin 2: The New Adventure** | MIDP 2.0 + AMR-NB + MIDI | 320×240 | **49 FPS** | 5.1 МБ RSS, `present 1.23 мс/к` (-39%), полные SFX и MIDI |
| **Revival 2** | MIDP 2.0 (Herocraft 4X) | 320×240 | **48–50 FPS** | 5.1 МБ RSS, `present 0.98 мс/к` |
| **Miami Nights 2** | Gameloft 2D (E71) | 320×240 | **44–47 FPS** | 6.0 МБ RSS, `present 0.53 мс/к` (-45%) |
| **Driver: L.A. Undercover** | Gameloft 2.5D | 240×320 | **25–32 FPS** | 4.0–5.9 МБ RSS, `present 1.74 мс/к` |
| **Asphalt 4 (S40)** | Gameloft BSprite 2D | 128×160 | **9.8 FPS** | 4.5 МБ RSS, `present 1.63 мс/к` (лимит игры) |

> Все 19 игр (плюс JBenchmark 1.1.1 = **2505** и 2.1.1 = **1332**) проверены на реальном железе **BittBoy PocketGo v1** (`MiyooCFW 2.0.0-beta`, `696–720 МГц`, прямой `/dev/fb0`); синтетический тест-сьют `01`–`07` проходит **7/7 PASS** для `--target host` и `--target miyoo`. Для *S.T.A.L.K.E.R. Mobile HD* показан фанатский HD-мод с `ae-mods.ru`, а не оригинальный релиз.

### Скриншоты

<table align="center">
  <tr>
    <td align="center" width="33%">
      <img src="docs/media/stalker_hd.png" width="260" alt="S.T.A.L.K.E.R. Mobile HD" /><br />
      <b>S.T.A.L.K.E.R. Mobile HD</b><br />
      <sub>M3G (HD-мод) · 20–25 FPS (15–19 лагерь)</sub>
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
      <sub>Mascot Capsule v3 · 21–22 FPS (36–50 лёгкие)</sub>
    </td>
    <td align="center" width="33%">
      <img src="docs/media/asphalt_4.png" width="260" alt="Asphalt 4 (S40)" /><br />
      <b>Asphalt 4 (S40)</b><br />
      <sub>Gameloft 2D · 9.8 FPS (лимит игры)</sub>
    </td>
  </tr>
</table>

---

## Быстрый старт (Windows / Linux / macOS)

- **Проще всего («из коробки»):** скачайте готовый портативный архив `jar2pocketgo-windows-x64.zip` или `jar2pocketgo-linux-x64.tar.gz` из [GitHub Releases](https://github.com/grisha20/jar2pocketgo/releases), распакуйте в любую папку и запустите `jar2pocketgo-gui` (`jar2pocketgo-gui.exe` на Windows) — не нужны ни Python/`tkinter`, ни `git`, ни `.NET 9 SDK` (внутри уже есть собранный CLI; кнопка **Setup / Download SDK** докачает только JDK, Zig и тулчейн Miyoo).
- **Из исходников (нужен Python 3.8+):** недостающие SDK (`.NET 9`, `Temurin JDK 21`, `Zig 0.13.0`, тулчейн `MiyooCFW`) подхватываются из системы (`PATH`, `/opt/miyoo`, `.sdk/`) или автоматически скачиваются в `.sdk/` при первом запуске:
  - **GUI (`tkinter`, без `pip`):** `jar2pocketgo-gui.bat` (Windows) или `./jar2pocketgo-gui.sh` (Linux/macOS).
  - **Сборка в один клик:** перетащите `.jar` на `jar2pocketgo.bat` или выполните:
```bash
# Windows:  .\jar2pocketgo.bat path\to\game.jar
# Linux/macOS:
./jar2pocketgo.sh path/to/game.jar
```
- **Проверка / установка SDK / ремонт симлинков Windows:**
```bash
python3 scripts/setup_sdk.py --check          # или: dotnet run --project src/Cli -- doctor
python3 scripts/setup_sdk.py                  # скачает недостающее в .sdk/ (по умолчанию uclibc; musl v2.0.0 содержит только static-библиотеки)
python3 scripts/setup_sdk.py --repair         # Windows: починит 0-байтовые симлинки без прав админа
```

Свои пути можно задать переменными `JAR2POCKETGO_JAVA_HOME` (`JAVA_HOME`), `JAR2POCKETGO_ZIG`, `JAR2POCKETGO_MIYOO_TOOLCHAIN`, `JAR2POCKETGO_SYSROOT`, `JAR2POCKETGO_GCC_LIB`, `JAR2POCKETGO_DYNAMIC_LINKER`.

> TeaVM `0.14.1` и патчи SPI (`SynchronizedMethodTransformer`, `CoroutineTransformation`, `TypeInferer`, `SimpleFileNameProvider` в `teavm-spi-fix.jar`) уже включены в `toolchains/teavm/`.

---

## Использование CLI

Запуск из корня репозитория:

```powershell
# 0. Проверка всех путей SDK
dotnet run --project src/Cli -- doctor

# 1. Инспекция .jar (класс запуска, разрешение экрана, API, quirks)
dotnet run --project src/Cli -- inspect path/to/game.jar

# 2. Сборка под ПК (отладка на Windows и Linux; для окна на Linux нужен libsdl2-2.0-0, headless работает без него)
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
| **D-Pad / A / B / X / Y / L1 / R1 / START** | Раскладка J2ME из `game.cfg` (по умолчанию: `A` = Fire, `X` = Up / Прыжок, `START`/`B` = софткеи, `Y` = `9`, `L1`/`R1` = `*`/`#`; в режиме `ROT90` крестовина поворачивается автоматически) |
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
