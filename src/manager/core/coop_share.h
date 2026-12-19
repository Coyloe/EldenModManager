#pragma once
// What friends must have in common for Seamless Co-op, as one text to send each other. Covered by tests/coop_tests.cpp.
#include "coop.h"

namespace mgr {

struct CoopProfile {
    std::string game;       // as the game shows it, "1.17.2"
    std::string coop;       // fingerprint of ersc.dll
    std::string regulation; // fingerprint of the regulation.bin co-op will load
    CoopValues settings;    // only the shared keys (safe_coop_settings)
    std::vector<std::pair<std::string, std::string>> mods; // name -> fingerprint, enabled co-op mods
};

// Password, game rules and difficulty with sane values; everything else (volume, save ending...) is dropped.
CoopValues safe_coop_settings(const CoopValues& values);
// coop_mods = the mods as the co-op list switches them. Reads DLLs and regulation.bin; other files by name and size.
CoopProfile local_coop_profile(const fs::path& game_dir, const std::vector<ModEntry>& coop_mods, const std::string& game_version);
std::string encode_invite(const CoopProfile& profile); // "EMM1-..."
// nullopt when the text holds no readable code. Spaces and line breaks added by chat programs are ignored.
std::optional<CoopProfile> decode_invite(std::string_view text);

struct CoopDifference {
    enum Kind { Game, Coop, Regulation, OnlyMine, OnlyTheirs, ModDiffers } kind;
    std::string mod; // for the three mod kinds
};
std::vector<CoopDifference> compare_coop(const CoopProfile& mine, const CoopProfile& theirs); // settings excluded

} // namespace mgr
