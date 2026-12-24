#pragma once
// Merges several modded regulation.bin files onto the game's own, field by field: a mod's change is whatever differs
// from the game's file of the same version. Where two mods set the same thing differently, the earlier one wins.
// A mod made for another version of the game is compared with the original of that version, and its changes are carried
// over by the names of the values.
#include "manager/core/regulation.h"

#include <functional>

struct MergeMod {
    std::string name;
    fs::path file; // its regulation.bin
};

struct MergeClash {
    std::string table; // e.g. "EquipParamWeapon"
    int32_t row = 0;
    std::string field; // empty when it is about the whole row (added or removed)
    // Mod names. No winner: a change that could not be carried over, the game no longer has what it changes.
    // No loser: the game has since given the number of the mod's own row to something else, which the mod's now replaces.
    std::string winner, loser;
};

struct MergeResult {
    std::string error;           // empty on success; on failure nothing was written
    std::vector<size_t> changes; // per mod, in the order given: fields changed plus rows added or removed
    std::vector<MergeClash> clashes; // the first k_max_listed_clashes
    size_t clash_count = 0;
    size_t lost = 0;         // of these, the changes that could not be carried over (no winner)
    std::vector<std::string> moved_from; // per mod: the version it was made for when that is not the game's
    std::string needs;       // with an error: the version whose original is missing (originals.h)
    size_t text_files = 0, pack_files = 0; // merged_mod.cpp: text files and containers merged beside the tables
    std::string file_error;  // and why one could not be, which does not fail the rest
};

constexpr size_t k_max_listed_clashes = 2000;

// Where the game's own regulation.bin of another version is; empty when nobody has it.
using FindOriginal = std::function<fs::path(const std::string& version)>;

// mods in priority order, winner first. out must be none of the input files.
MergeResult merge_regulations(const fs::path& game_file, const std::vector<MergeMod>& mods, const fs::path& out, const FindOriginal& original = {});
