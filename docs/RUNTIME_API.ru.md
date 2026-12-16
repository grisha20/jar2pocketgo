# Архитектура C/C++ API рантайма `libmidp_sdl.a` и `libmidp_3d.a`

2D-ядро рантайма разбито на 6 модулей на **C99** (`-Wall -Wextra -Werror`) под ARM926EJ-S без FPU, а 3D-модуль вынесен в отдельную опциональную статическую библиотеку `libmidp_3d.a` на **C++17** (`-fno-exceptions -fno-rtti`), которая линкуется только для 3D-игр.

---

## 1. Карта модулей

| Модуль | Заголовок | Ответственность |
| :--- | :--- | :--- |
| **Core** | [`../src/Runtime/core/midp_core.h`](../src/Runtime/core/midp_core.h) | Инициализация/остановка (`midp_runtime_init`, `midp_runtime_tick`), `game.cfg`, fixed-point `Q16.16`, `MIDP_LOG_ONCE`, метрики `--debug-hud`, zero-cost профилировщик `MIDP_PROFILE=1` (`midp_prof_*`), мост [`midp_teavm_bridge.c`](../src/Runtime/core/midp_teavm_bridge.c) |
| **Graphics** | [`../src/Runtime/gfx/midp_gfx.h`](../src/Runtime/gfx/midp_gfx.h) | Виртуальный экран RGB565, нативный пул `MidpImage`, декодер `stb_image`, `midp_c_img_set_m3g_bytes` (`Image2D.set`), раздельные циклы opaque/alpha в `midp_draw_rgb` с ранним пропуском прозрачности, `drawRegion` (8 трансформаций), Nokia UI `DirectGraphics`, кириллический шрифт 6×8/8×12/8×16, 4 режима скейлинга с ленивой очисткой границ (`g_hw_fb_border_dirty`), `midp_gfx_dump_bmp` |
| **Input** | [`../src/Runtime/input/midp_input.h`](../src/Runtime/input/midp_input.h) | Маппинг кнопок PocketGo/Host, `GameCanvas` маски, софт-клавиши (`nokia`/`siemens`/`motorola`), загрузка `key_*` и `SELECT`-аккордов `sel_*` из `game.cfg`, экранный нумпад (короткий `SELECT`) |
| **Storage** | [`../src/Runtime/storage/midp_storage.h`](../src/Runtime/storage/midp_storage.h) | Бинарный поиск и чтение ресурсов из `data.pak` (`PAK0`) с fallback на `res/`, атомарное хранилище `RecordStore` (`RMS0`) и перечисление `midp_c_rms_list_stores` в `rms/` |
| **Audio** | [`../src/Runtime/audio/midp_audio.h`](../src/Runtime/audio/midp_audio.h) | Микшер `22050 Hz` Mono S16, `playTone`, PCM WAV, 8-голосый integer MIDI-синтезатор (`Q0.32` таблица фаз), безопасные заглушки для AMR и неподдерживаемых форматов |
| **Platform** | [`../src/Runtime/platform/midp_platform.h`](../src/Runtime/platform/midp_platform.h) | HAL поверх [`platform_miyoo.c`](../src/Runtime/platform/platform_miyoo.c) (`SDL 1.2.15`) и [`platform_host.c`](../src/Runtime/platform/platform_host.c) (`Win32 GDI/DIB` + `WaveOut` + headless) |
| **3D (M3G / Mascot)** | [`../src/Runtime/m3g/midp_m3g_imports.h`](../src/Runtime/m3g/midp_m3g_imports.h) | Опциональная библиотека `libmidp_3d.a` ([`src/Runtime/m3g/`](../src/Runtime/m3g/), `-O3 -fomit-frame-pointer`): Q16.16 трансформация с вершинным кэшем, субпиксельные экранные координаты `Q28.4` и 64-битные `EdgeDDA` с замкнутым top-left правилом заполнения по центру пикселя, `Texture2D.WRAP_CLAMP`, `midp_3d_draw_background` (`Background` image/mode/crop), 24-битный клиппинг ближней плоскости (`w_near`) и `1/w` через `CLZ` + Ньютон-Рафсон, 16-битный Z-буфер, перспективная коррекция подспанами 16/32px без деления (в стиле Quake), Q20 reciprocal LUT, ленивые PoT mip-уровни и `0xF81F` colorkey, 11 быстрых PoT-конвейеров с разделением под 16 КБ L1 I-Cache, `ADD`/`HALF`/`SUB`, нативный AABB-отсев и скиннинг костей |

---

## 2. Соглашения для TeaVM `@Import`

1. **Никакого JNI и передачи Java-объектов в C:**
   - Java `Image` хранит только `int32_t handle` нативного слота `MidpImage`.
   - Массивы пикселей (`int[] argb` для `drawRGB`/`getRGB`/`drawPixels`) и 3D-буферы (`pos_xyz_q16`, `uv_q16`, `colors_argb`, `norms_q14`, `indices_u16`, матрицы `4x4` `Q16.16`) передаются через `org.teavm.interop.Address` без копирования.
   - Строки (`drawString`, пути `PAK`, имена `RecordStore`, логи) передаются как UTF-8 байтовый буфер `(Address ptr, int32_t len)`.
