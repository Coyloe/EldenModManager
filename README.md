# Elden Mod Manager

Mod loader and manager for **ELDEN RING** (Steam, Windows). One window to install mods, switch them on and off,
find the one that crashes your game, protect your saves and start the game. English and Turkish.

**Unofficial fan project. Not affiliated with or endorsed by FromSoftware or Bandai Namco.**
ELDEN RING is a trademark of its owners.

> **Mods are for offline play.** Never join the official online servers with a modded game, given items or an
> edited save: you risk a ban.

## What you can do with it

### Install and organise mods
- Drag a `.dll`, `.exe`, `.zip`, `.7z`, `.rar` or a mod folder onto the window, or press **Add mod**.
- Switch each mod on or off with one click. Removed files go to the Recycle Bin.
- Change the order to decide which mod wins when two change the same file.
- Keep a long list tidy with search, favorites, folders, renaming and your own notes per mod.
- Save the current setup as a **profile** (which mods are on, in what order) and switch between profiles.
- Back up all mods and loader settings into one zip file and restore it later.

### See what a mod does
- See which equipment a mod changes and look at the model in a **3D view** you can turn and zoom.
- See which files two mods both change, and turn off single files.
- Mods that need their own save file get one, so your normal save stays untouched.
- **External Mods** lists mods installed some other way (for example through ModEngine2) and warns about
  setups that will not work.

### Fix crashes
- **Find crash** turns half of your mods off, asks whether the game still crashed, and repeats until it has a suspect.
- After a crash, the manager names the DLL mod whose code was running, when it can.
- The **Log** tab shows what was loaded in the last game session.

### Protect and edit your saves
- Back up by hand with a label, or automatically every time you start the game.
- Restore any backup; the current save is backed up first.
- Edit a character's runes and stats (the level is calculated for you).
- Copy, move or delete characters between save slots, with a backup before every change.

### Give items
Search the item list (weapons and their variants, armor, talismans, items, Ashes of War), pick an amount and
send it to the character in the running game. Offline only.

### Seamless Co-op
Set the session password, game rules and enemy/boss scaling, then **Start with co-op**. Install it from the zip,
or (GitHub edition) let the manager download and update it from its author's own GitHub page while keeping your
password and settings. Seamless Co-op is a separate mod by its own author and is **not included**.

### Play
- Install the loader in one click; a three-step guide helps on first launch.
- Turn **Easy Anti-Cheat** off for offline modding, and back on to play online (mods are then disabled).
- Start and close the game from the manager; it opens Steam and waits for sign-in if needed.
- Choose what the window does while you play, the text size and the language.

## Install

1. Download `EldenModManager-Setup.exe` from the [Releases page](../../releases/latest) and run it.
2. Choose your ELDEN RING `Game` folder if it is not found automatically.
3. Press the button to install the loader, add a mod, turn Easy Anti-Cheat off and start the game.

Needs Windows and the Steam version of ELDEN RING. The program is not code-signed, so Windows SmartScreen may
warn you the first time. Back up your saves before you start modding.

## Two editions

| | GitHub | Nexus Mods |
|---|---|---|
| Everything above | yes | yes |
| Checks for new versions of your mods (GitHub links) and of the manager | yes | no |
| Downloads and updates Seamless Co-op for you | yes | no, opens its page |
| Connects to the internet | only for the checks and downloads above | never |

## Build

Needs Visual Studio 2022 Build Tools (C++) and CMake.

```powershell
cmake -S . -B build
cmake --build build --config Release
```

The installer is written to `build\Release\EldenModManager-Setup.exe`. Add `-DEMM_OFFLINE=ON` to the first
command to build the Nexus edition.

## License

Copyright (C) 2026 Elden Mod Manager contributors. GNU General Public License v3.0 (see `LICENSE`), without any
warranty. Bundled third-party work keeps its own license, listed in `THIRD-PARTY-NOTICES.txt`.

## Türkçe

ELDEN RING (Steam) için resmi olmayan mod yükleyici ve yöneticisi.

- Modu pencereye sürükleyip kurun; tek tıkla açıp kapatın, sıralayın, klasör ve profil yapın.
- Modun hangi teçhizatı değiştirdiğini 3D görün, çakışan dosyaları bulun.
- **Çökme bulucu** modların yarısını kapata kapata sorunlu modu bulur.
- Kayıtları elle veya oyun açılışında otomatik yedekleyin, geri yükleyin; rün ve nitelikleri düzenleyin.
- Oyundaki karakterinize eşya verin.
- Seamless Co-op şifresi ve ayarları (mod pakete dahil değildir).
- Easy Anti-Cheat'i çevrimdışı oyun için tek tıkla kapatıp açın.

Modlar yalnızca **çevrimdışı** oyun içindir: modlu oyunla, verilen eşyayla ya da düzenlenmiş kayıtla resmi
sunuculara bağlanmayın. Kurmak için [Releases](../../releases/latest) sayfasından `EldenModManager-Setup.exe`
dosyasını indirip çalıştırın.
