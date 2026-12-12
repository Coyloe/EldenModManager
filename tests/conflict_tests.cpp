// Per-file conflict resolver: one file of a file mod off/on via X <-> X.disabled (spec/SPEC-delta-v4.md §1).
#include "check.h"

using namespace mgr;

static std::vector<ModEntry> two_clashing_mods(const fs::path& game)
{
    touch(game / L"mods\\Hi\\parts\\a.dcx", "hi");
    touch(game / L"mods\\Lo\\parts\\a.dcx", "lo");
    std::ofstream(game / L"cfg.ini") << "[files]\nHi = mods\\Hi\nLo = mods\\Lo\n";
    return scan_mods(game, read_ini(game / L"cfg.ini"), SessionLog {});
}

static void test_disable_file_drops_conflict_and_changes_winner()
{
    const fs::path game = fresh_dir(L"file_off");
    auto mods = two_clashing_mods(game);
    CHECK(mods.size() == 2 && mods[0].name == "Hi");

    CHECK(set_file_enabled(mods[0], L"parts\\a.dcx", false).empty());
    CHECK(fs::exists(game / L"mods\\Hi\\parts\\a.dcx.disabled") && !fs::exists(game / L"mods\\Hi\\parts\\a.dcx"));
    CHECK(find_conflicts(mods).empty()); // Lo now serves a.dcx alone
    const auto off = disabled_files(mods[0]);
    CHECK(off.size() == 1 && off[0] == fs::path(L"parts\\a.dcx"));
    CHECK(disabled_files(mods[1]).empty());
    CHECK(set_file_enabled(mods[1], L"parts\\a.dcx", false).empty());
    CHECK(find_conflicts(mods).empty()); // both switched off: two .disabled copies are no clash
    CHECK(set_file_enabled(mods[1], L"parts\\a.dcx", true).empty());

    CHECK(set_file_enabled(mods[0], L"parts\\a.dcx", true).empty());
    CHECK(fs::exists(game / L"mods\\Hi\\parts\\a.dcx") && !fs::exists(game / L"mods\\Hi\\parts\\a.dcx.disabled"));
    CHECK(find_conflicts(mods).size() == 1 && disabled_files(mods[0]).empty());
}

static void test_disable_file_refuses_when_target_exists_or_locked()
{
    const fs::path game = fresh_dir(L"file_refuse");
    auto mods = two_clashing_mods(game);
    const fs::path file = game / L"mods\\Hi\\parts\\a.dcx";

    touch(game / L"mods\\Hi\\parts\\a.dcx.disabled", "old");
    CHECK(!set_file_enabled(mods[0], L"parts\\a.dcx", false).empty());
    CHECK(fs::exists(file) && fs::file_size(game / L"mods\\Hi\\parts\\a.dcx.disabled") == 3); // nothing replaced
    fs::remove(game / L"mods\\Hi\\parts\\a.dcx.disabled");

    HANDLE h = CreateFileW(file.c_str(), GENERIC_READ, 0, nullptr, OPEN_EXISTING, 0, nullptr);
    CHECK(h != INVALID_HANDLE_VALUE);
    CHECK(!set_file_enabled(mods[0], L"parts\\a.dcx", false).empty());
    CloseHandle(h);
    CHECK(fs::exists(file) && !fs::exists(game / L"mods\\Hi\\parts\\a.dcx.disabled"));
}

static void test_disable_file_stays_inside_the_mod_and_skips_dll_mods()
{
    const fs::path game = fresh_dir(L"file_escape");
    auto mods = two_clashing_mods(game);
    touch(game / L"regulation.bin");
    CHECK(!set_file_enabled(mods[0], L"..\\..\\regulation.bin", false).empty());
    CHECK(!set_file_enabled(mods[0], game / L"regulation.bin", false).empty());
    CHECK(fs::exists(game / L"regulation.bin"));

    touch(game / L"mods\\A.dll");
    const ModEntry dll { "A", ModKind::Dll, game / L"mods\\A.dll", true };
    CHECK(!set_file_enabled(dll, L"A.dll", false).empty());
    CHECK(fs::exists(game / L"mods\\A.dll"));
}

static void test_skin_parts_name_the_equipment_they_replace()
{
    CHECK(describe_part(L"bd_f_1251.partsbnd.dcx") == "Göğüs  ·  Kadın  ·  Astrologer Robe (Altered)"); // female files share the male model's name);
    CHECK(describe_part(L"HD_M_1570.PARTSBND.DCX") == "Kafa  ·  Erkek  ·  Knight Helm");
    CHECK(describe_part(L"hr_a_0109.partsbnd.dcx") == "Saç  ·  Hepsi"); // not in the name table: no made-up name
    CHECK(describe_part(L"wp_a_9999.partsbnd.dcx") == "Silah");          // a = axe class, no body type
    CHECK(equipment_name(L"hr_a_0109.partsbnd.dcx").empty() && equipment_name(L"wp_a_9999.partsbnd.dcx").empty());
    CHECK(equipment_name(L"readme.txt").empty());
    CHECK(equipment_name(L"HD_M_1570.PARTSBND.DCX") == "Knight Helm");
    CHECK(equipment_name(L"bd_f_1251_l.partsbnd.dcx") == "Astrologer Robe (Altered)"); // _l: low-detail copy, same piece
    CHECK(equipment_name(L"lg_f_0000_L.partsbnd.dcx") == "Çıplak vücut");
    CHECK(describe_part(L"lg_f_0000.partsbnd.dcx") == "Bacaklar  ·  Kadın  ·  Çıplak vücut"); // body replacers
    CHECK(describe_part(L"readme.txt").empty());
    CHECK(describe_part(L"zz_m_0001.partsbnd.dcx").empty());

    const fs::path game = fresh_dir(L"skin_slots");
    touch(game / L"mods\\Skin\\parts\\lg_m_1250.partsbnd.dcx");
    touch(game / L"mods\\Skin\\parts\\hd_m_1570.partsbnd.dcx");
    touch(game / L"mods\\Skin\\parts\\am_f_1250.partsbnd.dcx.disabled"); // switched off: not changed in game
    std::ofstream(game / L"cfg.ini") << "[files]\nSkin = mods\\Skin\n";
    const auto mods = scan_mods(game, read_ini(game / L"cfg.ini"), SessionLog {});
    CHECK(mods.size() == 1 && part_slots(mods[0]) == "Kafa, Bacaklar"); // fixed head-to-feet order
}

void run_conflict_tests()
{
    test_disable_file_drops_conflict_and_changes_winner();
    test_disable_file_refuses_when_target_exists_or_locked();
    test_disable_file_stays_inside_the_mod_and_skips_dll_mods();
    test_skin_parts_name_the_equipment_they_replace();
}
