#pragma once
// Seamless Co-op updates from its author's GitHub releases. Covered by tests/coop_tests.cpp.
#include "coop.h"

#include <atomic>

namespace mgr {

struct CoopRelease {
    std::string tag;    // "v2.0.3"
    std::string url;    // the release zip on github.com
    std::string sha256; // 64 hex digits, from GitHub; a download that differs is thrown away
    uint64_t size = 0;
    long long published = 0; // unix time
};
struct CoopInstalled {
    std::string tag;          // known only when this program installed it
    long long dll_time = 0;   // ersc.dll's date, unix time
};

// What a running download or install is doing; written by the worker, read by the window.
struct CoopProgress {
    enum Stage { Download, Unpack, Backup, Copy };
    std::atomic<int> stage { Download };
    std::atomic<uint64_t> bytes { 0 };  // downloaded so far
    std::atomic<bool> cancel { false }; // set to stop a download (the program is closing)
};

// A "latest release" answer; nullopt when it has no zip with a fingerprint on github.com.
std::optional<CoopRelease> parse_coop_release(std::string_view json);
CoopInstalled coop_installed_version(const fs::path& game_dir);
// By tag when known, else by date: a dll more than a day older than the release is an old one.
bool coop_update_available(const CoopInstalled& have, const CoopRelease& latest);
std::string sha256_file(const fs::path& file); // lower-case hex, "" when it cannot be read

#ifndef EMM_OFFLINE
// Both block and return errors in Turkish for the user.
std::optional<CoopRelease> fetch_coop_release(std::string& error);
std::string download_coop_release(const CoopRelease& release, const fs::path& to, CoopProgress* progress = nullptr); // "" or why not
#endif

// Installs the zip over the game folder: the old files go to backup_dir first and come back if anything fails;
// the user's settings (password...) are written into the new ersc_settings.ini. "" or why not.
std::string install_coop_zip(const fs::path& game_dir, const fs::path& zip, const std::string& tag, const fs::path& backup_dir,
    CoopProgress* progress = nullptr);

} // namespace mgr
