#pragma once
// Merging two mods' copies of one table of moves (.tae: what happens at which moment of an animation) move by move. All
// moves that no weapon has to itself, from walking to dodging, are in one such table.
#include "manager/core/model_core.h"

struct TaeMerge {
    mdl::Bytes data;
    std::vector<int64_t> taken;   // the moves that now come from theirs
    std::vector<int64_t> clashes; // the moves both changed, each in its own way: ours stay
};

bool is_tae(mdl::View data);
// ours, with the moves put in that theirs changed and ours did not. Changed: not as in the game's copy, or not in it. A move theirs
// lacks stays. nullopt when one of the three is damaged or has a layout this version does not know.
std::optional<TaeMerge> merge_tae(mdl::View game, mdl::View ours, mdl::View theirs);
// The table as merge_tae writes it with nothing changed; the game's own come back byte for byte.
std::optional<mdl::Bytes> rewrite_tae(mdl::View data);
