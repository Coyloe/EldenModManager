#pragma once
// The "Merged regulation" mod: the merge of every enabled mod's regulation.bin, kept in the game's mods\ folder at
// the highest priority. merge_info.txt beside it records what it was made from and the clashes.
#include "manager/core/manager_core.h"
#include "manager/core/regulation_merge.h"

#include <set>

namespace mgr {

inline constexpr char k_merged_name[] = "Merged regulation";

// The app's merged mod: the folder of that name, or one that holds the merge record (it was renamed).
bool is_merged_mod(const ModEntry& mod);

// Enabled file mods that bring a regulation.bin, winner first; the merged mod itself is never one.
std::vector<MergeMod> merge_sources(const std::vector<ModEntry>& mods);

// Every file mod that brings a regulation.bin, on or off, winner first: what the merge window offers.
std::vector<ModEntry> merge_candidates(const std::vector<ModEntry>& mods);
// Switches the candidates to the choice made: the picked ones on, the others off.
bool apply_merge_choice(const fs::path& game_dir, const std::set<std::string>& picked);

enum class MergedState {
    None,    // no merged mod
    Current, // on, and made from exactly these sources and this game file
    Off,     // there, switched off
    Stale,   // on, but the mods, their order or the game file changed since
};
MergedState merged_state(const fs::path& game_dir, const std::vector<ModEntry>& mods);

struct MergedInfo {
    std::vector<std::pair<std::string, size_t>> sources; // name, changes; winner first
    std::vector<MergeClash> clashes;
    size_t clash_count = 0;
};
std::optional<MergedInfo> read_merged_info(const fs::path& game_dir);

// Merges and writes the mod folder. On failure the folder is as before. Safe to run off the UI thread: it does not
// touch the loader's config.
MergeResult build_merged_mod(const fs::path& game_dir, const std::vector<MergeMod>& sources);
// Switches the merged mod on and puts it above every other file mod.
bool activate_merged_mod(const fs::path& game_dir);


// Co-op has its own list: there the merged mod is on only while every mod inside it is on there too. turn_on also
// switches it back on when that holds again. Nothing to do when co-op follows the main list.
bool sync_coop_merged(const fs::path& game_dir, bool turn_on);

struct LaunchMerge {
    enum What { Nothing, Rebuilt, SwitchedOff, Failed } what = Nothing;
    std::string why; // why it could not be rebuilt
};
// Before the game starts: a merged mod that no longer matches its mods or the game is made again, or switched off.
LaunchMerge prepare_merged_for_launch(const fs::path& game_dir);

} // namespace mgr
