// Save editor (spec/SPEC-delta-v3.md §3) on generated saves. Never reads or writes a real save.
#include "check.h"
#include "save_fixture.h"

using namespace save;

namespace {

void write_file(const fs::path& p, const std::vector<uint8_t>& b)
{
    fs::create_directories(p.parent_path());
    std::ofstream(p, std::ios::binary).write((const char*)b.data(), (std::streamsize)b.size());
}

bool in(size_t at, size_t from, size_t size)
{
    return at >= from && at < from + size;
}

const std::array<uint32_t, 8> k_new_stats = { 40, 20, 30, 50, 60, 9, 10, 11 }; // sum 230: level 151

void test_edit_changes_only_the_expected_bytes()
{
    const auto before = fake_save(1, fake_chars());
    const Slot s = parse_slots(before)[3];
    auto after = before;
    CHECK(set_slot_values(after, 3, 123456, k_new_stats).empty());

    size_t changed = 0;
    for (size_t i = 0; i < after.size(); ++i) {
        if (after[i] == before[i]) {
            continue;
        }
        ++changed;
        const bool allowed = in(i, s.player + 0x34, 32) || in(i, s.player + 0x60, 8) || in(i, s.summary + 0x22, 4)
            || in(i, block(3).md5_at, 16) || in(i, block(10).md5_at, 16);
        if (!allowed) {
            printf("unexpected change at 0x%zX\n", i);
            CHECK(allowed);
            break;
        }
    }
    CHECK(changed > 0);
    CHECK(validate_save(after).empty());
    const Slot e = parse_slots(after)[3];
    CHECK(e.intact && e.stats == k_new_stats && e.runes == 123456 && e.level == 151);
    CHECK(parse_slots(after)[2].stats == parse_slots(before)[2].stats);
}

void test_bad_edits_are_refused_and_change_nothing()
{
    const auto original = fake_save(1, fake_chars());
    auto b = original;
    auto low = k_new_stats;
    low[0] = 0;
    auto high = k_new_stats;
    high[7] = 100;
    CHECK(!set_slot_values(b, 3, 5, low).empty());
    CHECK(!set_slot_values(b, 3, 5, high).empty());
    CHECK(!set_slot_values(b, 3, k_max_runes + 1, k_new_stats).empty());
    CHECK(!set_slot_values(b, 4, 5, k_new_stats).empty());  // empty slot
    CHECK(!set_slot_values(b, 10, 5, k_new_stats).empty()); // no such slot
    CHECK(set_slot_values(b, 3, k_max_runes, k_new_stats).empty());
    b = original;

    put_u32(b, parse_slots(b)[2].player + 0x34, 50); // read-only slot: sum - 79 != level
    put_md5(b, 2);
    const auto read_only = b;
    CHECK(!set_slot_values(b, 2, 5, k_new_stats).empty());
    CHECK(b == read_only);

    b = original;
    b[block(5).md5_at + 64] ^= 1; // corrupt file
    const auto corrupt = b;
    CHECK(!set_slot_values(b, 3, 5, k_new_stats).empty());
    CHECK(b == corrupt);
}

void test_copy_and_move_slots()
{
    const auto original = fake_save(1, fake_chars());
    const auto slots = parse_slots(original);
    auto b = original;
    CHECK(copy_slot(b, 0, 4, false).empty()); // into the empty slot 5
    CHECK(validate_save(b).empty());
    auto now = parse_slots(b);
    CHECK(now[4].active && now[4].intact && now[4].name == slots[0].name && now[4].stats == slots[0].stats);
    CHECK(std::equal(b.begin() + block(4).md5_at, b.begin() + block(4).md5_at + 16 + k_slot_data, original.begin() + block(0).md5_at));
    CHECK(std::equal(b.begin() + now[4].summary, b.begin() + now[4].summary + k_summary_stride, original.begin() + slots[0].summary));
    CHECK(now[0].active && std::equal(b.begin() + block(0).md5_at, b.begin() + block(1).md5_at, original.begin() + block(0).md5_at));

    b = original;
    CHECK(copy_slot(b, 1, 4, true).empty());
    now = parse_slots(b);
    CHECK(!now[1].active && now[4].active && now[4].name == slots[1].name);
    CHECK(validate_save(b).empty());

    b = original;
    CHECK(!copy_slot(b, 2, 2, false).empty());
    CHECK(!copy_slot(b, 4, 2, false).empty()); // empty source
    CHECK(!copy_slot(b, 0, 10, false).empty());
    put_u32(b, slots[6].player + 0x60, 1); // read-only source
    put_md5(b, 6);
    const auto read_only = b;
    CHECK(!copy_slot(b, 6, 4, false).empty());
    CHECK(b == read_only);
}

size_t in_slot(int slot, size_t at) { return block(slot).md5_at + 16 + at; }

void test_import_from_another_account()
{
    constexpr uint64_t k_mine = 76561198000000001ull, k_theirs = 76561198000000777ull;
    const auto mine = fake_save(k_mine, fake_chars());
    std::vector<FakeChar> others(3);
    others[2] = { L"Hoarah Loux", { 60, 20, 50, 80, 14, 9, 8, 7 }, 123456, 7200 };
    auto theirs = fake_save(k_theirs, others);
    put_u64(theirs, in_slot(2, k_fake_id_at + 0x1CE0), k_theirs); // left there by a longer save, as in real files
    theirs[in_slot(2, k_fake_id_at + 0x28 + 1)] = 1;              // has the DLC
    put_md5(theirs, 2);
    CHECK((slot_needs(theirs, 2) == std::vector<std::string> { "Shadow of the Erdtree" }) && slot_needs(mine, 0).empty() && slot_needs(theirs, 10).empty());

    auto b = mine;
    CHECK(import_slot(b, theirs, 2, 4).empty() && validate_save(b).empty());
    const Slot s = parse_slots(b)[4], was = parse_slots(theirs)[2];
    CHECK(s.active && s.intact && s.name == L"Hoarah Loux" && s.stats == was.stats && s.level == was.level && s.runes == 123456 && s.seconds == 7200);
    CHECK((slot_needs(b, 4) == std::vector<std::string> { "Shadow of the Erdtree" }));
    // The account number is the only thing in the character that differs, and it is now this save's.
    const size_t from = in_slot(2, 0), to = in_slot(4, 0);
    size_t differ = 0;
    for (size_t i = 0; i < k_slot_data; ++i) {
        const bool id = in(i, k_fake_id_at, 8) || in(i, k_fake_id_at + 0x1CE0, 8);
        differ += !id && b[to + i] != theirs[from + i];
    }
    CHECK(differ == 0 && save_steam_id(b) == k_mine);
    CHECK(memcmp(&b[in_slot(4, k_fake_id_at)], &k_mine, 8) == 0 && memcmp(&b[in_slot(4, k_fake_id_at + 0x1CE0)], &k_mine, 8) == 0);
    // Nothing else in the save changed: its other characters, their list entries and the rest.
    differ = 0;
    for (size_t i = 0; i < b.size(); ++i) {
        differ += b[i] != mine[i] && !in(i, block(4).md5_at, 16 + k_slot_data) && !in(i, s.summary, k_summary_stride) && i != s.flag && !in(i, block(10).md5_at, 16);
    }
    CHECK(differ == 0);

    // Over another character, and from a file whose profile names a different account than its character does.
    b = mine;
    CHECK(import_slot(b, theirs, 2, 0).empty() && parse_slots(b)[0].name == L"Hoarah Loux");
    auto patched = theirs;
    put_u64(patched, k_profile + 0x14, 0);
    put_md5(patched, 10);
    b = mine;
    CHECK(import_slot(b, patched, 2, 4).empty() && memcmp(&b[in_slot(4, k_fake_id_at)], &k_mine, 8) == 0);
}

void test_bad_imports_change_nothing()
{
    const auto mine = fake_save(76561198000000001ull, fake_chars()), theirs = fake_save(76561198000000777ull, fake_chars());
    const auto refused = [&](const std::vector<uint8_t>& own, const std::vector<uint8_t>& source, int from, int to) {
        auto b = own;
        return !import_slot(b, source, from, to).empty() && b == own;
    };
    CHECK(refused(mine, theirs, 4, 4)); // no character there
    CHECK(refused(mine, theirs, 0, 10) && refused(mine, theirs, 0, -1) && refused(mine, theirs, 10, 4) && refused(mine, {}, 0, 4) && refused({}, theirs, 0, 4));
    auto bad = theirs;
    bad[in_slot(0, 5000)] ^= 1; // damaged
    CHECK(refused(mine, bad, 0, 4) && refused(bad, theirs, 0, 4));
    bad = theirs;
    put_u32(bad, in_slot(0, 0), k_fake_version + 1); // saved with a newer game
    put_md5(bad, 0);
    CHECK(refused(mine, bad, 0, 4));
    bad = theirs;
    put_u64(bad, in_slot(0, k_fake_id_at), 0); // whose it is cannot be found
    put_md5(bad, 0);
    CHECK(refused(mine, bad, 0, 4));
    bad = mine;
    put_u64(bad, k_profile + 0x14, 0); // a save that belongs to nobody yet
    put_md5(bad, 10);
    CHECK(refused(bad, theirs, 0, 4));
}

void test_delete_slot()
{
    const auto original = fake_save(1, fake_chars());
    auto b = original;
    CHECK(delete_slot(b, 1).empty());
    CHECK(validate_save(b).empty());
    const auto now = parse_slots(b);
    CHECK(!now[1].active && now[0].active);
    CHECK(!delete_slot(b, 1).empty()); // already empty
    CHECK(!delete_slot(b, 10).empty());
    const auto before = b;
    CHECK(!delete_slot(b, 4).empty()); // never had a character
    CHECK(b == before);
}

void test_save_edits_backs_up_then_writes()
{
    const fs::path root = fresh_dir(L"save_edits"), backups = root / L"backups";
    const auto original = fake_save(76561190000000001ull, fake_chars());
    write_file(root / L"EldenRing" / L"76561190000000001" / L"ER0000.sl2", original);
    const SaveFile s = find_saves(root / L"EldenRing").at(0);

    auto edited = original;
    CHECK(set_slot_values(edited, 0, 777, k_new_stats).empty());
    CHECK(save_edits(backups, s, edited).empty());
    const auto on_disk = read_bytes(s.path);
    CHECK(on_disk == edited && parse_slots(on_disk)[0].runes == 777);
    const auto list = list_backups(backups, s);
    CHECK(list.size() == 1 && list[0].label == "editor-oncesi" && read_bytes(list[0].file) == original);

    auto bad = edited;
    bad[block(1).md5_at + 40] ^= 1;
    CHECK(!save_edits(backups, s, bad).empty());
    CHECK(read_bytes(s.path) == edited);
    CHECK(list_backups(backups, s).size() == 1); // refused before backing up
}

} // namespace

void run_save_editor_tests()
{
    test_edit_changes_only_the_expected_bytes();
    test_bad_edits_are_refused_and_change_nothing();
    test_copy_and_move_slots();
    test_import_from_another_account();
    test_bad_imports_change_nothing();
    test_delete_slot();
    test_save_edits_backs_up_then_writes();
}
