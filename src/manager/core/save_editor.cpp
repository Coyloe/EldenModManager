// Basic save editor (spec/SPEC-delta-v3.md §3): runes and stats, slot copy / move. Works on a copy of the bytes and
// only hands it back after the result validates and reads back as intended.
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
        return "Böyle bir slot yok.";
    }
    if (const std::string e = validate_save(bytes); !e.empty()) {
        return "Kayıt dosyası bozuk, düzenlenemez: " + e;
    }
    slots = parse_slots(bytes);
    if (!slots[slot].active) {
        return "Slot " + std::to_string(slot + 1) + " boş.";
    }
    if (!slots[slot].intact) {
        return "Slot " + std::to_string(slot + 1) + " salt okunur: " + slots[slot].why;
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
        return "Rün en fazla 999 999 999 olabilir.";
    }
    uint32_t sum = 0;
    for (uint32_t v : stats) {
        if (v < k_min_stat || v > k_max_stat) {
            return "Statlar 1 ile 99 arasında olmalı.";
        }
        sum += v;
    }
    const uint32_t level = sum - k_level_base; // 8 stats >= 1, so sum >= 8; real characters start at 80+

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
        return "Düzenleme doğrulanamadı; hiçbir şey değişmedi.";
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
        return "Hedef slot geçersiz.";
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
        return "Kopya doğrulanamadı; hiçbir şey değişmedi.";
    }
    bytes.swap(out);
    return "";
}

std::string delete_slot(std::vector<uint8_t>& bytes, int slot)
{
    if (!validate_save(bytes).empty()) {
        return "Kayıt dosyası geçersiz; hiçbir şey değişmedi.";
    }
    std::vector<Slot> slots = parse_slots(bytes);
    if (slot < 0 || slot >= k_slots || !slots[slot].active || !slots[slot].flag) {
        return "Bu slotta karakter yok.";
    }
    // As the game's own "Delete": the profile's active byte goes to 0; the slot data stays until a new character
    // is made there, so a backup restores it.
    std::vector<uint8_t> out = bytes;
    out[slots[slot].flag] = 0;
    put_md5(out, 10);
    if (!validate_save(out).empty() || parse_slots(out)[slot].active) {
        return "Silme doğrulanamadı; hiçbir şey değişmedi.";
    }
    bytes.swap(out);
    return "";
}

std::string save_edits(const fs::path& backups, const SaveFile& save, const std::vector<uint8_t>& bytes)
{
    if (const std::string e = validate_save(bytes); !e.empty()) {
        return "Düzenlenen kayıt geçersiz, yazılmadı: " + e;
    }
    if (const std::string e = backup_save(backups, save, "editor-oncesi", false); !e.empty()) {
        return "Kaydın yedeği alınamadı, yazılmadı: " + e;
    }
    return write_save_safely(save.path, bytes);
}

} // namespace save
