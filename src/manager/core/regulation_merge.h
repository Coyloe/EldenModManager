#pragma once
// Merges several modded regulation.bin files onto the game's own, field by field: a mod's change is whatever differs
// from the game's file of the same version. Where two mods set the same thing differently, the earlier one wins.
#include "manager/core/regulation.h"

struct MergeMod {
    std::string name;
    fs::path file; // its regulation.bin
};

struct MergeClash {
    std::string table; // e.g. "EquipParamWeapon"
    int32_t row = 0;
    std::string field; // empty when it is about the whole row (added or removed)
    std::string winner, loser; // mod names
};

struct MergeResult {
    std::string error;           // empty on success; on failure nothing was written
    std::vector<size_t> changes; // per mod, in the order given: fields changed plus rows added or removed
    std::vector<MergeClash> clashes; // the first k_max_listed_clashes
    size_t clash_count = 0;
};

constexpr size_t k_max_listed_clashes = 2000;

// mods in priority order, winner first. out must be none of the input files.
MergeResult merge_regulations(const fs::path& game_file, const std::vector<MergeMod>& mods, const fs::path& out);