2. **Жизненный цикл и корутины TeaVM (`BootstrapMain` → `MidpRuntime`):**
   - TeaVM C-backend использует кооперативные stackless-корутины (`fiber.c`, заменён на `nanosleep` на Linux) и однопоточный компактирующий GC (`GC.c` патчен в `BuildPipeline.FixTeaVmMonitorGcBug` для безопасного перемещения `Object$Monitor`, `memory.c` вызывает `MADV_DONTNEED` при освобождении страниц кучи, а `FixTeaVmArm32AlignmentBug` гарантирует 8-байтное выравнивание кучи и смещения `TEAVM_ARRAY_DATA` на 32-битном ARM).
   - Для `--target miyoo` вывод TeaVM `-m` (`--minify`, `all.c`) проходит через `CompactCallSitesIfObfuscated()` (`teavm_sparse_callsites[]` + бинарный поиск `teavm_find_callsite`), `StripDeadCallSites()` в функциях без `TEAVM_TRY` и компилируется с `-target thumb-linux-musleabi -mcpu=arm926ej_s -O2` (с EABI interworking с `-marm` библиотеками `libmidp_sdl.a` и `libmidp_3d.a`), а патчи `CoroutineTransformation`, `TypeInferer` и регистробезопасный `SimpleFileNameProvider` встроены в `toolchains/teavm/teavm-spi-fix.jar`.
   - Главный цикл периодически вызывает `midp_c_tick()` и `midp_c_report_heap(...)` для обновления ввода, оверлея и `--debug-hud`.
3. **Запрет на `float` в горячем C/C++ контуре:**
   - Масштабирование 2D-экрана, альфа-блендинг RGB565, `drawRegion`, 3D-растеризация треугольников (`raster_triangle`) и синтез аудио реализованы строго в целочисленной арифметике (`int32_t`, `int64_t`, `Q16.16`).

---

## 3. Конфигурация `game.cfg` и headless-отладка

Файл `game.cfg` в папке игры читается при каждом запуске (`load_game_cfg` + `midp_input_load_cfg`) — бинарник `.elf` / `.exe` пересобирать не нужно:

| Параметр | Значения | Назначение |
| :--- | :--- | :--- |
| `width` / `height` | `64..640` | Виртуальное разрешение игры (например, `320` / `240` или `240` / `320`) |
| `scale` | `fit` \| `center` \| `rotate90` \| `stretch` | Режим вывода на экран 320×240 (переключается и на лету в `Select`-меню) |
| `softkeys` | `nokia` \| `siemens` \| `motorola` | Коды левого и правого софт-ключей (`-6/-7`, `-1/-4`, `-21/-22`) |
| `audio` / `midi` | `on` \| `off` (или `1`/`0`) | Включение/отключение аудиомикшера и MIDI-синтезатора |
| `debug_hud` | `1` \| `0` | Показ жёлтой строки `FPS / IMG / JVM / T` поверх кадра |
| `key_up`, `key_down`, `key_left`, `key_right`, `key_a`, `key_b`, `key_x`, `key_y`, `key_l1`, `key_r1`, `key_l2`, `key_r2`, `key_start` | Целый код клавиши J2ME (`!= 0`, например `-5` = `FIRE`, `-6` = `SOFT1`, `-7` = `SOFT2`, `48` = `'0'`, `42` = `'*'`, `35` = `'#'`) | Переопределение физической кнопки. Важно: значение `0` пропускается парсером, поэтому цифра `0` задаётся своим ASCII-кодом `48` |
| `sel_up`, `sel_down`, `sel_left`, `sel_right`, `sel_a`, `sel_b`, `sel_x`, `sel_y` | Целый код клавиши J2ME (`!= 0`) | Второе действие по удержанию `SELECT + <кнопка>` (аккорд). Комбинации `SELECT+START` (выход), `SELECT+L1`/`R1` (масштаб) зарезервированы рантаймом |

### Переменные окружения для headless-проверки (`--target host` и `--target miyoo`)

* `MIDP_HEADLESS=1` — запуск без создания окна Win32 (`host`) и без вывода видео/fbcon SDL (`miyoo`);
* `MIDP_HEADLESS_FRAMES=<N>` — выход с кодом `0` после `N` кадров;
* `MIDP_HEADLESS_KEYS="<frame>:<BTN>[:<dur>],..."` — нажать кнопку `BTN` (`UP`, `DOWN`, `LEFT`, `RIGHT`, `A`, `B`, `X`, `Y`, `L1`, `R1`, `L2`, `R2`, `START`, `SELECT`) на кадре `<frame>` на `<dur>` кадров (по умолчанию `4`);
* `MIDP_HEADLESS_SNAP_PREFIX=<prefix>` и `MIDP_HEADLESS_SNAPS="<f1>,<f2>,..."` — сохранять `<prefix>_<frame>.bmp` на заданных кадрах;
* `MIDP_DUMP_BMP=<path.bmp>` — сохранение финального RGB-буфера перед завершением работы;
* `MIDP_LOG_STDERR=1` / `MIDP_VERBOSE=1` — оставить вывод `stderr` прямо в терминал (без буферизации, с дублированием диагностик в `jar2pocketgo.log`) на Linux/Miyoo вместо перенаправления только в `jar2pocketgo.log`;
* `MIDP_PROFILE=1` — включить профилировщик (ноль накладных расходов, если не задан): каждые 2 секунды пишет `[PROF]`-сводку (`fps`, `3d` + draws/tris, `drawrgb`, `present`/`blit`, `gc` через `InstrumentTeaVmGcProfiler`, `other`) в `stderr` / `jar2pocketgo.log`.
