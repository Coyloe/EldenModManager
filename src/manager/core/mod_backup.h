#pragma once
// Mod backups: the game's mods\ folder and mod_loader_config.ini in one zip (written and read with the system's tar.exe).
// Game files and saves are never part of it.
#include "manager/core/manager_core.h"

namespace mgr {

struct ModBackup {
    fs::path file;
    std::string name; // file name
    std::string when; // "2026-12-12 10:30:05", from the name
    uintmax_t size = 0;
};

// Writes dest_dir\mods_<date>_<time>.zip. Returns "" or why it failed (Turkish, for the user); out gets the file.
std::string make_mod_backup(const fs::path& game_dir, const fs::path& dest_dir, fs::path* out = nullptr);
// The backups in dest_dir, newest first.
std::vector<ModBackup> list_mod_backups(const fs::path& dest_dir);
// Unpacks over the game folder: same-named files are replaced, mods the backup does not hold stay. Returns "" or why not.
std::string restore_mod_backup(const fs::path& game_dir, const fs::path& zip);

} // namespace mgr
