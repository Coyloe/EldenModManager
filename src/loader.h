#pragma once
#define WIN32_LEAN_AND_MEAN
#define NOMINMAX
#include <windows.h>

#include <cstdint>
#include <filesystem>
#include <map>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace fs = std::filesystem;

// --- util.cpp ---
void log_open(const fs::path& file);
// Appends the previous session's log to the history file (capped), before log_open empties it.
void log_keep_history(const fs::path& log, const fs::path& history);
void log_line(const char* fmt, ...);
std::string u8(std::wstring_view w);
std::wstring wide(std::string_view s);

// Keys keep file order inside a section (the [files] priority list depends on it).
// A line without '=' is a key with an empty value ([disabled] lists bare names).
using IniSection = std::vector<std::pair<std::string, std::string>>;
using Ini = std::map<std::string, IniSection>;
// A name in quotes ("#1 Mod" = mods\#1 Mod) is taken as it is: '#', ';', '[' and '=' would otherwise mean something else.
Ini read_ini(const fs::path& file);
std::string ini_key(const std::string& name); // the name as a line may start with it: quoted when it has to be
// "X.emm-new" / "X.emm-old": what an install that was cut off leaves in mods\. Never a mod.
bool is_install_leftover(const fs::path& p);
const std::string* ini_get(const Ini& ini, const std::string& section, const std::string& key);

// A [files] path may be any folder except the game folder, one that holds it, or mods\ itself: a line with no
// "name = " part or no folder resolves to one of those, and removing that row would delete the game.
bool is_mod_folder(const fs::path& game_dir, const fs::path& folder);

// Mod names in [disabled] are skipped, case-insensitive. Name = DLL stem or file mod folder/[files] key.
bool is_disabled(const Ini& ini, const std::string& name);
// A line "X" switches off everything named X. When a DLL mod and a file mod share a name, "X.dll" and "X/" mean one of them.
bool is_dll_disabled(const Ini& ini, const std::string& name);
bool is_folder_disabled(const Ini& ini, const std::string& name);

// The config as a co-op session sees it: [disabled_coop] takes the place of [disabled]. Without that section, co-op
// uses [disabled] too. The manager starts co-op with EMM_COOP set.
Ini coop_ini(Ini ini);

struct FileRoot {
    std::string name;
    fs::path path;
};
// [files] entries in order if any, else every folder in mods_dir alphabetically; disabled ones dropped.
std::vector<FileRoot> select_file_roots(const fs::path& game_dir, const fs::path& mods_dir, const Ini& ini);

// A separate save file name ("ER0000.cnv", from a me3 profile's savefile): letters, digits, '_', '-', '.', no path.
bool is_save_name(std::string_view name);
// [savefile] entry of the first active file mod that has one (mod name = save file name), "" if none.
std::wstring mod_save_name(const std::vector<FileRoot>& roots, const Ini& ini);
// ...\EldenRing\<id>\ER0000.sl2 (or .sl2.bak) with the file renamed to save_name (+ .bak); "" for any other path.
std::wstring redirect_save(std::wstring_view path, std::wstring_view save_name);
// A save-sized BND4 the game never wrote (USER_DATA011, the regulation copy, all zero) is renamed to <file>.blank, or
// deleted when a .blank is already kept, so the game creates a fresh save. False, and the file untouched, otherwise.
bool retire_blank_save(const fs::path& file);

struct DllModInfo {
    std::string name; // file stem
    fs::path path;
    long long order;
    bool disabled;
    bool required = false; // listed in [required]: if it fails to load the game must not start half-modded
};
// mods_dir\*.dll with techiew's rules: order from [loadorder] (name or name.dll), else mods\<name>\load.txt,
// else after the highest order. Sorted by order, then name. Disabled mods are included and flagged.
std::vector<DllModInfo> list_dll_mods(const fs::path& mods_dir, const Ini& ini);
// Applies [load_after] / [load_before] ("Mod = Other, Another") to a list already sorted by list_dll_mods, with the disabled
// mods removed. Names are DLL stems (".dll" allowed), case-insensitive; a name that is not in the list is ignored. The
// numeric order is kept as far as the rules allow: a mod that must follow a delayed one is delayed too, and mods the rules
// do not touch stay where they were. Returns false when some rules form a loop; those rules are then dropped.
bool order_by_dependencies(std::vector<DllModInfo>& mods, const Ini& ini);

