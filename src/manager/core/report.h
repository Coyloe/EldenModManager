#pragma once
// What goes into a problem report other people will read. Covered by tests/nexus_tests.cpp.
#include "loader.h"

#include <string>
#include <utility>
#include <vector>

namespace mgr {

// The text without the Windows user folder, the account name and Steam account numbers. Letter case and slash direction do not matter.
std::string hide_user(const std::string& text, const std::wstring& profile, const std::wstring& account);
std::string hide_user(const std::string& text); // of the user running this
std::string windows_version(); // "Windows 10.0.26100"
// Writes the named texts into a new zip; every one goes through hide_user. False when it could not be written.
bool save_report(const std::filesystem::path& zip, const std::vector<std::pair<std::wstring, std::string>>& files);

} // namespace mgr
