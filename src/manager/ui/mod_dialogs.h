#pragma once
// Shared by mod_list.cpp (the list and its menus) and mod_dialogs.cpp (the popups those menus open).
#include "app_state.h"

#include <set>

extern std::set<std::string> closed_folders; // folders closed this session; the others are open

enum class Ask { RenameMod, NewFolder, RenameFolder, DeleteMod, DeleteFolder };
void ask(Ask what, const mgr::ModEntry& mod, const std::string& folder = {}); // opens that popup
void save_library();                                                          // g.library -> library.ini
void after_change(bool ok, const char* what);                                 // message on failure, then rescan
