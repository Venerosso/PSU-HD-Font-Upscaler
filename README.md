# PSU HD Font Upscaler

Sharp, high-resolution text for the Windows version of **Phantasy Star Universe: Ambition of the Illuminus**.

PSU draws its text from tiny 16×16 pixel letters, which look blurry on a modern screen. This mod redraws those letters with clean outlines while the game runs. It keeps the original style, size and spacing, and it doesn't change any game files.

![Before and after: close-up](docs/before-after-closeup.png)

> **Made with AI.** The code, letter fitting and documentation in this project were created with Claude, Anthropic's AI model. The project owner directed the work, tested it in the game and supplied the in-game screenshots. See [How AI was used](#how-ai-was-used).

## Screenshots

### Before and after

![Before and after: connection notice](docs/before-after-connect.png)

![Before and after: welcome screen](docs/before-after-welcome.png)

### In game with the mod

| Name in the HUD | Name above a character | Lobby menu |
| --- | --- | --- |
| ![HUD](docs/in-game-name-hud.png) | ![Character](docs/in-game-name-character.png) | ![Lobby menu](docs/in-game-lobby-menu.png) |

In the HUD picture, only the name is drawn by this mod. The `LV` and `HP` text and the numbers are part of the game's textures, so they look the same as before.

## What the DLL does

`version.dll` is the whole mod. Windows has its own `version.dll`, a small library that programs use to read version numbers from files. The game asks for it at startup and looks in its own folder first, so it loads this copy. Here is everything it does:

1. **Passes the normal calls through.** Every function the real `version.dll` offers is handed straight to Windows' own copy, so version checks work as before.
2. **Finds the text code.** It searches the running game's memory for the one function that copies a 16×16 letter into the text texture. If it doesn't find an exact match, it changes nothing.
3. **Replaces that function in memory.** The game's `.exe` and data files on disk are never modified.
4. **Enlarges the text texture.** Each 256×256 page of letters becomes 512×512 or 1024×1024, depending on your resolution.
5. **Paints sharp letters.** Each letter is drawn from a clean outline in the same position as the original. The game still handles layout, spacing, colours, shadows and line breaks.

**Files it writes:** only `psufont.log`, in the game folder. If you set `SaveDebugFiles=1`, it also saves `psufont_sheet.bmp` and `psufont_letters.bin` for troubleshooting.

**What it doesn't do:** it doesn't connect to the internet, send anything anywhere, or change gameplay, stats or network traffic. The full source is in [`src/`](src).

## Install

1. Download the zip from the [Releases](../../releases) page.
2. Copy `version.dll` and `psufont.ini` into the game folder, next to the game's `.exe`. If there is already a `version.dll` there, it belongs to another mod, so don't overwrite it.
3. Start the game normally.

**To remove it,** delete `version.dll`, `psufont.ini` and `psufont.log` from the game folder. Don't touch the `version.dll` in your Windows folder.

To check which one you have, right-click the file and open **Properties**, then **Details**. This mod's copy says "PSU HD Font Upscaler".

If you play on a private server, check its rules on client mods first.

## What it covers

- English letters, numbers and punctuation, each fitted to the game's own letter
- Accented letters, hiragana, katakana, kanji and most symbols, fitted while the game runs
- Anything that doesn't match closely enough falls back to a softer automatic upscale

Text that is part of a texture, such as the HUD numbers, is not changed.

**Tested with:** `PsuIlluminus.exe`, build `4fdef33a`. English text has been checked in the game. Accented and Japanese text has only been tested outside the game, with [stand-in letters](docs/accents-and-japanese-test.png). If the mod doesn't recognise your version of the game, it leaves the text alone.

## Settings

Edit `psufont.ini`, then restart the game.

| Setting | What it does |
| --- | --- |
| `Enabled` | `1` = on, `0` = off |
| `Mode` | `upscale` = clean outlines (default), `trace` = older, softer automatic upscale, `font` = use a Windows font instead |
| `Font`, `Weight`, `SizePercent` | Used only with `Mode=font` |
| `Scale` | `0` = automatic, or `2`, `4`, `8`. Higher uses more memory |
| `SaveDebugFiles` | `0` = off (default), `1` = save two troubleshooting files showing the game's own letters |

## Not working?

Open `psufont.log` in the game folder.

| Log says | Meaning |
| --- | --- |
| `hooked glyph blitter` | The mod recognised the game |
| `page 0: 256x256 -> ...` | Text is being drawn in high resolution |
| `not matched yet` | Normal at startup. The mod keeps looking for 5 minutes |
| `gave up` | This version of the game is different, so nothing was changed |
| No log file | The DLL wasn't loaded, or the folder is write-protected |

## Build

You need MinGW-w64 (32-bit).

```sh
cd src
i686-w64-mingw32-windres version.rc version.o
i686-w64-mingw32-g++ -std=c++17 -O2 -msse2 -mstackrealign -shared -static -s -o version.dll psufont.cpp version.o version.def -lgdi32 -luser32 -Wl,--enable-stdcall-fixup
```

If another mod already uses `version.dll`, the same code can be built as `snmpapi.dll`: add `-DPSUFONT_SNMP`, use `snmpapi.def` and change the output name.

[`tools/`](tools) has the scripts that made the letter data. You don't need them to build the mod.

## How AI was used

- **Code and documentation:** written by Claude (Anthropic) from the owner's requests, and corrected using the owner's logs and screenshots.
- **Letter shapes:** these come from existing open fonts, not from an image generator. Scripts written by Claude resized and positioned them to match the game's letters. The `*` was drawn by a script.
- **Fallback upscaler:** a small neural network, trained for this project on letters drawn from installed fonts. It handles characters that don't have a matching outline.

## Credits

- **[Sawarabi Gothic](https://github.com/google/fonts/tree/main/ofl/sawarabigothic)**, by the Sawarabi Gothic Project Authors: most letter shapes. SIL Open Font License 1.1.
- **[BIZ UDGothic](https://github.com/google/fonts/tree/main/ofl/bizudgothic)**, by the BIZ UDGothic Project Authors: rare kanji. SIL Open Font License 1.1.
- **[MinGW-w64](https://www.mingw-w64.org/)** and GCC: compiler and runtime.
- **[psu-decomp](https://github.com/DanielCoffey1/psu-decomp)** by DanielCoffey1: the starting point for learning how the game draws text. None of its code is included.
- **SEGA / Sonic Team:** Phantasy Star Universe and its original lettering.

## Licenses

- The mod's own code is under the [MIT License](LICENSE). The font files and the data made from them are not; they keep the license below.
- `src/a.ttf`, `src/b.ttf` and `src/clean.h` are modified versions of the two fonts above, reduced, renamed and refitted. They stay under the **SIL Open Font License 1.1**: [Sawarabi Gothic](licenses/OFL-Sawarabi-Gothic.txt), [BIZ UDGothic](licenses/OFL-BIZ-UDGothic.txt).
- The compiled DLL contains parts of the MinGW-w64 runtime ([notices](licenses/mingw-w64-runtime.txt)) and the GCC runtime, which is covered by the GCC Runtime Library Exception.

## Disclaimer

This is an unofficial fan project. It is not affiliated with or endorsed by SEGA. Phantasy Star Universe and the game images in the screenshots belong to SEGA. No game files are included. Use it at your own risk.
