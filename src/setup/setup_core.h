#pragma once
// Per-user install of the manager, no admin: %LOCALAPPDATA%\Programs\Elden Mod Manager (the manager writes manager.ini
// next to itself, so the folder must be writable), shortcuts, and an entry in Settings > Apps. Save backups in
// %APPDATA%\EldenModManager and the loader in the game folder are never touched.
#include <filesystem>
#include <string>
#include <vector>

namespace fs = std::filesystem;

namespace setup {

struct File {
    const wchar_t* name;
    const void* data;
    size_t size;
};
// The files the installer ships (besides uninstall.exe, a copy of the installer itself).
inline const wchar_t* const k_files[] = { L"EldenModManager.exe", L"dinput8.dll", L"eac_off_stub.exe", L"THIRD-PARTY-NOTICES.txt", L"uninstall.exe" };

// Checks that no target is in use, writes each file as <name>.new, then swaps them in. On failure the folder is left as
// it was and no .new file remains. Files not in the list (manager.ini) are kept, so an update keeps the settings.
std::string install_files(const fs::path& dir, const std::vector<File>& files);
// Deletes the named files and manager.ini (none when any is in use); removes dir only when nothing else is left in it.
std::string remove_files(const fs::path& dir, const std::vector<std::wstring>& names);

fs::path default_dir();
fs::path desktop_shortcut();
fs::path start_menu_shortcut();
bool create_shortcut(const fs::path& lnk, const fs::path& target); // needs COM initialized on the thread

// HKCU ...\Uninstall\EldenModManager: makes the app show up in Settings > Apps with a Kaldır button.
bool register_uninstall(const fs::path& dir, const char* version, uint64_t size_bytes);
void unregister_uninstall();

} // namespace setup
