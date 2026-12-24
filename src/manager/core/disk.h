#pragma once
// Room on the disk: what a download or an install needs and what is free, so that neither stops halfway.
// Covered by tests/help_tests.cpp.
#include "loader.h"

#include <cstdint>
#include <optional>
#include <string>

namespace mgr {

std::string size_text(uint64_t bytes); // "1.25 GB", "14.2 MB", "820 KB"
uint64_t on_disk(uint64_t bytes);      // a file takes whole blocks of the disk
uint64_t size_on_disk(const std::filesystem::path& p); // a file, or everything in a folder
// What this user can still write there; the folder need not exist yet. nullopt when Windows does not say.
std::optional<uint64_t> free_space(const std::filesystem::path& where);
bool same_drive(const std::filesystem::path& a, const std::filesystem::path& b);
// "" when need bytes fit, else which drive is short and by how much, for the user. sure: false when need is an estimate.
std::string space_error(const std::filesystem::path& where, uint64_t need, bool sure = true);
// The same before a download of size bytes, of which have are here. The least it takes: the archive, as much again unpacked
// and, on the game's drive, the installed copy. sure: false when a mod with several options could still fit.
std::string download_space_error(const std::filesystem::path& temp, const std::filesystem::path& game, uint64_t size, uint64_t have, bool& sure);

} // namespace mgr
