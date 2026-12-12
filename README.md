# Elden Mod Manager

A small Windows mod loader and manager for ELDEN RING (Steam). The interface is available in English
and Turkish (Settings → Language).

**Unofficial fan project. Not affiliated with or endorsed by FromSoftware or Bandai Namco.**
ELDEN RING is a trademark of its owners.

## Features

- Install the loader, add, remove, enable and reorder DLL and file mods
- Turn Easy Anti-Cheat off and on
- Back up and edit saves, give items
- Start the game; start Seamless Co-op and download it from its author's own GitHub
  (Seamless Co-op is not included)

## Before you use it

- **Mods are for offline play.** Never join the official online servers with a modded game or an
  edited save; you risk a ban.
- Back up your saves.
- The program is not code-signed, so Windows SmartScreen may warn you the first time.

## Install

Download `EldenModManager-Setup.exe` from the Releases page and run it.

## Build

Needs Visual Studio 2022 Build Tools (C++) and CMake.

```powershell
cmake -S . -B build
cmake --build build --config Release
```

The installer is written to `build\Release\EldenModManager-Setup.exe`.

Add `-DEMM_OFFLINE=ON` to the first command for the Nexus edition, which never goes online: it has no update
checks or downloads and only opens download pages in your browser.

## License

Copyright (C) 2026 Elden Mod Manager contributors. GNU General Public License v3.0
(see `LICENSE`), without any warranty. Bundled third-party work keeps its own license,
listed in `THIRD-PARTY-NOTICES.txt`.

## Türkçe

ELDEN RING için resmi olmayan bir mod yöneticisi. Modlar yalnızca çevrimdışı oyun içindir:
modlu oyunla ya da düzenlenmiş kayıtla resmi sunuculara bağlanmayın. Kurmak için Releases
sayfasından `EldenModManager-Setup.exe` dosyasını indirin.
