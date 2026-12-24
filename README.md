<div align="center">

<img src="docs/banner.png" alt="Elden Mod Manager" width="100%">

<br>

[![Latest release](https://img.shields.io/github/v/release/Coyloe/EldenModManager?style=flat-square&label=release&color=b8953f&labelColor=15120c)](https://github.com/Coyloe/EldenModManager/releases/latest)
[![Downloads](https://img.shields.io/github/downloads/Coyloe/EldenModManager/total?style=flat-square&color=b8953f&labelColor=15120c)](https://github.com/Coyloe/EldenModManager/releases)
![Platform](https://img.shields.io/badge/platform-Windows-b8953f?style=flat-square&labelColor=15120c)
[![License](https://img.shields.io/badge/license-GPL--3.0-b8953f?style=flat-square&labelColor=15120c)](LICENSE)

**Install and organise your mods, protect your saves and play, all from one window.**

### [⬇&nbsp; Download for Windows](https://github.com/Coyloe/EldenModManager/releases/latest)

[Features](#features) &nbsp;·&nbsp; [Screenshots](#screenshots) &nbsp;·&nbsp; [Get started](#get-started) &nbsp;·&nbsp; [Editions](#editions) &nbsp;·&nbsp; [Build](#build-from-source) &nbsp;·&nbsp; [Türkçe](README.tr.md) &nbsp;·&nbsp; [简体中文](README.zh-CN.md)

<br>

<img src="docs/screenshots/my-mods.png" alt="My Mods screen" width="92%">

</div>

<br>

> [!WARNING]
> **Mods are for offline play.** Never join the official online servers with a modded game, given items or an
> edited save: you risk a ban. Back up your saves before you start.

## Features

<table>
<tr>
<td width="50%" valign="top">

### 📦 Mods
- Drag in a `.dll`, `.exe`, `.zip`, `.7z`, `.rar` or a folder
- One-click on / off; removed files go to the Recycle Bin
- Load order decides which mod wins
- **Combine mods** merges mods that change the same game data (`regulation.bin`), texts, movesets, menus or effects
- Choose which version to install when a package holds several
- Go back to the version an update replaced
- Works with the Item and Enemy Randomizer and the Fog Gate Randomizer (not included)
- Search, favorites, folders, notes and **profiles**
- Back up all mods into one zip

</td>
<td width="50%" valign="top">

### 🔍 Insight
- **3D view** of the equipment a mod changes, and a **What it changes** list
- The mod's picture and description from its Nexus page
- A warning before the first launch after a game update
- See which files two mods both change, turn off single files
- Separate save file for mods that need one
- **External Mods** finds mods installed some other way and warns about setups that will not work

</td>
</tr>
<tr>
<td valign="top">

### 🩺 Crashes
- **Find crash** turns half the mods off, asks, and repeats until it has a suspect
- Names the DLL mod whose code was running, when it can
- **Log** of the last game session, and why a DLL mod did not load in plain words
- **Report a problem** puts a report on the desktop; your Windows name and Steam ID are taken out

</td>
<td valign="top">

### 💾 Saves
- Manual or automatic backup on every launch
- Restore any backup; the current save is kept first
- Edit runes and stats, level is calculated
- Copy, move or delete characters between slots
- Bring in a character from another save file

</td>
</tr>
<tr>
<td valign="top">

### 🎒 Items and co-op
- Send weapons, armor, talismans, items and Ashes of War to your character (offline only)
- Seamless Co-op password, rules and scaling; **Start with co-op**
- A separate mod list for co-op, and an invite code to compare versions and mods with friends
- Seamless Co-op is a separate mod and is **not included**

</td>
<td valign="top">

### ▶️ Play
- One-click loader install with a three-step guide
- Easy Anti-Cheat off for modding, on to play online
- Start and close the game; opens Steam if needed
- English, Turkish and Simplified Chinese; text size and window behavior
- Restore points for mods, settings and saves; session history

</td>
</tr>
</table>

## Screenshots

<table>
<tr>
<td width="50%"><img src="docs/screenshots/give-items.png" alt="Give Items"><p align="center"><b>Give items</b></p></td>
<td width="50%"><img src="docs/screenshots/saves.png" alt="Saves"><p align="center"><b>Save backups</b></p></td>
</tr>
<tr>
<td><img src="docs/screenshots/external-mods.png" alt="External Mods"><p align="center"><b>External mods</b></p></td>
<td><img src="docs/screenshots/settings.png" alt="Settings"><p align="center"><b>Settings</b></p></td>
</tr>
</table>

## Get started

1. Download `EldenModManager-Setup.exe` from the [latest release](https://github.com/Coyloe/EldenModManager/releases/latest) and run it.
2. Choose your ELDEN RING `Game` folder if it is not found automatically.
3. Install the loader, add a mod, turn Easy Anti-Cheat off and press **Start Game**.

Needs Windows and the Steam version of ELDEN RING.

<details>
<summary><b>Windows SmartScreen warns me</b></summary>
<br>
The program is not code-signed, so Windows may warn you the first time. The full source code is in this repository.
</details>

<details>
<summary><b>How do I play online again?</b></summary>
<br>
Turn Easy Anti-Cheat back on with the Anti-cheat switch. Mods are then disabled. Do not take an edited save or given items online.
</details>

## Editions

| | GitHub | Nexus Mods |
|---|:---:|:---:|
| All features above | ✅ | ✅ *(without pictures from mod pages)* |
| Update checks for your mods (Nexus and GitHub) and the manager | ✅ | — |
| **Mod Manager Download** button on Nexus Mods, with your own API key | ✅ | — |
| Downloads and updates Seamless Co-op for you | ✅ | — *(opens its page)* |
| Internet access | only for the rows above | never |

## Build from source

Needs Visual Studio 2022 Build Tools (C++), CMake and Rust (`cargo`, used for some settings screens).

```powershell
cmake -S . -B build
cmake --build build --config Release
```

The installer is written to `build\Release\EldenModManager-Setup.exe`. Add `-DEMM_OFFLINE=ON` to the first
command to build the Nexus edition.

## Check your download

Releases built by GitHub carry a public proof that the installer came from this source code and not from
somebody's computer. With the [GitHub CLI](https://cli.github.com/) installed:

```
gh attestation verify EldenModManager-Setup.exe --repo Coyloe/EldenModManager
```

`SHA256SUMS.txt` next to the download lists its fingerprint too. The manager also refuses to copy its loader or
EAC switch file into your game if that file is not the one shipped with it. Only download from this page or the
Nexus page, and only install mods from places you trust: a mod is a program that runs on your PC.

## License

GNU General Public License v3.0 (see [`LICENSE`](LICENSE)), without any warranty. Bundled third-party work keeps its
own license, listed in [`THIRD-PARTY-NOTICES.txt`](THIRD-PARTY-NOTICES.txt).

---

<div align="center">
<sub>Unofficial fan project. Not affiliated with or endorsed by FromSoftware or Bandai Namco. ELDEN RING is a trademark of its owners.</sub>
</div>
