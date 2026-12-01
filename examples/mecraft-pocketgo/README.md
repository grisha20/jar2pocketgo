# MeCraft on PocketGo v1 (`examples/mecraft-pocketgo`)

**English** | **Русский**

Example `jar2pocketgo` configuration and PocketGo v1 (`Allwinner F1C100s` / `MiyooCFW 2.0.0-beta`) controls for **MeCraft 2.2** (J2ME / M3G voxel sandbox).

> **Note:** No proprietary `.jar` is bundled here — supply your own `MeCraft.jar` to build.

---

## Build Command / Команда сборки

From the `jar2pocketgo` repository root:

```powershell
# PocketGo v1 / MiyooCFW 2.0.0-beta (ARMv5TE ELF)
dotnet run --project src/Cli -- build path/to/MeCraft.jar -o build/mecraft_miyoo --target miyoo

# Windows host preview/debugging
dotnet run --project src/Cli -- build path/to/MeCraft.jar -o build/mecraft_host --target host
```

The matching `"MeCraft"` profile in [`../../toolchains/quirks.json`](../../toolchains/quirks.json) automatically applies `--screen 320x240`, `--scale fit`, `--softkeys nokia`, `--heap-mb 6`, and generates the exact `game.cfg` bundled in [`game.cfg`](game.cfg).

### Installing on the Handheld / Установка на приставку

1. Copy the generated `build/mecraft_miyoo/games/mecraft/` and `build/mecraft_miyoo/gmenu2x/sections/games/mecraft` folders onto the root of your MiyooCFW SD card (`main` partition).
2. Saves (`RecordStore`, including saved worlds via `RecordStore.listRecordStores()`) are stored in `games/mecraft/rms/`.
3. Recommended CPU clock in the GMenu2X shortcut: `702` MHz (`clock=702`).

---

## PocketGo v1 Controls / Управление на PocketGo v1

In MeCraft, J2ME directional arrows (`-1..-4`) only turn the camera, while walking (`2/8/4/6`), jumping (`5`), mining (`1`), and placing (`3`) live on the numeric keypad. Additionally, MeCraft's title screen intercepts numeric keys `1..9` (`49..57`) for an Easter-egg `debugMenuSequence` before reaching menu navigation. Mapping `SELECT` chords (`sel_*`) solves both cleanly:

| PocketGo v1 Button | J2ME Key | Action (RU) | Action (EN) |
| :--- | :--- | :--- | :--- |
| **D-Pad** | `50 / 56 / 52 / 54` (`2/8/4/6`) | Ходьба и стрейф; навигация в списке миров и инвентаре | Walk & strafe; navigate World Select / Pause / Inventory |
| **X / B / Y / A** | `-1 / -2 / -3 / -4` (Arrows) | Поворот камеры (вверх / вниз / влево / вправо); **X / B** листают главное меню | Look up / down / left / right; **X / B** also scroll Main Menu |
| **L1** | `49` (`1`) | Копать / атаковать | Mine / attack |
| **R1** | `51` (`3`) | Ставить блок / использовать | Place block / use item |
| **START** | `53` (`5`) | Прыжок / двойное нажатие — полёт; подтверждение в списке миров | Jump / double-tap to fly; confirm in World Select & menus |
| **SELECT + A** | `-5` (`FIRE`) | **Подтвердить в главном меню** | **Confirm on Main Menu** |
| **SELECT + B** | `48` (`0`) | Назад / спуск в полёте | Back / descend in flight |
| **SELECT + X** | `42` (`*`) | Пауза | Pause menu |
| **SELECT + Y** | `35` (`#`) | Инвентарь / крафт | Inventory / crafting |
| **SELECT + Left / Right** | `55 / 57` (`7 / 9`) | Предыдущий / следующий слот хотбара | Previous / next hotbar slot |
| **SELECT + Up** | `-6` (`SOFT1`) | Смена камеры (1-е / 3-е лицо) | Toggle 1st / 3rd-person camera |
| **Short tap SELECT** | — | Виртуальная клавиатура J2ME / Scale / HUD | J2ME Numpad Overlay / Scale / Debug HUD |
| **SELECT + START** | — | Выход в GMenu2X | Quick exit to GMenu2X |

---

## Verified Hardware Results / Проверено на железе

Measured live on **BittBoy PocketGo v1** (`MiyooCFW 2.0.0-beta`, `Allwinner F1C100s @ 696 MHz`, `Q28.4` subpixel soft M3G + `WRAP_CLAMP` fast paths):
- **Performance:** `25–29 FPS` (`render ≈ 34–41 ms`)
- **Memory:** `~18.5 MB` system RAM, `IMG ~4.5 MB`, `JVM 3.1–4.5 MB` (with `heapMb = 6` and ARM32 8-byte TeaVM heap alignment)
- **Screenshot:** [../../docs/media/mecraft.png](../../docs/media/mecraft.png)
