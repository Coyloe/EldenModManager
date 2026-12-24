#pragma once
// Mod update checks: a mod can be linked to a GitHub repository; its latest release tag is compared with the version
// the user has. Nothing else is sent: only "api.github.com/repos/<owner>/<repo>/releases/latest" is asked for.
#include "manager_version.h"
#include "manager/core/manager_core.h"

#include <map>
#include <string>
#include <string_view>

namespace mgr {

// This build of the manager; compared with the newest release tag of its own repository.
inline constexpr const char* k_manager_version = MANAGER_VERSION_STR;

struct ModSource {
    std::string repo;   // "owner/repo" on GitHub, or "nexus:510"
    std::string known;  // the version the user has installed (a release tag, "v1.2")
    std::string latest; // the newest tag seen at the last check, "" before the first one
    long long checked = 0; // unix time of the last successful check
};
using Sources = std::map<std::string, ModSource>; // source_key -> source

std::string source_key(ModKind kind, const std::string& name); // "d:name" / "f:name", lower case
// "https://github.com/owner/repo/releases/..." or "github.com/owner/repo" or "owner/repo" -> "owner/repo"; "" when it is none.
std::string parse_github_repo(const std::string& text);
// Any page a mod can be linked to: a Nexus Mods page as "nexus:510", else what parse_github_repo gives.
std::string parse_mod_link(const std::string& text);
int nexus_mod_of(const std::string& repo); // "nexus:510" -> 510, 0 for a GitHub one
std::wstring mod_link_page(const std::string& repo, bool download = false);
// The "tag_name" of a GitHub release answer; "" when there is none.
std::string parse_latest_tag(std::string_view json);
// Tags compared without a leading v/V and surrounding spaces ("v1.2" == "1.2").
bool same_version(const std::string& a, const std::string& b);
// "v1.7.0" is newer than "1.6.0": the numbers compared one by one; a tag without numbers is never newer.
bool tag_is_newer(const std::string& tag, const std::string& current);
// Which of a mod's variants a version is of, from the words before its number: "Progression-3.7.2" -> "progression".
// "" for the usual ones, also "v1.2" and "Beta 3".
std::string version_variant(const std::string& version);
bool update_available(const ModSource& s); // a latest tag is known and differs from the version the user has

Sources load_sources(const fs::path& file);
bool save_sources(const fs::path& file, const Sources& s);
void rename_source(Sources& s, ModKind kind, const std::string& old_name, const std::string& new_name);

#ifndef EMM_OFFLINE
// Asks GitHub (blocking, a few seconds at most). Returns the tag, or "" with the reason in error (Turkish, for the user).
std::string fetch_latest_tag(const std::string& repo, std::string& error);
#endif

} // namespace mgr
