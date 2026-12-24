#pragma once
// Merges several mods' copies of one container (animations, menu icons, effects, dialogue…) onto the game's own, one inner
// file at a time: a mod's change is an inner file that differs from the game's, or that the game lacks. The earlier mod
// wins a clash. An inner file a mod lacks is never removed: the mod was usually made before the game had it. A table of
// moves (.tae) that several mods change is merged move by move (tae_merge.h).
#include "manager/core/regulation_merge.h"

// The row number of a clash about a whole inner file; about one move of it, it is the move's. Its "field" is the file's name.
inline constexpr int32_t k_no_row = INT32_MIN;

struct PackPart {
    std::string name; // for the clash list: "c0000.anibnd"
    mdl::Bytes game;  // the game's own file, still packed
};
struct PackSource {
    size_t mod;                  // index into names and result.changes
    std::vector<fs::path> files; // one per part; empty when the mod does not bring it
};

// Several parts are merged as one when their inner files belong together by name, as a menu texture and its layout do: both
// come from the same mod. Gives one new file per part, packed. Adds changes and clashes to result only on success; nullopt with the
// reason in error.
std::optional<std::vector<mdl::Bytes>> merge_packs(std::vector<PackPart> parts, const std::vector<PackSource>& sources, const std::vector<std::string>& names,
    const fs::path& oodle_dll, MergeResult& result, std::string& error);
