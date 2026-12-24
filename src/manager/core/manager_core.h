#pragma once
// Manager logic, no UI. Everything here is covered by tests/manager_tests.cpp.
#include "loader.h"

#include <functional>
#include <optional>
#include <set>

namespace mgr {

// Runs Windows' own tar.exe with these arguments; false on failure or after 10 minutes (the process is then killed).
bool run_tar(const std::wstring& args);

// --- archive.cpp ---
// Unpacks a zip, 7z or rar into an existing folder, whatever letters its names have. An entry that would land outside
// the folder fails the whole archive.
bool extract_archive(const fs::path& archive, const fs::path& to);
// Every entry's name, unpacked size and whether it is a folder, without unpacking; each stops it with false. False: unreadable.
bool list_archive(const fs::path& archive, const std::function<bool(const std::wstring& name, uint64_t size, bool folder)>& each);
// The room its files take once unpacked. Too low when listing takes over two seconds (some .rar files must be unpacked for it).
uint64_t unpacked_size(const fs::path& archive);
// Packs these files and folders of base into a new zip.
bool pack_zip(const fs::path& base, const std::vector<std::wstring>& names, const fs::path& zip);

// --- game.cpp ---
// "path" values of Steam's libraryfolders.vdf, unescaped.
std::vector<fs::path> parse_steam_libraries(std::string_view vdf);
// Game folder (the one holding eldenring.exe) in the first library that has it.
std::optional<fs::path> find_game_in_libraries(const std::vector<fs::path>& libraries);
// Registry Steam path -> libraryfolders.vdf -> game folder.
std::optional<fs::path> steam_dir(); // where Steam itself is
std::optional<fs::path> find_game_dir();

struct FileVersion {
    std::wstring product;
    uint64_t version = 0; // a.b.c.d, 16 bits each, comparable with <
};
std::optional<FileVersion> read_file_version(const fs::path& file);
std::string version_string(uint64_t version);
// eldenring.exe's file version -> the "App Ver." the game shows: 2.6.1.0 -> "1.16.1", 1.9.0.0 -> "1.09".
std::string game_version(uint64_t exe_version);

enum class LoaderState { Missing, Installed, Outdated, Foreign };
// Foreign = a dinput8.dll that is not ours (another mod's), never overwritten without asking.
LoaderState loader_state(const fs::path& game_dir, uint64_t bundled_version);

bool is_game_running();
// Asks every running eldenring.exe to close (WM_CLOSE to its windows, as Alt+F4 does); force ends the process.
// True when a game process was found.
bool close_game(bool force);
// "" when the file's SHA-256 is `expected` (lower-case hex); otherwise why the file must not be used.
std::string fingerprint_problem(const fs::path& file, std::string_view expected_sha256);
// Copies the dinput8.dll shipped next to the manager into the game folder.
bool install_loader(const fs::path& game_dir, const fs::path& bundled_dll);
// EAC on: start_protected_game.exe (the real EAC launcher, online, no mods). Otherwise eldenring.exe directly,
// as ModEngine2's launcher does. A broken EAC state also starts eldenring.exe.
fs::path launch_target(const fs::path& game_dir);
// process (optional) receives the started process handle; the caller closes it.
bool launch_game(const fs::path& game_dir, HANDLE* process = nullptr);

// Steam keeps HKCU\Software\Valve\Steam\ActiveProcess (pid, ActiveUser) after it exits, so the pid must still be a
// running steam.exe. name_of returns a pid's exe path, "" when no such process. Pure: tests pass a fake name_of.
bool steam_ready(uint32_t pid, uint32_t active_user, const std::function<std::wstring(uint32_t)>& name_of);
bool steam_running(); // steam_ready() on the live registry and process list
bool steam_process_up(); // steam.exe is running, signed in or not
bool steam_installed();
void open_steam();    // steam://open/main; Steam only ever started through its own protocol


// --- mods.cpp ---
// The last session in mod_loader_log.txt (see contract.h). Keys are mod names.
struct SessionLog {
    bool present = false;
    std::string started;
    std::string version;
    std::string game_version;                  // eldenring.exe file version the loader saw; "" from an older loader
    std::map<std::string, std::string> hook_failed; // hook name -> reason; file mods may not work when not empty
    std::map<std::string, std::string> loaded; // name -> ""
    std::map<std::string, std::string> failed; // name -> win32 error
    std::map<std::string, std::string> files;  // name -> files indexed
    struct Crash {
        std::string mod;     // DLL mod blamed, "" when none
        std::string module;  // file the crash address belongs to
        std::string code;    // "0xC0000005"
        std::string address;
    };
    std::optional<Crash> crash; // the game crashed in this session
};
SessionLog parse_session_log(std::string_view text);
// "0xC0000005" -> "0xC0000005 · bellek erişim hatası"; unknown codes come back as they are.
std::string crash_code_text(const std::string& code);
SessionLog read_session_log(const fs::path& game_dir);

struct PlaySession {
    SessionLog log;
    bool coop = false;
};
// Every session in the history file and the current log, newest first, at most 30.
std::vector<PlaySession> parse_session_history(std::string_view text);
std::vector<PlaySession> read_session_history(const fs::path& game_dir);
std::vector<std::string> loaded_mods(const SessionLog& log, const Ini& ini); // names of the mods that ran in that session

enum class ModKind { Dll, Files };
enum class LastSession { NotSeen, Loaded, Failed };

struct ModEntry {
    std::string name;
    ModKind kind;
    fs::path path;           // the .dll, or the file mod folder
    bool enabled;            // what the loader will do next launch
    long long order;         // DLL: load order; Files: priority, 0 wins
    size_t file_count;       // Files only
    LastSession last;
    std::string last_detail; // win32 error for Failed DLLs
    std::string savefile;    // Files: the separate save file it plays on ([savefile], e.g. "ER0000.cnv"), "" = the normal save
};
// DLL mods first (load order), then file mods (priority). A folder named like a DLL is that DLL's own folder.
std::vector<ModEntry> scan_mods(const fs::path& game_dir, const Ini& ini, const SessionLog& log);

// --- mod_config.cpp ---
// The settings files a mod ships: .ini / .toml beside its DLL (same name, or its part) or inside its folder.
std::vector<fs::path> mod_config_files(const ModEntry& mod);
// The text with "\n" line ends; nullopt when the file is missing, over 256 KiB or not plain text (UTF-16).
std::optional<std::string> read_config_text(const fs::path& file);
// Keeps the file's line ends and, on the first save, its old contents as "<name>.bak". "" or why nothing changed.
std::string write_config_text(const fs::path& file, const std::string& text);

// --- install.cpp ---
// One of several versions in a package ("Black", "White"), each a folder that would install on its own.
struct InstallOption {
    std::string name;                // the folder, as a path from the package's top: "Body / Black"
    fs::path dir;
    std::optional<fs::path> picture; // an image that comes with it
    std::set<size_t> excludes;       // options that hold one of the same files: only one of them can be on
    bool alone = false;              // DLL mods, not game files
    bool loose = false;              // the package's own top: game files lying there without a folder
};
// Something in mods\ that is no mod of its own: DLL mods look for it there by its name (a settings file, a folder with their data).
struct ModPart {
    std::string name;
    std::vector<std::string> owners; // the DLL mods it belongs to
};
struct InstallPlan {
    std::string error;    // non-empty: nothing will be installed, this is why
    ModKind kind = ModKind::Files;
    std::string name;     // mod name as scan_mods will list it
    std::vector<std::pair<fs::path, fs::path>> copies; // source -> destination
    bool exists = false;  // a destination is already there: ask before overwriting
    fs::path temp;        // extracted .zip; run_install / discard_install delete it
    fs::path source;      // folder searched for a preview image (the input folder or the extracted zip), or the image itself; empty for a .dll
    std::string files_name; // a package with a DLL and game files: the file mod its game files become
    bool game_folder = false; // copies go beside eldenring.exe (programs, launcher packs, proxy DLLs): "Harici Modlar"
    std::string savefile; // a me3 package's own save file ("ER0000.cnv"): written to [savefile] so the loader uses it
    // Programs and scripts among what would be copied (.exe, .bat, .ps1...): shown to the user before installing.
    std::vector<fs::path> programs;
    // What it shares with installed mods, shown before installing.
    bool own_regulation = false;         // brings its own regulation.bin
    std::string made_for;                // the game version that one is for ("11001000") when the installed game is another
    std::vector<std::string> clash_mods; // file mods holding one of the same files
    size_t clash_files = 0, clash_joinable = 0; // joinable: of these, what "Combine mods" can put together
    std::vector<InstallOption> options; // not empty: nothing is planned yet, choose_options must say which go in
    int nexus_mod = 0;          // the package came from Nexus Mods (its file name says so): the mod's number there
    std::string nexus_version;  // and the version of this file
    std::vector<std::string> skipped; // what else is in the package and does not go in, for the user to know
    std::vector<std::pair<fs::path, fs::path>> extras; // files a file mod gets besides its own: source -> path inside it (dll\X.dll)
    std::vector<ModPart> parts; // those of copies that are no DLL and not named like one
    bool randomizer = false;    // a program that makes the mod inside its own folder (randomizer.h)
    std::string note;         // something to tell once it is installed
    // With an error, a package that holds no mod files: what it does hold, and what it seems to be ("" when nobody knows).
    // saves: its save files; then temp stays until discard_install, so that a character can be taken from one.
    std::vector<fs::path> saves;
    std::vector<fs::path> originals; // with an error too: the game's own data files, for the store of originals.h; temp stays as well
    bool unknown = false;
    std::vector<std::string> contents; // paths of its files, the top ones first; at most 200
    size_t content_count = 0;          // all of them
    std::string looks_like, notes; // notes: its readme, a path in the package
};
// The savefile of the first .me3 profile in root or root\me3 that names a valid one, "" if none.
std::string me3_savefile(const fs::path& root);
// Input: a .dll, .exe, archive (.zip/.7z/.rar) or a folder. See spec/SPEC-gui.md "Tek tıkla kurulum kuralları".
InstallPlan plan_install(const fs::path& game_dir, const fs::path& input);
// For a user who wants a character and no mod: only the save files of the unpacked package are left in the plan (saves, error).
void keep_only_saves(InstallPlan& p); // package.cpp
// The plan for the chosen options of a plan that has them. The unpacked package goes with it; on an error it is deleted.
InstallPlan choose_options(const fs::path& game_dir, const InstallPlan& plan, const std::set<size_t>& chosen);
// Replaces existing destinations, copies, deletes the temp folder and makes sure the mod is enabled.
// With previews_dir: also saves the package's image as the mod's preview, unless it already has one.
bool run_install(const fs::path& game_dir, const InstallPlan& plan, const fs::path& previews_dir = {});
// Unpacked packages are in folders of this one, named after the process that made them.
fs::path install_temp_root();
fs::path new_install_temp();
// Deletes what installs that never finished left there (a closed or crashed manager); a running manager's folders stay.
void clean_install_temp();
// An install cut off between its two renames leaves a mod only as "X.emm-old": it gets its name back.
void restore_cut_installs(const fs::path& game_dir);

// --- preview.cpp --- mod preview images (spec/SPEC-delta-v4.md §2), decoded and written with WIC
struct Image {
    unsigned width = 0, height = 0;
    std::vector<uint8_t> bgra; // 32bpp BGRA, straight alpha, rows top-down
};
// Any WIC-readable file (PNG, JPG, BMP...), scaled down so neither side exceeds max_side.
std::optional<Image> load_image(const fs::path& file, unsigned max_side = 1024);
std::optional<Image> image_from_hbitmap(HBITMAP bitmap, unsigned max_side = 1024);
// Writes through a temp file: on failure dst is left as it was.
bool save_png(const Image& image, const fs::path& dst);
fs::path preview_path(const fs::path& previews_dir, const std::string& mod_name);
// Image in a package: a name with preview/cover/thumb/screenshot first, else the largest .png/.jpg/.jpeg.
std::optional<fs::path> pick_preview_image(const fs::path& root);
bool remove_preview(const fs::path& previews_dir, const std::string& mod_name, bool to_recycle_bin);
void discard_install(const InstallPlan& plan);
// An update of a game folder mod that is switched off (X.disabled): its files are renamed back first, so the new ones
// replace them. Returns what was renamed; sleep_again undoes it when the update fails.
std::vector<fs::path> wake_disabled(const std::vector<fs::path>& files);
void sleep_again(const std::vector<fs::path>& woken);
// Deletes the X.disabled copies left beside files that are now there again.
void drop_disabled(const std::vector<fs::path>& files);

// --- external.cpp --- mods in the game folder that this manager did not install (spec/SPEC-delta-v2.md)
enum class ExternalKind { Tool, Library, UnknownDll, Executable, ModEngine2 };
struct ExternalMod {
    std::string name;            // "OptiScaler", or the file name when unknown
    ExternalKind kind;
    std::vector<fs::path> files; // as they are now (with .disabled when off); empty for ModEngine2 entries
    bool enabled = true;
    std::string version;         // main file's version, "" when it has none
    std::string detail;          // product name / ModEngine2 path and config
    std::vector<std::string> warnings;
    bool redundant = false; // an EAC switcher: the manager's own Anti-cheat switch does the same job
};
std::vector<ExternalMod> scan_external(const fs::path& game_dir);
// The game's own files (and its reserved folders): never listed, renamed or deleted.
bool is_game_file(const fs::path& game_dir, const fs::path& p);
// Renames every file of the entry X <-> X.disabled. Not for ModEngine2 entries or plain executables.
bool set_external_enabled(const fs::path& game_dir, const ExternalMod& mod, bool enabled);
bool remove_external(const fs::path& game_dir, const ExternalMod& mod, bool to_recycle_bin);

// --- eac.cpp --- built-in EAC switch (spec/SPEC-delta-v3.md §1), same file layout as the Anti-cheat Toggler
enum class EacState { On, Off, Broken };
struct EacStatus {
    EacState state;
    std::string detail; // Broken: what is wrong and what to do
};
// Off = start_protected_game.exe is a small stub (ours or the Toggler's) and the real launcher is in .original.
EacStatus eac_state(const fs::path& game_dir);
// All or nothing: on any failure every step already done is undone. Returns "" or the reason it did not happen.
// Turning EAC on also disables our loader (dinput8.dll -> .disabled); other DLL mods are the caller's job.
std::string set_eac(const fs::path& game_dir, bool on, const fs::path& stub);
// EAC on while our loader is still in place (Steam put the real launcher back, or the loader was copied in by hand).
bool loader_active_under_eac(const fs::path& game_dir);
// Switches our loader off for that case. "" or why it is still on.
std::string turn_loader_off(const fs::path& game_dir);

// --- conflicts.cpp ---
// Normalized relative path -> enabled file mods holding it, winner (highest priority) first. Only paths in 2+ mods.
using Conflicts = std::map<std::wstring, std::vector<std::string>>;
Conflicts find_conflicts(const std::vector<ModEntry>& mods);
// One file of a file mod off/on: <mod>\rel <-> rel.disabled in a single rename. rel is relative to the mod folder.
// Returns "" or why nothing changed (target exists, file in use, not inside the mod, not a file mod).
std::string set_file_enabled(const ModEntry& mod, const fs::path& rel, bool enabled);
// The mod's switched-off files, relative to its folder and without ".disabled".
std::vector<fs::path> disabled_files(const ModEntry& mod);
// Skin files name their equipment: "bd_f_1251.partsbnd.dcx" -> "Göğüs  ·  Kadın  ·  <in-game name>" (no name part when
// the model is unknown); "" for any other file.
std::string describe_part(const fs::path& file);
// Just the in-game name of the piece ("_l" low-detail copies included); "" when the name table does not know it.
std::string equipment_name(const fs::path& file);
// Equipment slots the mod's active parts\ files replace, head to feet ("Kafa, Göğüs"); "" when none.
std::string part_slots(const ModEntry& mod);

// --- config.cpp --- (all edit game_dir\mod_loader_config.ini, keeping comments and untouched sections)
// Temp file + rename: when anything goes wrong the old file stays as it was. False then.
bool write_text(const fs::path& file, const std::string& text);
// Replaces the key lines of one section; comment lines stay; a missing section is appended, a repeated one joined.
std::string set_section_lines(std::string_view ini_text, const std::string& section, const std::vector<std::string>& lines);
bool set_enabled(const fs::path& game_dir, const ModEntry& mod, bool enabled);
// Sets one "key = value" line of a section (value "" = a bare name); nullopt removes it. Keys match ignoring case.
bool set_config_key(const fs::path& game_dir, const std::string& section, const std::string& key, const std::optional<std::string>& value);
// Drops a whole section, header included.
bool remove_config_section(const fs::path& game_dir, const std::string& section);
// The same for the co-op list only ([disabled_coop]; it starts as a copy of [disabled]).
bool set_coop_enabled(const fs::path& game_dir, const ModEntry& mod, bool enabled);
// [savefile] mod_name = savefile: the loader opens that save instead of ER0000.sl2 while the mod is on.
bool set_savefile(const fs::path& game_dir, const std::string& mod_name, const std::string& savefile);
// [part_of] entry = A|B: the DLL mods a ModPart belongs to. It is listed, updated and deleted with them.
std::vector<std::string> part_owners(const Ini& ini, const std::string& entry);
bool set_part_owners(const fs::path& game_dir, const std::string& entry, const std::vector<std::string>& owners); // none: forgotten
std::vector<fs::path> mod_parts(const fs::path& game_dir, const Ini& ini, const ModEntry& mod); // those of this mod that are there
// delta -1 = up (earlier / higher priority), +1 = down. Moves within mods of the same kind.
bool move_mod(const fs::path& game_dir, const ModEntry& mod, int delta);
// Deletes the mod's files (a DLL's own folder too) and its config entries.
bool remove_mod(const fs::path& game_dir, const ModEntry& mod, bool to_recycle_bin);
// Recycle Bin (undoable) or permanent delete.
bool delete_paths(const std::vector<fs::path>& paths, bool to_recycle_bin);
// Renames the mod on disk (a DLL with its own folder and same-named config; a file mod's folder in mods\) and its
// config entries, keeping enabled state and priority. All or nothing. Returns "" or why nothing changed.
// With previews_dir the preview image follows. The library is the caller's job (library_rename_mod).
std::string rename_mod(const fs::path& game_dir, const ModEntry& mod, const std::string& new_name, const fs::path& previews_dir = {});

// --- library.cpp --- favorites and folders, the manager's own list: nothing on disk moves.
// Mods are keyed by kind + name (case-insensitive), so "X.dll" and a file mod "X" stay apart.
struct Library {
    std::vector<std::string> folders;           // creation order, empty ones too
    std::set<std::string> favorites;            // mod keys
    std::map<std::string, std::string> members; // mod key -> folder
    std::map<std::string, std::string> notes;   // mod key -> the user's own note (may span lines)
};
Library load_library(const fs::path& file); // missing file = empty library
bool save_library(const Library& lib, const fs::path& file); // creates the parent folder
bool is_favorite(const Library& lib, const ModEntry& mod);
void toggle_favorite(Library& lib, const ModEntry& mod);
std::string folder_of(const Library& lib, const ModEntry& mod); // "" = in no folder
std::string mod_note(const Library& lib, const ModEntry& mod);   // "" = none
void set_mod_note(Library& lib, const ModEntry& mod, const std::string& text); // blank text removes the note
// Folder names are trimmed. Return "" or why nothing changed (empty, or already exists ignoring case).
std::string create_folder(Library& lib, const std::string& name);
std::string rename_folder(Library& lib, const std::string& from, const std::string& to);
void delete_folder(Library& lib, const std::string& name); // its mods end up in no folder
// "" takes the mod out of its folder; a folder that does not exist changes nothing.
void move_to_folder(Library& lib, const ModEntry& mod, const std::string& folder);
// After rename_mod / remove_mod succeeded. mod is the entry as it was before.
void library_rename_mod(Library& lib, const ModEntry& mod, const std::string& new_name);
void library_remove_mod(Library& lib, const ModEntry& mod);

} // namespace mgr
