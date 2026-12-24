// Save layout checks and slot parsing (spec/SPEC-delta-v3.md "Save"). Layout verified on real saves, read only.
#include "manager/lang.h"
#include "manager/core/save_core.h"

#include <cstring>
#include <windows.h>
#include <bcrypt.h>

namespace save {

namespace {

uint32_t u32(const std::vector<uint8_t>& b, size_t at)
{
    uint32_t v = 0;
    if (at + 4 <= b.size()) {
        memcpy(&v, &b[at], 4);
    }
    return v;
}

// UTF-16, at most 16 characters, ends at the first null.
std::wstring name_at(const std::vector<uint8_t>& b, size_t at)
{
    std::wstring s;
    for (size_t i = 0; i < 16 && at + i * 2 + 2 <= b.size(); ++i) {
        wchar_t c;
        memcpy(&c, &b[at + i * 2], 2);
        if (!c) {
            break;
        }
        s += c;
    }
    return s;
}

std::string block_name(int i)
{
    return i < k_slots ? tx("Slot ", "Slot ") + std::to_string(i + 1) : i == 10 ? tx("profil verisi (USER_DATA010)", "profile data (USER_DATA010)") : "USER_DATA011";
}

constexpr size_t k_profile_menu_len = 0x160; // from the profile block start (its MD5)
constexpr size_t k_gaitems = 0x20;            // inside slot data: version, map, 0x18 unknown bytes
constexpr uint32_t k_gaitem_count = 0x1400;

// Walks the GaItem table; its entries are 21, 16 or 8 bytes depending on the item id's top nibble.
size_t player_offset(const std::vector<uint8_t>& b, size_t data)
{
    size_t p = data + k_gaitems;
    const size_t end = data + k_slot_data;
    for (uint32_t k = 0; k < k_gaitem_count; ++k) {
        if (p + 8 > end) {
            return 0;
        }
        const uint32_t id = u32(b, p + 4);
        const uint32_t type = id & 0xF0000000;
        p += id != 0 && type == 0 ? 21 : type == 0x10000000 ? 16 : 8;
    }
    return p + 0x100 <= end ? p : 0;
}

} // namespace

Md5 md5(const uint8_t* data, size_t size)
{
    static BCRYPT_ALG_HANDLE alg = [] {
        BCRYPT_ALG_HANDLE h = nullptr;
        BCryptOpenAlgorithmProvider(&h, BCRYPT_MD5_ALGORITHM, nullptr, 0);
        return h;
    }();
    Md5 out {};
    BCryptHash(alg, nullptr, 0, (PUCHAR)data, (ULONG)size, out.data(), (ULONG)out.size());
    return out;
}

Block block(int i)
{
    if (i < k_slots) {
        return { k_slot_base + i * k_slot_stride, k_slot_data };
    }
    return i == 10 ? Block { k_profile, k_profile_data } : Block { k_ud11, k_ud11_data };
}

void put_md5(std::vector<uint8_t>& bytes, int i)
{
    const Block bl = block(i);
    const Md5 m = md5(&bytes[bl.md5_at + 16], bl.size);
    memcpy(&bytes[bl.md5_at], m.data(), m.size());
}

std::string validate_save(const std::vector<uint8_t>& bytes)
{
    if (bytes.size() != k_size) {
        return tx("Dosya boyutu beklenmedik (", "Unexpected file size (") + std::to_string(bytes.size()) + tx(" bayt); bu bir Elden Ring kaydı değil ya da başka bir sürüm.", " bytes); this is not an Elden Ring save, or it is from another version.");
    }
    if (memcmp(bytes.data(), "BND4", 4) != 0 || u32(bytes, 0x0C) != k_blocks) {
        return tx("BND4 başlığı tanınmadı.", "BND4 header not recognized.");
    }
    for (int i = 0; i < k_blocks; ++i) {
        const Block bl = block(i);
        if (md5(&bytes[bl.md5_at + 16], bl.size) != *(const Md5*)&bytes[bl.md5_at]) {
            return block_name(i) + tx(" MD5 tutmuyor: dosya bozuk ya da yarım yazılmış.", " MD5 does not match: the file is damaged or only half written.");
        }
    }
    return "";
}

uint64_t save_steam_id(const std::vector<uint8_t>& bytes)
{
    uint64_t id = 0;
    const size_t at = k_profile + 0x14;
    if (at + 8 <= bytes.size()) {
        memcpy(&id, &bytes[at], 8);
    }
    return id;
}

std::vector<Slot> parse_slots(const std::vector<uint8_t>& bytes)
{
    std::vector<Slot> out(k_slots);
    if (bytes.size() != k_size) {
        return out;
    }
    const size_t profile = k_profile; // profile offsets count from the block start, MD5 included
    const uint32_t menu = u32(bytes, profile + k_profile_menu_len);
    if (0x16E + menu + k_slots * k_summary_stride > k_profile_data) {
        return out;
    }
    for (int i = 0; i < k_slots; ++i) {
        Slot& s = out[i];
        s.flag = profile + 0x164 + menu + i;
        s.summary = profile + 0x16E + menu + i * k_summary_stride;
        s.active = bytes[s.flag] != 0;
        if (!s.active) {
            continue;
        }
        s.name = name_at(bytes, s.summary);
        s.level = u32(bytes, s.summary + 0x22);
        s.seconds = u32(bytes, s.summary + 0x26);
        s.player = player_offset(bytes, block(i).md5_at + 16);
        if (!s.player) {
            s.why = tx("Karakter verisi bulunamadı (beklenmedik oyun sürümü).", "Character data not found (unexpected game version).");
            continue;
        }
        uint32_t sum = 0;
        for (int k = 0; k < 8; ++k) {
            s.stats[k] = u32(bytes, s.player + 0x34 + k * 4);
            sum += s.stats[k];
        }
        s.runes = u32(bytes, s.player + 0x64);
        const uint32_t level = u32(bytes, s.player + 0x60);
        if (sum - k_level_base != level || level != s.level) {
            s.why = tx("Statlar ile level uyuşmuyor; yanlış yere yazmamak için salt okunur.", "Stats and level do not match; read-only so nothing is written to the wrong place.");
        } else if (name_at(bytes, s.player + 0x94) != s.name) {
            s.why = tx("Karakter adı özetle uyuşmuyor; yanlış yere yazmamak için salt okunur.", "The character name does not match the summary; read-only so nothing is written to the wrong place.");
        } else {
            s.intact = true;
        }
    }
    return out;
}

} // namespace save
