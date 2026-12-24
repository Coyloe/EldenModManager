#pragma once
// The game was updated since the last session with mods: which of the mods that are on may not work with it.
#include "manager/core/manager_core.h"

namespace mgr {

struct UpdateRisk {
    std::string from, to;                                         // as the game shows them: "1.16.1"
    std::vector<std::string> dlls;                                // DLL mods hook the program itself: any update can break them
    // mod, the game data version its regulation.bin is for ("" = unreadable). Not those the combined mod brings up to date.
    std::vector<std::pair<std::string, std::string>> regulations;
    std::string game_data;                                        // the game's own data version
};

// last: eldenring.exe's version in the last session's log, now: the installed one ("2.6.1.0"). nullopt when nothing
// changed, either is unknown, or no mod is at risk.
// originals: the store of originals.h.
std::optional<UpdateRisk> update_risk(const fs::path& game_dir, const std::vector<ModEntry>& mods, const std::string& last, const std::string& now, const fs::path& originals = {});

} // namespace mgr
