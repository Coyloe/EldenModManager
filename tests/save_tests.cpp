// Save format (spec/SPEC-delta-v3.md "Save") on generated saves. Never reads or writes a real save.
#include "check.h"
#include "save_fixture.h"

using namespace save;

namespace {

std::string hex(const Md5& m)
{
    std::string s;
    char buf[3];
    for (uint8_t v : m) {
        snprintf(buf, sizeof(buf), "%02x", v);
        s += buf;
    }
    return s;
}

std::string md5_of(const char* text)
{
    return hex(md5((const uint8_t*)text, strlen(text)));
}

void test_md5_rfc1321_vectors()
{
    CHECK(md5_of("") == "d41d8cd98f00b204e9800998ecf8427e");
    CHECK(md5_of("abc") == "900150983cd24fb0d6963f7d28e17f72");
    CHECK(md5_of("message digest") == "f96b697d7cb7938d525a2f31aaf161d0");
}

void test_blocks_tile_the_file()
{
    size_t at = k_slot_base;
    for (int i = 0; i < k_blocks; ++i) {
        CHECK(block(i).md5_at == at);
        at += 16 + block(i).size;
    }
    CHECK(at == k_size);
    CHECK(block(10).md5_at == k_profile && block(11).md5_at == k_ud11);
}

void test_fake_save_validates_and_parses()
{
    const auto chars = fake_chars();
    const auto b = fake_save(76561190000000001ull, chars);
    CHECK(validate_save(b).empty());
    CHECK(save_steam_id(b) == 76561190000000001ull);

    const auto slots = parse_slots(b);
    CHECK(slots.size() == 10);
    CHECK(!slots[4].active);
    for (int i : { 0, 1, 3, 9 }) {
        const Slot& s = slots[i];
        CHECK(s.active && s.intact);
        CHECK(s.name == chars[i].name);
        CHECK(s.stats == chars[i].stats);
        CHECK(s.level == level_of(chars[i].stats));
        CHECK(s.runes == chars[i].runes);
        CHECK(s.seconds == chars[i].seconds);
        CHECK(s.summary == fake_summary_at(i));
    }
    // PlayerGameData lies after 0x1400 GaItems of mixed length: 1280 * (21 + 16 + 8 + 8) bytes.
    CHECK(slots[0].player == k_slot_base + 16 + 0x20 + 1280 * 53);
}

void test_a_wrong_md5_names_the_block()
{
    auto b = fake_save(1, fake_chars());
    b[block(3).md5_at + 16 + 100] ^= 1; // slot 4 data
    const std::string e = validate_save(b);
    CHECK(e.find("Slot 4") != std::string::npos);

    b = fake_save(1, fake_chars());
    b[k_profile + 16 + 0x200] ^= 1;
    CHECK(validate_save(b).find("profil") != std::string::npos);
}

void test_wrong_size_or_header_is_rejected()
{
    auto b = fake_save(1, fake_chars());
    b.pop_back();
    CHECK(!validate_save(b).empty());
    b = fake_save(1, fake_chars());
    b[0] = 'X';
    CHECK(!validate_save(b).empty());
    CHECK(!validate_save({}).empty());
}

void test_slot_failing_the_sanity_check_is_read_only()
{
    auto b = fake_save(1, fake_chars());
    const size_t player = parse_slots(b)[2].player;
    put_u32(b, player + 0x34, 50); // vigor changed, level not: sum - 79 != level
    put_md5(b, 2);
    CHECK(validate_save(b).empty()); // MD5s fine, the content is not
    auto slots = parse_slots(b);
    CHECK(slots[2].active && !slots[2].intact && !slots[2].why.empty());
    CHECK(slots[1].intact && slots[3].intact);

    b = fake_save(1, fake_chars());
    put_name(b, fake_summary_at(6), L"Someone"); // summary name differs from the slot's
    put_md5(b, 10);
    CHECK(!parse_slots(b)[6].intact);
}

} // namespace

void run_save_tests()
{
    test_md5_rfc1321_vectors();
    test_blocks_tile_the_file();
    test_fake_save_validates_and_parses();
    test_a_wrong_md5_names_the_block();
    test_wrong_size_or_header_is_rejected();
    test_slot_failing_the_sanity_check_is_read_only();
}

// manager_tests <file.sl2>: read-only summary of a real save.
void dump_save(const char* path)
{
    const std::vector<uint8_t> b = read_bytes(path);
    const std::string err = validate_save(b);
    printf("size 0x%zX  steam %llu  %s\n", b.size(), (unsigned long long)save_steam_id(b), err.empty() ? "valid" : err.c_str());
    if (!err.empty()) {
        return;
    }
    int intact = 0, active = 0;
    for (const Slot& s : parse_slots(b)) {
        if (!s.active) {
            printf("  -  empty\n");
            continue;
        }
        ++active;
        intact += s.intact;
        printf("  %s  %-16ls lv %3u  %3u:%02u  runes %u  stats", s.intact ? "OK" : "RO", s.name.c_str(), s.level,
            s.seconds / 3600, s.seconds / 60 % 60, s.runes);
        for (uint32_t v : s.stats) {
            printf(" %u", v);
        }
        printf("%s%s\n", s.intact ? "" : "  ", s.why.c_str());
    }
    printf("%d/%d intact\n", intact, active);
}
