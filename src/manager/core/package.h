#pragma once
// What a mod package holds: which files are the game's, which folders would install on their own, what a launcher in it
// would have loaded, and what is left out. Nothing here copies or plans; install.cpp does.
#include "manager/core/manager_core.h"

namespace mgr {

using FileList = std::vector<std::pair<fs::path, fs::path>>; // where a file is -> its path inside the mod

std::wstring lower(const fs::path& p);
std::vector<fs::directory_entry> entries(const fs::path& dir); // sorted by name; empty when it cannot be read

bool is_loader_dll(const fs::path& p);   // dinput8.dll: a mod loader, never installed
bool is_proxy_dll(const fs::path& p);    // dxgi.dll, winmm.dll...: works only beside eldenring.exe
bool is_mod_dll(const fs::path& p);      // any other .dll, a launcher's own ones (modengine2.dll, lua.dll...) aside
bool is_archive(const fs::path& p);
bool is_note(const fs::path& p);         // readmes and screenshots stay in the package
bool is_side_note(const fs::path& p);    // the same, with licences, shortcuts and the like: not worth telling about
bool is_game_marker(const fs::directory_entry& e); // parts\, chr\, regulation.bin...: the folder holding it is a file mod
bool is_rare_marker(const fs::directory_entry& e); // movie\, font\...: only when nothing else in the package decides
bool is_text_folder(const fs::directory_entry& e); // engus\item.msgbnd.dcx: a folder of msg\ without its msg\ .
bool has_me2_folder(const fs::path& dir); // mod\ with something to install in it
bool has_mod_dll(const fs::path& dir);
// "bd_f_0000.partsbnd.dcx" belongs in parts\: the folder of a bare game file, nullptr when its name does not say.
const wchar_t* folder_for(const fs::directory_entry& e);

// The game files of a folder that would install as a file mod. Empty: it is none.
FileList game_files(const fs::path& dir);
// The folders below root that would each install on their own, and root itself for game files lying loose in it.
// excludes: those bringing one of the same files.
std::vector<InstallOption> find_options(const fs::path& root);
// DLLs that the package's launcher (ModEngine2, me3) would load, with their settings -> dll\X.dll, where our loader looks
// for a file mod's DLLs.
FileList launched_dlls(const fs::path& root);
// Other mods and archives that are in the package besides the folders that go in (used), as the user would name them.
// root itself in used: it goes in whole, so only folders that are not the game's own are meant.
std::vector<std::string> left_out(const fs::path& root, const std::vector<fs::path>& used);
// Which of these file or folder names (lower case) a DLL holds as text: it looks for those itself.
std::set<std::wstring> names_in_dll(const fs::path& dll, const std::set<std::wstring>& names);
// The quoted values of a line of a launch file (TOML), each with its key: path = 'C:\x'. An item of a list has none.
std::vector<std::pair<std::string, std::string>> quoted_values(const std::string& line);
// A package without mod files: its contents, its save files, and what they say it is.
void describe_unknown(const fs::path& root, InstallPlan& p);

// Folders this app makes inside an unpacked package; no part of it.
inline constexpr wchar_t k_staged[] = L"~staged", k_inner[] = L"~inner";

} // namespace mgr
