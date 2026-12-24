#pragma once
// Programs that make their mod on the user's PC: the Item and Enemy Randomizer and the Fog Gate Randomizer. They write game files into
// their own folder and a launch file for another loader, which a run deletes first and writes last. Here that folder is a file mod, and
// the launch file says what our loader has to load with it. Covered by tests/randomizer_tests.cpp.
#include "manager/core/manager_core.h"

namespace mgr {

bool is_randomizer_program(const fs::path& file);    // by its name
fs::path randomizer_program(const fs::path& folder); // empty when the folder has none

struct RandomizerRun {
    fs::file_time_type at;        // when it was done
    std::string made_by;          // "Elden Ring Randomizer v0.13.1", "" when the file does not say
    std::vector<fs::path> dlls;   // what is loaded with it
    std::vector<fs::path> merged; // the folders of mods it was made together with
    std::string savefile;         // an Archipelago game is played on a save of its own
    std::string id;               // no two runs have the same
};
// The last finished run of the program in this folder. None before the first, after a failed one and once its options were changed.
std::optional<RandomizerRun> randomizer_run(const fs::path& folder);
std::string randomizer_run_id(const fs::path& folder); // its id, "" for none. Opens none of its files: never in the program's way
bool randomizer_is_new(const fs::path& folder);        // that run has not been taken over yet
// Takes it over: its DLLs and save file, and the mod goes on, above the other file mods.
bool use_randomizer(const fs::path& game_dir, const ModEntry& mod);
// The DLLs in its folder: those of the run on, the others off. Without a run all on: the program offers only what it finds.
bool set_randomizer_dlls(const fs::path& folder, const RandomizerRun* run);
// Other mods this run counts on that are not on in this list.
std::vector<std::string> randomizer_missing(const fs::path& folder, const RandomizerRun& run, const std::vector<ModEntry>& mods);
// Mods a run was made together with are inside its files: where those win, they are no clash. Takes them out of c. The mods concerned.
std::set<std::string> take_randomized(const std::vector<ModEntry>& mods, Conflicts& c);
// Its files were installed. known: it was there before. Until there is a run the mod stays off.
bool after_randomizer_install(const fs::path& game_dir, const std::string& name, bool known);

} // namespace mgr
