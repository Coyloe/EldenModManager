#pragma once
// The version of a mod an update replaced: kept in the game folder's emm_previous (same drive, so keeping and going back are renames), one per
// mod. The loader never looks there. Covered by tests/previous_tests.cpp.
#include "manager/core/manager_core.h"

namespace mgr {

struct PreviousVersion {
    std::string version; // as the user knew it, "" when not known
    std::string when;    // "2026-12-22 18:30", when the update replaced it
    uint64_t bytes = 0;
};
std::optional<PreviousVersion> previous_version(const fs::path& game_dir, ModKind kind, const std::string& name);

// What an install put into the mods folder: dst, and whether something was there before (now beside it as X.emm-old).
struct Replaced {
    fs::path dst;
    bool had = false;
};
// Takes the .emm-old copies of one mod into the store. Installing the same files again keeps the older version instead.
void keep_previous(const fs::path& game_dir, ModKind kind, const std::string& name, const std::vector<Replaced>& files);
// The version text of what is kept; a no-op when nothing is.
void set_previous_version(const fs::path& game_dir, ModKind kind, const std::string& name, const std::string& version);
// The kept version and the installed one change places. now: the installed one's version text. "" or why nothing changed.
std::string swap_previous(const fs::path& game_dir, ModKind kind, const std::string& name, const std::string& now);
bool drop_previous(const fs::path& game_dir, ModKind kind, const std::string& name, bool to_recycle_bin);
void rename_previous(const fs::path& game_dir, ModKind kind, const std::string& from, const std::string& to);
// At start: a swap cut off halfway (power loss) is undone.
void recover_previous(const fs::path& game_dir);

} // namespace mgr
