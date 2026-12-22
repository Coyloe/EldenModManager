// Basic save editor (spec/SPEC-delta-v3.md §3): runes and stats, slot copy / move. Works on a copy of the bytes and
// only hands it back after the result validates and reads back as intended.
#include "lang.h"
#include "manager/core/save_core.h"

#include <algorithm>
#include <cstring>

namespace save {

namespace {

void put32(std::vector<uint8_t>& b, size_t at, uint32_t v)
{
    memcpy(&b[at], &v, 4);
}

// The save must be valid and the slot an intact character: never write into data we could not make sense of.
std::string editable(const std::vector<uint8_t>& bytes, int slot, std::vector<Slot>& slots)
{
    if (slot < 0 || slot >= k_slots) {
        return tx("Böyle bir slot yok.", "There is no such slot.");
    }
    if (const std::string e = validate_save(bytes); !e.empty()) {
        return tx("Kayıt dosyası bozuk, düzenlenemez: ", "The save file is damaged and cannot be edited: ") + e;
    }
    slots = parse_slots(bytes);
    if (!slots[slot].active) {
        return tx("Slot ", "Slot ") + std::to_string(slot + 1) + tx(" boş.", " is empty.");
    }
    if (!slots[slot].intact) {
        return tx("Slot ", "Slot ") + std::to_string(slot + 1) + tx(" salt okunur: ", " is read-only: ") + slots[slot].why;
    }
    return "";
}

} // namespace

std::string set_slot_values(std::vector<uint8_t>& bytes, int slot, uint32_t runes, const std::array<uint32_t, 8>& stats)
{
    std::vector<Slot> slots;
    if (const std::string e = editable(bytes, slot, slots); !e.empty()) {
        return e;
    }
    if (runes > k_max_runes) {
        return tx("Rün en fazla 999 999 999 olabilir.", "Runes can be at most 999 999 999.");
    }
    uint32_t sum = 0;
    for (uint32_t v : stats) {
        if (v < k_min_stat || v > k_max_stat) {
            return tx("Statlar 1 ile 99 arasında olmalı.", "Stats must be between 1 and 99.");
        }
        sum += v;
    }
    if (sum < k_min_stat_sum) {
        return tx("Statların toplamı en az 80 olmalı (level 1).", "The stats must add up to at least 80 (level 1).");
    }
    const uint32_t level = sum - k_level_base;

    const Slot& s = slots[slot];
    std::vector<uint8_t> out = bytes;
    for (int k = 0; k < 8; ++k) {
        put32(out, s.player + 0x34 + k * 4, stats[k]);
    }
    put32(out, s.player + 0x60, level);
    put32(out, s.player + 0x64, runes);
    put32(out, s.summary + 0x22, level);
    put_md5(out, slot);
    put_md5(out, 10);

    const Slot check = parse_slots(out)[slot];
    if (!validate_save(out).empty() || !check.intact || check.stats != stats || check.runes != runes || check.level != level) {
        return tx("Düzenleme doğrulanamadı; hiçbir şey değişmedi.", "The edit could not be verified; nothing changed.");
    }
    bytes.swap(out);
    return "";
}

std::string copy_slot(std::vector<uint8_t>& bytes, int from, int to, bool move)
{
    std::vector<Slot> slots;
    if (const std::string e = editable(bytes, from, slots); !e.empty()) {
        return e;
    }
    if (to < 0 || to >= k_slots || to == from) {
        return tx("Hedef slot geçersiz.", "Invalid target slot.");
    }
    std::vector<uint8_t> out = bytes;
    const Block src = block(from), dst = block(to);
    std::copy_n(bytes.begin() + src.md5_at, 16 + k_slot_data, out.begin() + dst.md5_at); // data and its MD5
    std::copy_n(bytes.begin() + slots[from].summary, k_summary_stride, out.begin() + slots[to].summary);
    out[slots[to].flag] = 1;
    if (move) {
        out[slots[from].flag] = 0;
    }
    put_md5(out, 10);

    const auto check = parse_slots(out);
    if (!validate_save(out).empty() || !check[to].intact || check[to].name != slots[from].name || check[from].active == move) {
        return tx("Kopya doğrulanamadı; hiçbir şey değişmedi.", "The copy could not be verified; nothing changed.");
    }
    bytes.swap(out);
    return "";
}

std::string delete_slot(std::vector<uint8_t>& bytes, int slot)
{
    if (!validate_save(bytes).empty()) {
        return tx("Kayıt dosyası geçersiz; hiçbir şey değişmedi.", "Invalid save file; nothing changed.");
    }
    std::vector<Slot> slots = parse_slots(bytes);
    if (slot < 0 || slot >= k_slots || !slots[slot].active || !slots[slot].flag) {
        return tx("Bu slotta karakter yok.", "There is no character in this slot.");
    }
    // As the game's own "Delete": the profile's active byte goes to 0; the slot data stays until a new character
    // is made there, so a backup restores it.
    std::vector<uint8_t> out = bytes;
    out[slots[slot].flag] = 0;
    put_md5(out, 10);
    if (!validate_save(out).empty() || parse_slots(out)[slot].active) {
        return tx("Silme doğrulanamadı; hiçbir şey değişmedi.", "The deletion could not be verified; nothing changed.");
    }
    bytes.swap(out);
    return "";
}

std::string save_edits(const fs::path& backups, const SaveFile& save, const std::vector<uint8_t>& bytes)
{
    if (const std::string e = validate_save(bytes); !e.empty()) {
        return tx("Düzenlenen kayıt geçersiz, yazılmadı: ", "The edited save is invalid and was not written: ") + e;
    }
    if (const std::string e = backup_save(backups, save, "editor-oncesi", false); !e.empty()) {
        return tx("Kaydın yedeği alınamadı, yazılmadı: ", "Could not back up the save, so nothing was written: ") + e;
    }
    return write_save_safely(save.path, bytes);
}

} // namespace save
