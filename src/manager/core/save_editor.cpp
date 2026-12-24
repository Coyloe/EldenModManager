// Basic save editor (spec/SPEC-delta-v3.md §3): runes and stats, slot copy / move, characters of other files. Works on a copy
// of the bytes and only hands it back after the result validates and reads back as intended.
#include "manager/lang.h"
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

// Where a character's data holds the Steam ID of the account it was saved on: once, and again in what an older, longer save left
// behind it. The profile names the account; a file another program changed can name one there and hold a different one here.
std::vector<size_t> steam_id_places(const std::vector<uint8_t>& bytes, int slot)
{
    const uint64_t own = save_steam_id(bytes);
    const size_t data = block(slot).md5_at + 16;
    std::vector<size_t> at, other_at;
    uint64_t other = 0;
    bool several = false;
    for (size_t i = data; i + 8 <= data + k_slot_data; ++i) {
        uint64_t v;
        memcpy(&v, &bytes[i], 8);
        if (own && v == own) {
            at.push_back(i);
        } else if (v >> 32 == 0x01100001) { // how every player's account number starts
            several = several || (other && other != v);
            other = v;
            other_at.push_back(i);
        }
    }
    return !at.empty() ? at : several ? std::vector<size_t> {} : other_at;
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

std::string import_slot(std::vector<uint8_t>& bytes, const std::vector<uint8_t>& source, int from, int to)
{
    std::vector<Slot> theirs;
    if (const std::string e = editable(source, from, theirs); !e.empty()) {
        return e;
    }
    if (const std::string e = validate_save(bytes); !e.empty()) {
        return tx("Kendi kaydın bozuk; karakter eklenmedi: ", "Your own save is damaged, so no character was added: ") + e;
    }
    if (to < 0 || to >= k_slots) {
        return tx("Hedef slot geçersiz.", "Invalid target slot.");
    }
    const uint64_t id = save_steam_id(bytes);
    if (!id) {
        return tx("Kaydında Steam hesabı yazmıyor. Oyunu bir kez başlatıp kapat, sonra tekrar dene.", "Your save does not name a Steam account. Start the game once, close it and try again.");
    }
    const Block src = block(from), dst = block(to);
    uint32_t theirs_version, own_version; // of the game that wrote them; the profile is written with every save
    memcpy(&theirs_version, &source[src.md5_at + 16], 4);
    memcpy(&own_version, &bytes[k_profile + 16], 4);
    if (theirs_version > own_version) {
        return tx("Bu karakter oyunun seninkinden yeni bir sürümüyle kaydedilmiş. Oyunu güncelle, bir kez başlatıp kapat, sonra tekrar dene.",
            "This character was saved with a newer version of the game than yours. Update the game, start it once, close it and try again.");
    }
    // The game takes a character with another account's number in it for damaged.
    const auto places = steam_id_places(source, from);
    if (places.empty()) {
        return tx("Bu karakterin hangi hesaba ait olduğu bulunamadı; oyun onu açmazdı, bu yüzden eklenmedi.", "The account this character belongs to was not found in it. The game would not open it, so it was not added.");
    }
    std::vector<uint8_t> out = bytes;
    std::copy_n(source.begin() + src.md5_at, 16 + k_slot_data, out.begin() + dst.md5_at);
    for (const size_t at : places) {
        memcpy(&out[at - src.md5_at + dst.md5_at], &id, 8);
    }
    const Slot target = parse_slots(bytes)[to];
    if (!target.summary || !target.flag) {
        return tx("Kaydının karakter listesi okunamadı; hiçbir şey değişmedi.", "The character list of your save could not be read; nothing changed.");
    }
    std::copy_n(source.begin() + theirs[from].summary, k_summary_stride, out.begin() + target.summary);
    out[target.flag] = 1;
    put_md5(out, to);
    put_md5(out, 10);

    const Slot check = parse_slots(out)[to], &want = theirs[from];
    if (!validate_save(out).empty() || !check.intact || check.name != want.name || check.stats != want.stats || check.runes != want.runes
        || steam_id_places(out, to).size() != places.size() || save_steam_id(out) != id) {
        return tx("Karakter doğrulanamadı; hiçbir şey değişmedi.", "The character could not be verified; nothing changed.");
    }
    bytes.swap(out);
    return "";
}

std::vector<std::string> slot_needs(const std::vector<uint8_t>& bytes, int slot)
{
    if (bytes.size() != k_size || slot < 0 || slot >= k_slots) {
        return {};
    }
    // Behind the account number and 32 bytes for the PlayStation: 50 bytes, of which the game uses four. The others must be 0,
    // so anything there means this is not that block.
    const auto places = steam_id_places(bytes, slot);
    const size_t at = places.empty() ? 0 : places[0] + 8 + 0x20;
    if (!at || at + 50 > block(slot).md5_at + 16 + k_slot_data || std::any_of(&bytes[at] + 4, &bytes[at] + 50, [](uint8_t b) { return b != 0; })) {
        return {};
    }
    std::vector<std::string> out;
    if (bytes[at + 1]) {
        out.push_back("Shadow of the Erdtree");
    }
    if (bytes[at + 3]) {
        out.push_back("Tarnished Pack");
    }
    return out;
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
