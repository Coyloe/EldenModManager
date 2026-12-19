#pragma once
// Mod profiles: named sets of switched-on mods.
#include "manager/core/manager_core.h"

namespace mgr {

struct ProfileMod {
    ModKind kind;
    std::string name;
    bool enabled;
};
struct Profile {
    std::string name;
    std::vector<ProfileMod> mods; // every mod installed when it was saved, in scan_mods order (= priority)
};
using Profiles = std::vector<Profile>;

// profiles.ini. Missing file = no profiles; nullopt = there is a file that cannot be read, so it must not be overwritten.
std::optional<Profiles> load_profiles(const fs::path& file);
bool save_profiles(const Profiles& profiles, const fs::path& file); // creates the parent folder

// Names are trimmed. Return "" or why nothing changed (empty, or already exists ignoring case).
std::string add_profile(Profiles& profiles, const std::string& name, const std::vector<ModEntry>& mods);
std::string rename_profile(Profiles& profiles, size_t index, const std::string& name);
void update_profile(Profile& profile, const std::vector<ModEntry>& mods); // overwrite with the current state

// A mod was renamed on disk: every profile that lists it follows.
void profiles_rename_mod(Profiles& profiles, ModKind kind, const std::string& old_name, const std::string& new_name);

// What applying a profile to the installed mods would do.
struct ProfilePlan {
    std::vector<ModEntry> turn_on, turn_off;
    std::vector<std::string> missing; // switched on in the profile, no longer installed: skipped
    std::vector<std::string> newer;   // installed after the profile was saved: switched off
    bool reorder = false;             // the priority of the profile's mods differs
};
ProfilePlan plan_profile(const Profile& profile, const std::vector<ModEntry>& mods); // DLL names end in ".dll"
bool profile_matches(const Profile& profile, const std::vector<ModEntry>& mods);     // the current state is this profile
// Switches mods on / off and orders them through set_enabled / move_mod. All or nothing: returns "" or why the
// config was left as it was. Missing mods are skipped. coop: the co-op switches change, not the normal ones (the
// order is one for both).
std::string apply_profile(const fs::path& game_dir, const Profile& profile, bool coop = false);

// One text file with the profiles plus favorites and folders.
bool export_profiles(const Profiles& profiles, const Library& library, const fs::path& file);
struct ImportResult {
    std::string error; // non-empty: nothing changed, this is why
    int added = 0;     // profiles added
    int renamed = 0;   // of those, given a numbered name because theirs was taken
};
// Merges: nothing already there is removed, renamed or moved to another folder.
ImportResult import_profiles(const fs::path& file, Profiles& profiles, Library& library);

} // namespace mgr
