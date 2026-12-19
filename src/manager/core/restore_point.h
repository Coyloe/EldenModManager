#pragma once
// Restore points: the loader's config, co-op's settings and the save files as they were, brought back together.
// Covered by tests/extras_tests.cpp.
#include "manager_core.h"
#include "save_core.h"

namespace mgr {

struct RestorePoint {
    fs::path dir;        // <points>\<yyyy-MM-dd_HH-mm-ss>
    std::string created; // "yyyy-MM-dd HH:mm:ss"
    size_t mods = 0, saves = 0;
};
constexpr size_t k_restore_points = 5; // older ones are deleted when a new one is made

// Saves of every account under save_root. "" or why no point was made.
std::string create_restore_point(const fs::path& points, const fs::path& game_dir, const fs::path& save_root);
std::vector<RestorePoint> list_restore_points(const fs::path& points); // newest first
// Puts the files back; each save being replaced is backed up first. Mods installed since are switched off (their files
// stay); mods deleted since cannot come back. "" or what could not be restored.
std::string apply_restore_point(const RestorePoint& point, const fs::path& game_dir, const fs::path& save_root, const fs::path& backups);

} // namespace mgr
