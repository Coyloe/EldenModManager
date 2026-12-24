#pragma once
// What a mod changes, in plain words, for the detail panel: read from where its files lie. Covered by tests/facts_tests.cpp.
#include "manager/core/manager_core.h"

namespace mgr {

enum class Piece { GameValues, PlayerAnimations, PlayerMoves, PlayerBody, Weapons, Armor, Characters, Texts, Menus, Maps, Objects,
    Events, Dialogue, Behavior, Effects, Sound, Videos, Light, Faces, Cutscenes, Other };
const char* piece_name(Piece p);

struct PieceCount {
    Piece piece;
    size_t files;
};
// Nothing for a readme, a picture or a file that is switched off. rel: inside the mod's folder.
std::optional<Piece> piece_of(const fs::path& rel);
// The game's values first, then by number of files; what fits nowhere is last.
std::vector<PieceCount> count_pieces(const std::vector<fs::path>& files);

struct ModFacts {
    std::vector<PieceCount> pieces; // file mods only
    uint64_t bytes = 0;             // of all its files
    std::string loaded;             // when the game last loaded it, "2026-12-22 17:53"; "" when no session knows it
    size_t sessions = 0;            // how many there were to look through
};
// Walks the mod's files and reads the play history: for a worker thread. parts: what else belongs to a DLL mod.
ModFacts mod_facts(const fs::path& game_dir, const ModEntry& mod, const std::vector<fs::path>& parts);

} // namespace mgr
