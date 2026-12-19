// Save backups (spec/SPEC-delta-v3.md §2) in temp folders with generated saves. Never touches %APPDATA%.
#include "check.h"
#include "save_fixture.h"

using namespace save;

namespace {

constexpr uint64_t k_id = 76561190000000001ull;
const wchar_t* k_id_w = L"76561190000000001";

void write_file(const fs::path& p, const std::vector<uint8_t>& b)
{
    fs::create_directories(p.parent_path());
    std::ofstream(p, std::ios::binary).write((const char*)b.data(), (std::streamsize)b.size());
}

// A save with one character whose runes tell versions apart.
std::vector<uint8_t> version(uint32_t runes, uint64_t id = k_id)
{
    auto chars = fake_chars();
    chars[0].runes = runes;
    return fake_save(id, chars);
}

SaveFile account(const fs::path& root, std::vector<uint8_t> bytes)
{
    const fs::path p = root / k_id_w / L"ER0000.sl2";
    write_file(p, bytes);
    return find_saves(root).at(0);
}

struct Lock {
    HANDLE h;
    explicit Lock(const fs::path& p) : h(CreateFileW(p.c_str(), GENERIC_READ, FILE_SHARE_READ, nullptr, OPEN_EXISTING, 0, nullptr)) { }
    ~Lock() { CloseHandle(h); }
};

bool no_temp_left(const fs::path& dir)
{
    for (const auto& e : fs::directory_iterator(dir)) {
        if (e.path().native().ends_with(L".emm-tmp")) {
            return false;
        }
    }
    return true;
}

void test_find_saves_lists_account_folders_newest_first()
{
    const fs::path root = fresh_dir(L"saves_find");
    write_file(root / L"76561190000000001" / L"ER0000.sl2", { 1 });
    write_file(root / L"76561190000000002" / L"ER0000.co2", { 2 });
    write_file(root / L"76561190000000002" / L"ER0000.sl2.bak", { 3 }); // the game's own backup: not a save
    write_file(root / L"GraphicsConfig" / L"ER0000.sl2", { 4 });       // not an account folder
    write_file(root / L"123" / L"ER0000.sl2", { 5 });
    write_file(root / L"76561190000000001" / L"ER0000.cnv", { 6 });             // a mod's own save (Convergence)
    write_file(root / L"76561190000000001" / L"steam_autocloud.vdf", { 7 });
    fs::last_write_time(root / L"76561190000000001" / L"ER0000.sl2", fs::file_time_type::clock::now() - std::chrono::hours(1));
    fs::last_write_time(root / L"76561190000000001" / L"ER0000.cnv", fs::file_time_type::clock::now() - std::chrono::hours(2));
    const auto saves = find_saves(root);
    CHECK(saves.size() == 3 && saves[2].path.filename() == L"ER0000.cnv");
    CHECK(saves.size() == 3 && saves[0].steam_id == L"76561190000000002" && saves[0].path.filename() == L"ER0000.co2");
}

void test_backup_then_restore_is_byte_identical()
{
    const fs::path root = fresh_dir(L"saves_restore"), backups = root / L"backups";
    const auto v1 = version(111), v2 = version(222);
    const SaveFile s = account(root / L"EldenRing", v1);

    Backup b;
    CHECK(backup_save(backups, s, "boss öncesi", false, &b).empty());
    CHECK(b.intact && !b.automatic && b.label == "boss öncesi");
    CHECK(read_bytes(b.file) == v1);
    CHECK(b.characters.find("Tarnished") != std::string::npos);

    write_file(s.path, v2); // played on
    CHECK(restore_backup(backups, b, s).empty());
    CHECK(read_bytes(s.path) == v1);
    CHECK(no_temp_left(s.path.parent_path()));

    const auto list = list_backups(backups, s);
    CHECK(list.size() == 2);
    CHECK(list.size() == 2 && list[0].label == "geri-yukleme-oncesi" && read_bytes(list[0].file) == v2); // safety copy, newest
}

void test_only_the_newest_five_automatic_backups_stay()
{
    const fs::path root = fresh_dir(L"saves_prune"), backups = root / L"backups";
    const SaveFile s = account(root / L"EldenRing", version(1));
    CHECK(backup_save(backups, s, "", false).empty()); // manual, oldest of all
    for (int i = 0; i < 7; ++i) {
        CHECK(backup_save(backups, s, "otomatik", true).empty());
    }
    auto before = list_backups(backups, s);
    CHECK(before.size() == 8);
    prune_auto_backups(backups, s, 5, false);
    auto after = list_backups(backups, s);
    CHECK(after.size() == 6);
    int autos = 0;
    for (const auto& b : after) {
        autos += b.automatic;
    }
    CHECK(autos == 5);
    CHECK(after.size() == 6 && after[0].created == before[0].created && !after[5].automatic); // newest kept, manual kept
}

void test_corrupt_or_foreign_backups_are_refused()
{
    const fs::path root = fresh_dir(L"saves_refuse"), backups = root / L"backups";
    const auto current = version(5);
    const SaveFile s = account(root / L"EldenRing", current);

    Backup b;
    CHECK(backup_save(backups, s, "", false, &b).empty());
    auto broken = read_bytes(b.file);
    broken[block(0).md5_at + 500] ^= 1;
    write_file(b.file, broken);
    CHECK(!restore_backup(backups, b, s).empty());
    CHECK(read_bytes(s.path) == current);

    Backup foreign = b;
    write_file(b.file, version(5, k_id + 1)); // another account's save inside
    CHECK(!restore_backup(backups, foreign, s).empty());
    foreign.steam_id = L"76561190000000009";
    CHECK(!restore_backup(backups, foreign, s).empty());
    CHECK(read_bytes(s.path) == current);
    CHECK(list_backups(backups, s).size() == 1); // refused before any safety copy was taken
}

void test_a_corrupt_save_is_backed_up_but_marked()
{
    const fs::path root = fresh_dir(L"saves_corrupt"), backups = root / L"backups";
    auto bytes = version(5);
    bytes[block(11).md5_at + 20] ^= 1;
    const SaveFile s = account(root / L"EldenRing", bytes);
    Backup b;
    CHECK(backup_save(backups, s, "", false, &b).empty());
    CHECK(!b.intact && !list_backups(backups, s).at(0).intact);
}

void test_write_safely_leaves_target_alone_on_failure()
{
    const fs::path dir = fresh_dir(L"saves_write");
    const fs::path target = dir / L"ER0000.sl2";
    const auto v1 = version(1), v2 = version(2);
    write_file(target, v1);
    {
        Lock busy(target);
        CHECK(!write_save_safely(target, v2).empty());
    }
    CHECK(read_bytes(target) == v1 && no_temp_left(dir));

    auto bad = v2;
    bad[block(3).md5_at + 99] ^= 1;
    CHECK(!write_save_safely(target, bad).empty()); // never writes an invalid save
    CHECK(read_bytes(target) == v1 && no_temp_left(dir));

    CHECK(write_save_safely(target, v2).empty());
    CHECK(read_bytes(target) == v2 && no_temp_left(dir));
}

void test_copy_save_backs_up_the_target_first()
{
    const fs::path root = fresh_dir(L"saves_copy"), backups = fresh_dir(L"saves_copy_bk");
    const SaveFile normal = account(root, version(100));
    const fs::path coop = normal.path.parent_path() / L"ER0000.co2";
    CHECK(copy_save(backups, normal, "co2").empty() && read_bytes(coop) == version(100)); // no target yet: no backup
    CHECK(list_backups(backups, { normal.steam_id, coop, {} }).empty());
    write_file(coop, version(200));
    CHECK(copy_save(backups, normal, "co2").empty() && read_bytes(coop) == version(100));
    const auto saved = list_backups(backups, { normal.steam_id, coop, {} });
    CHECK(saved.size() == 1 && read_bytes(saved[0].file) == version(200));
    CHECK(!copy_save(backups, normal, "sl2").empty()); // onto itself
    write_file(normal.path, { 1, 2, 3 });
    CHECK(!copy_save(backups, normal, "co2").empty() && read_bytes(coop) == version(100)); // damaged source
}

} // namespace

static void test_save_kind_names_the_owner()
{
    using save::save_kind;
    const std::vector<std::pair<std::string, std::string>> mods { { "My Overhaul", "ER0000.abc" } };
    CHECK(save_kind(".sl2", "", {}) == "Normal oyun (.sl2)");
    CHECK(save_kind(".CO2", "", {}) == "Seamless Co-op (.co2)");
    CHECK(save_kind(".xyz", "xyz", {}) == "Seamless Co-op (.xyz)");
    CHECK(save_kind(".cnv", "co2", mods) == "Convergence (.cnv)");
    CHECK(save_kind(".abc", "co2", mods) == "My Overhaul (.abc)");
    CHECK(save_kind(".zzz", "co2", mods) == "Bilinmeyen mod (.zzz)");
}

void run_save_manager_tests()
{
    test_copy_save_backs_up_the_target_first();
    test_save_kind_names_the_owner();
    test_find_saves_lists_account_folders_newest_first();
    test_backup_then_restore_is_byte_identical();
    test_only_the_newest_five_automatic_backups_stay();
    test_corrupt_or_foreign_backups_are_refused();
    test_a_corrupt_save_is_backed_up_but_marked();
    test_write_safely_leaves_target_alone_on_failure();
}
