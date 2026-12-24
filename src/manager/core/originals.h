#pragma once
// The game's own regulation.bin of other versions, kept in the app's folder. A mod made for another version can only be
// brought up to date with the original it was made from: what differs from that is what the mod changes.
// The game's current file is kept while it is here, so a later game update needs nothing. Older ones come from the player,
// who downloads "ER Regulation Archive" from Nexus Mods once; every file is checked.
#include "manager/core/manager_core.h"

namespace mgr {

inline constexpr int k_originals_mod = 4262; // the archive's number on Nexus Mods

// The version of a regulation.bin ("" when it is none), read again only when the file changed.
std::string data_version(const fs::path& file);

// The original of a version ("11001000"); empty when it is not in the store.
fs::path find_original(const fs::path& store, const std::string& version);

enum class GameData { Unknown, Original, Changed };
// Steam's folder of what each game it installed consists of.
fs::path steam_depots();
// Is the game's own regulation.bin the one this version came with, or did a mod go over it? The original goes into the store.
// Unknown: newer than the versions known here, and Steam's records do not have it either.
GameData keep_original(const fs::path& store, const fs::path& file, const fs::path& depots = steam_depots());

// The originals in an unpacked package or folder; empty when it holds anything else but notes.
std::vector<fs::path> originals_in(const fs::path& dir);
struct OriginalsAdded {
    size_t added = 0, known = 0; // versions that were not in the store, and those that were
    std::string error;
};
OriginalsAdded add_originals(const fs::path& store, const std::vector<fs::path>& files);
// The same from what the player picks: the downloaded archive, its unpacked folder or one regulation.bin.
OriginalsAdded add_originals(const fs::path& store, const fs::path& picked);

// Tests only: one more version counts as known.
void originals_test_known(const std::string& version, uintmax_t size, const std::string& sha256);

} // namespace mgr
