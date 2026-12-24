#pragma once
// Why Windows did not load a DLL mod, in plain words, and what the user can do about it. Covered by tests/help_tests.cpp.
#include "manager/core/manager_core.h"

namespace mgr {

// The DLLs a 64-bit DLL asks Windows for while it loads (its import table); empty for anything else.
std::vector<std::string> dll_imports(const fs::path& dll);
// Where Windows looks for them when the game loads a mod, after the mod's own folder.
std::vector<fs::path> dll_places(const fs::path& game_dir);
// What the DLL needs, itself or through a DLL beside it, that is neither beside it nor in one of these places.
std::vector<std::string> missing_dlls(const fs::path& dll, const std::vector<fs::path>& places);

struct LoadHelp {
    std::string what;     // the error in plain words; "" when the code is not one we know
    std::string todo;     // always something
    bool runtime = false; // Microsoft's Visual C++ package brings what is missing
};
// code: the Windows error the loader wrote ("126"); missing: missing_dlls of the mod's files.
LoadHelp load_help(const std::string& code, const std::vector<std::string>& missing);

// The help for a mod that failed in the last session; reads its DLL files.
LoadHelp load_help(const ModEntry& mod, const fs::path& game_dir);

} // namespace mgr
