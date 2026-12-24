#pragma once
// Generates a complete fake ER0000.sl2 in memory with the real layout (spec/SPEC-delta-v3.md "Save").
// Never a copy of a real save: every byte that matters is written here.
#include "manager/core/save_core.h"

#include <cstring>

struct FakeChar {
    const wchar_t* name = nullptr; // nullptr = empty slot
    std::array<uint32_t, 8> stats {};
    uint32_t runes = 0;
    uint32_t seconds = 0;
};

inline void put_u32(std::vector<uint8_t>& b, size_t at, uint32_t v) { memcpy(&b[at], &v, 4); }
inline void put_u64(std::vector<uint8_t>& b, size_t at, uint64_t v) { memcpy(&b[at], &v, 8); }
inline void put_name(std::vector<uint8_t>& b, size_t at, const wchar_t* s) { memcpy(&b[at], s, wcslen(s) * 2); }

inline uint32_t level_of(const std::array<uint32_t, 8>& stats)
{
    uint32_t sum = 0;
    for (uint32_t s : stats) {
        sum += s;
    }
    return sum - save::k_level_base;
}

constexpr uint32_t k_fake_menu_len = 0x1800;
constexpr uint32_t k_fake_version = 0xC4;
constexpr size_t k_fake_id_at = 0x216282; // of the account number in a slot's data; real ones are not aligned either

inline size_t fake_summary_at(int slot)
{
    return save::k_profile + 0x16E + k_fake_menu_len + slot * save::k_summary_stride;
}

// GaItems of all three lengths in turn (21-byte weapons, 16-byte armor, 8-byte goods / empty), then PlayerGameData.
inline size_t write_slot(std::vector<uint8_t>& b, int slot, const FakeChar& c)
{
    const size_t data = save::k_slot_base + slot * save::k_slot_stride + 16;
    put_u32(b, data, k_fake_version);
    size_t p = data + 0x20;
    for (uint32_t k = 0; k < 0x1400; ++k) {
        const uint32_t kind = k % 4;
        const uint32_t id = kind == 0 ? 0x00100000 + k : kind == 1 ? 0x10000000 | k : kind == 2 ? 0 : 0x40000000 | k;
        put_u32(b, p, id ? 0x80000000 | k : 0);
        put_u32(b, p + 4, id);
        p += kind == 0 ? 21 : kind == 1 ? 16 : 8;
    }
    for (int s = 0; s < 8; ++s) {
        put_u32(b, p + 0x34 + s * 4, c.stats[s]);
    }
    put_u32(b, p + 0x60, level_of(c.stats));
    put_u32(b, p + 0x64, c.runes);
    put_name(b, p + 0x94, c.name);
    return p;
}

inline std::vector<uint8_t> fake_save(uint64_t steam_id, const std::vector<FakeChar>& chars)
{
    std::vector<uint8_t> b(save::k_size);
    memcpy(b.data(), "BND4", 4);
    put_u32(b, 0x0C, save::k_blocks);
    const size_t profile = save::k_profile; // offsets count from the block start, MD5 included
    put_u32(b, profile + 0x10, k_fake_version);
    put_u64(b, profile + 0x14, steam_id);
    put_u32(b, profile + 0x160, k_fake_menu_len);
    for (int i = 0; i < save::k_slots && i < (int)chars.size(); ++i) {
        if (!chars[i].name) {
            continue;
        }
        b[profile + 0x164 + k_fake_menu_len + i] = 1;
        write_slot(b, i, chars[i]);
        put_u64(b, save::k_slot_base + i * save::k_slot_stride + 16 + k_fake_id_at, steam_id);
        const size_t sum = fake_summary_at(i);
        put_name(b, sum, chars[i].name);
        put_u32(b, sum + 0x22, level_of(chars[i].stats));
        put_u32(b, sum + 0x26, chars[i].seconds);
    }
    for (int i = 0; i < save::k_blocks; ++i) {
        save::put_md5(b, i);
    }
    return b;
}

// Ten characters, slot 5 (index 4) empty; stats differ per slot so a wrong offset shows.
inline std::vector<FakeChar> fake_chars()
{
    static const wchar_t* names[] = { L"Tarnished", L"Melina", L"Ranni", L"Blaidd", nullptr, L"Rennala", L"Malenia", L"Radahn", L"Godrick", L"Morgott" };
    std::vector<FakeChar> out;
    for (uint32_t i = 0; i < 10; ++i) {
        FakeChar c;
        c.name = names[i];
        c.stats = { 10 + i, 11 + i, 12 + i, 13 + i, 14 + i, 9 + i, 8 + i, 7 + i };
        c.runes = 1000 * i + 7;
        c.seconds = 3600 * i + 125;
        out.push_back(c);
    }
    return out;
}
