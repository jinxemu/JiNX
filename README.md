<!--
SPDX-FileCopyrightText: Copyright 2026 JiNX Project
SPDX-License-Identifier: GPL-3.0-or-later
-->

<p align="center">
  <img src="./dist/app-art/logo.png" alt="JiNX" width="420">
</p>

**JiNX** is a Nintendo Switch emulator for ARM64 Linux handhelds that run Steam in Game Mode
(SteamOS and similar). It opens straight into a touch- and controller-friendly library made for
small screens, and it brings your games into Steam itself.

## What it does

- **Your games in Steam.** Every game JiNX finds gets its own non-Steam shortcut, with the
  game's real title and library art made on the device from the game's own icon. All of them
  go into a "Nintendo Switch" collection. Play time and collections stay when JiNX updates.
- **Finds your files where they are.** Games, updates, DLC, keys and firmware are found on
  internal storage and on SD cards and used in place. Nothing is copied or duplicated.
- **Move a game.** Each game's settings can move the game with its updates and DLC between
  internal storage and the SD card, or into the standard folder (`Emulation/roms/switch`).
- **Made for handhelds.** Big tiles, touch scrolling, A plays the highlighted game, Y opens its
  settings.

## Install

1. Download `JiNX-<version>-arm64.AppImage` from [Releases](../../releases).
2. Save it as `~/Applications/JiNX.AppImage` and make it executable:
   `chmod +x ~/Applications/JiNX.AppImage`. Keep this name for every update, so the Steam
   shortcuts keep working.
3. In Desktop Mode, add `JiNX.AppImage` to Steam as a non-Steam game and name the shortcut
   **JiNX**.
4. Start JiNX from Steam. JiNX adds your games to Steam on its first start.

JiNX needs your own keys, firmware and games. None are included or provided.

## No Nintendo content

This repository never contains Nintendo's copyrighted material: no games or game files (code,
art, models, audio, text or fonts taken from a game), no keys, no firmware and no console files.
Pull requests that add any of it are closed. Every release is checked for it before it is published.

## Build

The AppImage is built in Docker (an arm64 host or VM):

```
scripts/build.sh arm64
```

The result is in `out/`.

## Credits and license

JiNX is based on [Eden](https://git.eden-emu.dev/eden-emu/eden), itself based on yuzu, and
includes features re-written from Ryujinx (MIT, see `LICENSES/Ryujinx-MIT.txt`). Thank you to
everyone who worked on these projects.

JiNX is free software under the GNU General Public License v3.0 or later (`LICENSE.txt`).
Third-party parts keep their own licenses (`LICENSES/`, `.reuse/dep5`). The title font of the
Steam art is Noto Sans CJK (SIL Open Font License, `dist/fonts/OFL.txt`).

Nintendo Switch is a trademark of Nintendo. JiNX is not affiliated with or endorsed by Nintendo.
