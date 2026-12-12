#pragma once
// Seamless Co-op (Nexus 510): its settings file and its own launcher. Covered by tests/coop_tests.cpp.
#include "manager_core.h"

namespace mgr {

using CoopValues = std::map<std::string, std::string>; // ini key -> value; keys are unique across the sections

bool coop_installed(const fs::path& game_dir); // ersc_launcher.exe and SeamlessCoop\ersc.dll
fs::path coop_settings_path(const fs::path& game_dir);
CoopValues parse_coop_settings(std::string_view text);
// Replaces the value of every "key = value" line named in values; comments, order and line endings stay.
// A key the file does not have is not added (an older or newer co-op version may not know it).
std::string apply_coop_settings(std::string_view text, const CoopValues& values);
CoopValues read_coop_settings(const fs::path& game_dir);                     // empty when there is no file
bool write_coop_settings(const fs::path& game_dir, const CoopValues& values); // false: the file is unchanged
// Letters and digits, 1 to 120, and not "sl2": that would let co-op write over the normal save.
bool coop_save_extension_ok(std::string_view ext);
// Starts ersc_launcher.exe, which starts the game with co-op and exits.
bool launch_coop(const fs::path& game_dir);

} // namespace mgr
