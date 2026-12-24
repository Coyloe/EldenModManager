#pragma once
// Mods waiting in the user's Downloads folder, offered by "Add mod". Files are only listed and looked into, never changed.
// Covered by tests/help_tests.cpp.
#include "manager/core/nexus.h"

#include <atomic>

namespace mgr {

struct Downloaded {
    std::filesystem::path file;
    NexusName name; // mod 0: not a download from Nexus
    uint64_t size = 0;
    std::filesystem::file_time_type when;
};
// Whether an archive with these entries holds a mod for Elden Ring. A lone DLL can be anything: from_nexus has to vouch for it.
bool is_mod_package(const std::vector<std::wstring>& names, bool from_nexus);
// The newest archives in folder that hold a mod, at most `most`. have: the installed mods, each with its Nexus number (0: none)
// and the version the user has; what is installed already, or in a newer version, is left out.
// Only the newest 60 are looked into, and one that has not changed since is not opened again.
std::vector<Downloaded> find_downloads(const std::filesystem::path& folder, size_t most, const std::vector<NexusName>& have, const std::atomic<bool>& stop);

} // namespace mgr