// Finds the first pointer-aligned slot in [begin, begin + count) holding target, nullptr if none.
uintptr_t* find_pointer_slot(uintptr_t* begin, size_t count, uintptr_t target);

// Pattern like "e8 ?? ?? ?? ?? 48 83". Returns first match or nullptr.
uint8_t* find_pattern(uint8_t* begin, size_t size, const char* pattern);
// Scans the readable, committed memory of the game's main module.
uint8_t* scan_game(const char* pattern);
// Resolves an E8 rel32 call to its target, following one E9 jump thunk.
uint8_t* follow_call(uint8_t* call);

// Lowercase, '\' separated, no empty or "." segments: ".//Map/X.dcx" -> "map\x.dcx".
std::wstring normalize_rel(std::wstring_view path);
// Length of an archive root such as "data0:/" or "dlc01:/", 0 if the path has none.
size_t archive_prefix_len(std::wstring_view path);

// --- crash.cpp --- (pure; the handler that uses it is in crash_handler.cpp)
struct ModRange {
    char name[64]; // fixed size: read inside the crash handler, where the heap is off limits
    uintptr_t begin, end; // [begin, end) of the loaded DLL image
};
// Index of the mod blamed for a crash: the one holding the crash address, else the first one met on the stack
// (innermost frame first); -1 when no mod is involved.
int culprit(uintptr_t crash_address, const uintptr_t* frames, size_t frame_count, const ModRange* ranges, size_t range_count);

// --- crash_handler.cpp --- (dinput8 only)
// Opens its own append handle to the log and installs the filter plus the SetUnhandledExceptionFilter hook.
void install_crash_handler(const fs::path& log_file);
// A DLL mod just loaded: remember its address range for culprit(). At most 64 mods are tracked.
void crash_register(const char* name, HMODULE module);

// --- file_overrides.cpp ---
// Byte patterns from ModEngine2; tests/selftest.cpp checks them against the installed game build.
constexpr const char* VIRTUAL_TO_ARCHIVE_AOB = "e8 ?? ?? ?? ?? 48 83 7b 20 08 48 8d 4b 08 72 03 48 8b 09 4c 8b 4b 18 41 b8 05 00 00 00 4d 3b c8";
constexpr const char* AK_OPEN_AOB = "4c 89 74 24 28 48 8b 84 24 90 00 00 00 48 89 44 24 20 4c 8b ce 45 8b c4 49 8b d7 48 8b cd e8 ?? ?? ?? ?? 8b d8";
constexpr size_t AK_OPEN_CALL_OFFSET = 0x1E;
size_t build_file_index(const fs::path& game_dir, const std::vector<FileRoot>& roots);
// Before install_file_hooks: with a name, the game's save file opens under that name instead.
void set_save_name(const std::wstring& name);
void install_file_hooks();

// --- dll_mods.cpp ---
void load_dll_mods(const fs::path& mods_dir, const Ini& ini);
// DLLs in each active file mod's dll\ folder (me3 packages list them as natives), loaded at once like me3 does.
void load_file_mod_dlls(const std::vector<FileRoot>& roots);

// --- skip_logos.cpp ---
// Makes the game go from the start-up logos straight to the title screen, with a black window until the first frame.
void start_skip_logos();

// --- item_give.cpp ---
// The game's item-give function (match minus ITEM_GIVE_OFFSET) and the MapItemMan global (rip-relative at +3, 7 bytes);
// tests/selftest.cpp checks them against the installed game build.
constexpr const char* ITEM_GIVE_AOB = "8b 02 83 f8 0a";
constexpr size_t ITEM_GIVE_OFFSET = 0x52;
constexpr const char* MAP_ITEM_MAN_AOB = "48 8b 0d ?? ?? ?? ?? c7 44 24 50 ff ff ff ff";
// Finds both and starts the thread that gives the items requested in <game>\item_give\*.req.
void start_item_give(const fs::path& game_dir);
