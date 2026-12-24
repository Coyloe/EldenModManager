#pragma once
// The "Merged regulation" mod: the merge of every enabled mod's regulation.bin, text files and containers of small files
// (animations, menu pictures, effects, dialogue), kept in the game's mods\ folder at the highest priority. merge_info.txt
// beside it records what it was made from and the clashes.
#include "manager/core/manager_core.h"
#include "manager/core/regulation_merge.h"

#include <functional>
#include <map>
#include <set>

namespace mgr {

inline constexpr char k_merged_name[] = "Merged regulation";

// The app's merged mod: the folder of that name, or one that holds the merge record (it was renamed).
bool is_merged_mod(const ModEntry& mod);

// Is this a file that several mods can bring and the app merges? rel: as normalize_rel gives it.
bool can_combine(const std::wstring& rel);
// A mod folder with something to merge.
bool has_merge_files(const fs::path& mod_dir);
// Enabled file mods with something to merge, winner first; the merged mod itself is never one, nor a mod whose only such
// file is a container no other one of them has. MergeMod::file is where the mod's regulation.bin is or would be: a mod
// may bring other files only.
std::vector<MergeMod> merge_sources(const std::vector<ModEntry>& mods);

// The same of all file mods, on or off: what the merge window offers.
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
// Files the merged mod answers for are no conflict while it is current: they are taken out of c. The mods in them.
std::set<std::string> take_combined(const fs::path& game_dir, const std::vector<ModEntry>& mods, Conflicts& c);

struct MergedInfo {
    std::vector<std::pair<std::string, size_t>> sources; // name, changes; winner first
    std::map<std::string, std::string> moved; // mod -> the game version its data was brought up to date from, "11001000"
    std::vector<MergeClash> clashes;
    size_t clash_count = 0, lost = 0; // as in MergeResult
    size_t text_files = 0, pack_files = 0; // text files and containers merged
    std::string file_error; // why some such file could not be: there the higher mod's is used alone
};
std::optional<MergedInfo> read_merged_info(const fs::path& game_dir);

// Reads one of the game's own files ("/msg/engus/item.msgbnd.dcx"); nullopt with the reason in the second argument.
using GameFileReader = std::function<std::optional<mdl::Bytes>(const std::string&, std::string&)>;

// Merges what two or more of the mods bring and writes the mod folder. A mod whose regulation.bin was made for another version of the game is
// brought up to date on the way, and may be the only one; that needs the original of its version (originals.h: the store).
// On failure the folder is as before. Safe to run off the UI thread: it does not touch the loader's config.
// read_game: empty reads the game's packed data; tests give their own.
MergeResult build_merged_mod(const fs::path& game_dir, const std::vector<MergeMod>& sources, const fs::path& originals = {}, GameFileReader read_game = {});
// Is this regulation.bin for another version of the game than the installed one?
bool made_for_another(const fs::path& game_dir, const fs::path& regulation);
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
LaunchMerge prepare_merged_for_launch(const fs::path& game_dir, const fs::path& originals = {});

} // namespace mgr
