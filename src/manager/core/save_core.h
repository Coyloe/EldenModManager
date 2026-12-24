#pragma once
// Elden Ring save file (ER0000.sl2 / .co2) layout, checks and character summaries (spec/SPEC-delta-v3.md "Save").
// Pure byte work, no file access: tests run on generated saves (tests/save_fixture.h), never on a real one.
#include <array>
#include <cstdint>
#include <filesystem>
#include <string>
#include <utility>
#include <vector>

namespace fs = std::filesystem;

namespace save {

constexpr size_t k_size = 0x1BA03D0;
constexpr int k_slots = 10;
constexpr int k_blocks = 12; // 10 slots, USER_DATA010 (profile), USER_DATA011
constexpr size_t k_slot_base = 0x300, k_slot_stride = 0x280010, k_slot_data = 0x280000;
constexpr size_t k_profile = 0x19003A0, k_profile_data = 0x60000;
constexpr size_t k_ud11 = 0x19603B0, k_ud11_data = 0x240010;
constexpr size_t k_summary_stride = 0x24C;
constexpr uint32_t k_level_base = 79; // level = sum of the 8 stats - 79

using Md5 = std::array<uint8_t, 16>;
Md5 md5(const uint8_t* data, size_t size);

// Block i: its MD5 sits in the 16 bytes at md5_at, followed by size bytes of data.
struct Block {
    size_t md5_at;
    size_t size;
};
Block block(int i);
// Rewrites the MD5 of block i from its data.
void put_md5(std::vector<uint8_t>& bytes, int i);

// "" when size, BND4 header and all 12 MD5s are right; otherwise what is wrong (in Turkish, names the block).
std::string validate_save(const std::vector<uint8_t>& bytes);
// Steam ID stored in the profile; 0 when the file is too short.
uint64_t save_steam_id(const std::vector<uint8_t>& bytes);

enum Stat { Vigor, Mind, Endurance, Strength, Dexterity, Intelligence, Faith, Arcane };
struct Slot {
    bool active = false;
    bool intact = false;  // passed the sanity check: safe to edit
    std::string why;      // !intact: reason
    std::wstring name;
    uint32_t level = 0;
    uint32_t seconds = 0; // play time
    std::array<uint32_t, 8> stats {};
    uint32_t runes = 0;
    size_t player = 0;    // file offset of PlayerGameData (0 when not found)
    size_t summary = 0;   // file offset of the profile summary (set for empty slots too)
    size_t flag = 0;      // file offset of the slot's active byte in the profile (set for empty slots too)
};
// Always 10 entries. Expects a save that passed validate_save.
std::vector<Slot> parse_slots(const std::vector<uint8_t>& bytes);

// --- save_manager.cpp --- finding, backing up and restoring saves. Roots are parameters so tests use temp folders.
struct SaveFile {
    std::wstring steam_id; // the 17-digit account folder name
    fs::path path;         // ...\ER0000.sl2 or ER0000.co2 (Seamless Coop)
    fs::file_time_type modified;
};
// root = %APPDATA%\EldenRing. Newest first.
std::vector<SaveFile> find_saves(const fs::path& root);

struct Backup {
    fs::path dir;  // <backups>\<SteamID>\<yyyy-MM-dd_HH-mm-ss>[_label]
    fs::path file; // the copy inside dir
    std::wstring steam_id;
    std::string created; // "yyyy-MM-dd HH:mm:ss.mmm", sorts by time
    std::string label;
    bool automatic = false;
    bool intact = false;    // the copy passed validate_save when it was taken
    std::string characters; // "Name 120, Name 45"
};
std::vector<uint8_t> read_bytes(const fs::path& file);
// backups = %APPDATA%\EldenModManager\save_backups. Returns "" or the reason; *out gets the new backup.
// A copy that fails validate_save is still kept, with intact = false.
std::string backup_save(const fs::path& backups, const SaveFile& save, const std::string& label, bool automatic, Backup* out = nullptr);
// The account's backups of this file type (.sl2 / .co2), newest first.
std::vector<Backup> list_backups(const fs::path& backups, const SaveFile& save);
// Temp file next to target, read back and checked, then swapped in. On any failure target is unchanged and no temp is left.
std::string write_save_safely(const fs::path& target, const std::vector<uint8_t>& bytes);
// Copies one of the account's saves over ER0000.<to_ext> beside it (normal <-> co-op). A save already there is
// backed up first as "kopya-oncesi". "" or why nothing changed.
std::string copy_save(const fs::path& backups, const SaveFile& from, const std::string& to_ext);
// Same account only; the current save is first backed up as "geri-yukleme-oncesi".
std::string restore_backup(const fs::path& backups, const Backup& backup, const SaveFile& target);
bool delete_backup(const Backup& backup, bool to_recycle_bin);
// Keeps the newest `keep` automatic backups of the file; manual ones are never touched.
void prune_auto_backups(const fs::path& backups, const SaveFile& save, size_t keep, bool to_recycle_bin);

// --- save_editor.cpp --- in-memory edits; each returns "" or the reason, and leaves bytes untouched on failure.
constexpr uint32_t k_max_runes = 999'999'999;
constexpr uint32_t k_min_stat = 1, k_max_stat = 99;
constexpr uint32_t k_min_stat_sum = k_level_base + 1; // level 1: the lowest the game has
// Runes and the 8 stats of an intact slot; level = sum - 79, written to the slot and its profile summary.
std::string set_slot_values(std::vector<uint8_t>& bytes, int slot, uint32_t runes, const std::array<uint32_t, 8>& stats);
// Slot data and summary from -> to, which becomes active; move also marks from empty. Same file = same Steam ID.
std::string copy_slot(std::vector<uint8_t>& bytes, int from, int to, bool move);
// A character of another save file, often another account's: slot from of source -> slot to, with this save's Steam ID in it.
std::string import_slot(std::vector<uint8_t>& bytes, const std::vector<uint8_t>& source, int from, int to);
// The paid content an active slot was saved with: without it the game may refuse to open the character.
std::vector<std::string> slot_needs(const std::vector<uint8_t>& bytes, int slot);
// Marks an active slot empty (the profile's active byte), as the game's own delete does.
std::string delete_slot(std::vector<uint8_t>& bytes, int slot);
// Backs up the file on disk as "editor-oncesi", then write_save_safely.
std::string save_edits(const fs::path& backups, const SaveFile& save, const std::vector<uint8_t>& bytes);

// Whose save "ER0000<ext>" is, for the save picker. The file's insides do not say, but its ending does: the game's own,
// Seamless Co-op's (coop_ext is its setting, co2 when ""), a mod named in the loader's [savefile] list (mod -> file name),
// or a well-known overhaul. "Convergence (.cnv)".
std::string save_kind(const std::string& ext, const std::string& coop_ext,
    const std::vector<std::pair<std::string, std::string>>& mod_saves);

} // namespace save
