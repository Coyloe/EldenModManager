// Mod profiles (profiles.cpp): saving the current state, applying it again, and the export file.
#include "check.h"
#include "manager/core/profiles.h"

using namespace mgr;

static std::vector<ModEntry> scan(const fs::path& game)
{
    return scan_mods(game, read_ini(game / L"mod_loader_config.ini"), SessionLog {});
}

static ModEntry mod_named(const fs::path& game, const std::string& name, ModKind kind)
{
    for (const auto& m : scan(game)) {
        if (m.name == name && m.kind == kind) {
            return m;
        }
    }
    printf("no mod named %s\n", name.c_str());
    ++g_failed;
    ModEntry m {};
    m.name = name;
    m.kind = kind;
    return m;
}

static ModEntry entry(const std::string& name, ModKind kind, bool enabled = true)
{
    ModEntry m {};
    m.name = name;
    m.kind = kind;
    m.enabled = enabled;
    return m;
}

// "+name" on, "-name" off, in scan order; DLL mods end in ".dll".
static std::vector<std::string> state(const fs::path& game)
{
    std::vector<std::string> out;
    for (const auto& m : scan(game)) {
        out.push_back((m.enabled ? "+" : "-") + m.name + (m.kind == ModKind::Dll ? ".dll" : ""));
    }
    return out;
}

static std::string slurp(const fs::path& p)
{
    std::ifstream in(p, std::ios::binary);
    return std::string((std::istreambuf_iterator<char>(in)), {});
}

static void spit(const fs::path& p, const std::string& text)
{
    std::ofstream(p, std::ios::binary | std::ios::trunc) << text;
}

static fs::path game_with_mods(const wchar_t* name)
{
    const fs::path game = fresh_dir(name);
    touch(game / L"mods" / L"A.dll");
    touch(game / L"mods" / L"B.dll");
    touch(game / L"mods" / L"C.dll");
    touch(game / L"mods" / L"X" / L"parts" / L"a.dcx");
    touch(game / L"mods" / L"Y" / L"parts" / L"a.dcx");
    touch(game / L"mods" / L"Z" / L"parts" / L"a.dcx");
    return game;
}

static Profile saved(const fs::path& game)
{
    Profiles all;
    CHECK(add_profile(all, "p", scan(game)).empty());
    return all.empty() ? Profile {} : all[0];
}

static void test_apply_restores_switches_and_order()
{
    const fs::path game = game_with_mods(L"profile_apply");
    touch(game / L"mod_loader_config.ini", "; my comment\n[other]\nkeep = 1\n");
    CHECK(set_enabled(game, mod_named(game, "B", ModKind::Dll), false));
    CHECK(set_enabled(game, mod_named(game, "Y", ModKind::Files), false));
    CHECK(move_mod(game, mod_named(game, "C", ModKind::Dll), -2));
    CHECK(move_mod(game, mod_named(game, "Z", ModKind::Files), -2));
    CHECK((state(game) == std::vector<std::string> { "+C.dll", "+A.dll", "-B.dll", "+Z", "+X", "-Y" }));
    const Profile p = saved(game);
    CHECK(profile_matches(p, scan(game)));

    CHECK(set_enabled(game, mod_named(game, "B", ModKind::Dll), true));
    CHECK(set_enabled(game, mod_named(game, "C", ModKind::Dll), false));
    CHECK(set_enabled(game, mod_named(game, "X", ModKind::Files), false));
    CHECK(move_mod(game, mod_named(game, "A", ModKind::Dll), -1));
    CHECK(move_mod(game, mod_named(game, "X", ModKind::Files), -1));
    CHECK(!profile_matches(p, scan(game)));
    const ProfilePlan plan = plan_profile(p, scan(game));
    CHECK(plan.turn_on.size() == 2 && plan.turn_off.size() == 1 && plan.reorder);
    CHECK(plan.missing.empty() && plan.newer.empty());

    CHECK(apply_profile(game, p).empty());
    CHECK(profile_matches(p, scan(game)));
    // The switched-on mods are back in the profile's order; where a switched-off one sits does not matter.
    std::vector<std::string> on;
    for (const auto& s : state(game)) {
        if (s[0] == '+') {
            on.push_back(s);
        }
    }
    CHECK((on == std::vector<std::string> { "+C.dll", "+A.dll", "+Z", "+X" }));
    const std::string ini = slurp(game / L"mod_loader_config.ini");
    CHECK(ini.find("; my comment") != std::string::npos && ini.find("keep = 1") != std::string::npos);
}

static void test_order_alone_counts()
{
    const fs::path game = game_with_mods(L"profile_order");
    const Profile p = saved(game);
    CHECK(move_mod(game, mod_named(game, "Y", ModKind::Files), -1));
    const ProfilePlan plan = plan_profile(p, scan(game));
    CHECK(plan.turn_on.empty() && plan.turn_off.empty() && plan.reorder);
    CHECK(!profile_matches(p, scan(game)));
    CHECK(apply_profile(game, p).empty());
    CHECK((state(game) == std::vector<std::string> { "+A.dll", "+B.dll", "+C.dll", "+X", "+Y", "+Z" }));
}

static void test_missing_mods_are_skipped_and_new_ones_switched_off()
{
    const fs::path game = game_with_mods(L"profile_missing");
    CHECK(set_enabled(game, mod_named(game, "Y", ModKind::Files), false));
    const Profile p = saved(game);
    fs::remove(game / L"mods" / L"B.dll");
    fs::remove_all(game / L"mods" / L"Y"); // was off: nothing to tell the user
    fs::remove_all(game / L"mods" / L"Z");
    touch(game / L"mods" / L"New.dll");
    touch(game / L"mods" / L"Added" / L"parts" / L"a.dcx");

    const ProfilePlan plan = plan_profile(p, scan(game));
    CHECK((plan.missing == std::vector<std::string> { "B.dll", "Z" }));
    CHECK((plan.newer == std::vector<std::string> { "New.dll", "Added" }));
    CHECK(plan.turn_on.empty() && plan.turn_off.size() == 2);
    CHECK(apply_profile(game, p).empty());
    CHECK((state(game) == std::vector<std::string> { "+A.dll", "+C.dll", "-New.dll", "-Added", "+X" }));
    CHECK(!profile_matches(p, scan(game))); // two of its mods are gone
}

static void test_dll_and_file_mod_of_one_name_stay_apart()
{
    Profiles all;
    CHECK(add_profile(all, "p", { entry("X", ModKind::Dll) }).empty());
    const ProfilePlan plan = plan_profile(all[0], { entry("X", ModKind::Files) });
    CHECK((plan.missing == std::vector<std::string> { "X.dll" }));
    CHECK((plan.newer == std::vector<std::string> { "X" }));
    CHECK(plan.turn_off.size() == 1 && plan.turn_off[0].kind == ModKind::Files);
    CHECK(profile_matches(all[0], { entry("x", ModKind::Dll) })); // Windows names ignore case
}

static void test_apply_that_cannot_succeed_changes_nothing()
{
    // A DLL mod and a [files] entry of one name share the loader's [disabled] line: one on, one off is impossible.
    const fs::path game = fresh_dir(L"profile_rollback");
    touch(game / L"mods" / L"A.dll");
    touch(game / L"mods" / L"S.dll");
    touch(game / L"other" / L"parts" / L"a.dcx");
    touch(game / L"mod_loader_config.ini", "[files]\nS = other\n");
    const Profile p { "p", { { ModKind::Dll, "A", false }, { ModKind::Dll, "S", true }, { ModKind::Files, "S", false } } };
    const std::string before = slurp(game / L"mod_loader_config.ini");
    CHECK(!apply_profile(game, p).empty());
    CHECK(slurp(game / L"mod_loader_config.ini") == before);

    // A config that cannot be written.
    const fs::path locked = game_with_mods(L"profile_locked");
    const fs::path ini = locked / L"mod_loader_config.ini";
    SetFileAttributesW(ini.c_str(), FILE_ATTRIBUTE_NORMAL); // left read-only by a run that was stopped here
    touch(ini, "[disabled]\n");
    SetFileAttributesW(ini.c_str(), FILE_ATTRIBUTE_READONLY);
    CHECK(!apply_profile(locked, Profile { "off", {} }).empty());
    SetFileAttributesW(ini.c_str(), FILE_ATTRIBUTE_NORMAL);
    CHECK(slurp(ini) == "[disabled]\n");
}

static void test_names()
{
    Profiles all;
    CHECK(!add_profile(all, "", {}).empty());
    CHECK(!add_profile(all, "   ", {}).empty());
    CHECK(!add_profile(all, "a\tb", {}).empty());
    CHECK(add_profile(all, "  Boş  ", {}).empty());
    CHECK(all.size() == 1 && all[0].name == "Boş");
    CHECK(!add_profile(all, "BOŞ", {}).empty());
    CHECK(add_profile(all, "İki", {}).empty());
    CHECK(!rename_profile(all, 1, "boş").empty());
    CHECK(!rename_profile(all, 1, " ").empty());
    CHECK(!rename_profile(all, 9, "z").empty());
    CHECK(rename_profile(all, 1, "İKİ").empty()); // only the letter case changes
    CHECK(all.size() == 2 && all[1].name == "İKİ");
}

static void test_store_round_trip_and_broken_store()
{
    const fs::path dir = fresh_dir(L"profile_store"), file = dir / L"sub" / L"profiles.ini";
    CHECK(load_profiles(file) && load_profiles(file)->empty()); // no file yet
    const Profiles all { { "Zırh = [1]; x", { { ModKind::Dll, "A", true }, { ModKind::Files, "A", false } } }, { "Boş", {} } };
    CHECK(save_profiles(all, file));
    const auto back = load_profiles(file);
    CHECK(back && back->size() == 2);
    if (back && back->size() == 2) {
        CHECK((*back)[0].name == "Zırh = [1]; x" && (*back)[0].mods.size() == 2 && (*back)[1].mods.empty());
        CHECK((*back)[0].mods[0].kind == ModKind::Dll && (*back)[0].mods[0].enabled);
        CHECK((*back)[0].mods[1].kind == ModKind::Files && !(*back)[0].mods[1].enabled);
    }
    spit(file, "rubbish\n");
    CHECK(!load_profiles(file));
}

static void test_export_import_merges()
{
    const fs::path file = fresh_dir(L"profile_export") / L"export.txt";
    const ModEntry a = entry("A", ModKind::Dll), b = entry("B", ModKind::Files);
    Library theirs;
    create_folder(theirs, "Zırhlar");
    create_folder(theirs, "Yeni");
    toggle_favorite(theirs, a);
    move_to_folder(theirs, a, "Yeni");
    move_to_folder(theirs, b, "Zırhlar");
    const Profiles exported { { "Aynı", { { ModKind::Dll, "A", true } } }, { "Çakışan", { { ModKind::Dll, "A", true } } },
        { "Sadece onda", {} } };
    CHECK(export_profiles(exported, theirs, file));

    Library mine;
    create_folder(mine, "zırhlar");
    create_folder(mine, "Benim");
    toggle_favorite(mine, b);
    move_to_folder(mine, a, "Benim");
    Profiles profiles { { "Aynı", { { ModKind::Dll, "A", true } } }, { "çakışan", { { ModKind::Dll, "A", false } } },
        { "Çakışan (2)", {} } };

    const ImportResult r = import_profiles(file, profiles, mine);
    CHECK(r.error.empty() && r.added == 2 && r.renamed == 1);
    CHECK(profiles.size() == 5);
    if (profiles.size() == 5) {
        CHECK(profiles[1].name == "çakışan" && !profiles[1].mods[0].enabled); // mine untouched
        CHECK(profiles[3].name == "Çakışan (3)" && profiles[3].mods[0].enabled);
        CHECK(profiles[4].name == "Sadece onda");
    }
    CHECK((mine.folders == std::vector<std::string> { "zırhlar", "Benim", "Yeni" }));
    CHECK(is_favorite(mine, a) && is_favorite(mine, b));
    CHECK(folder_of(mine, a) == "Benim");   // already in a folder: stays
    CHECK(folder_of(mine, b) == "zırhlar"); // joins my folder of that name

    // The same file again adds nothing.
    const ImportResult again = import_profiles(file, profiles, mine);
    CHECK(again.error.empty() && again.added == 0 && profiles.size() == 5);
}

static void test_broken_import_changes_nothing()
{
    const fs::path dir = fresh_dir(L"profile_broken"), good = dir / L"good.txt", bad = dir / L"bad.txt";
    Library lib;
    create_folder(lib, "K");
    toggle_favorite(lib, entry("A", ModKind::Dll));
    CHECK(export_profiles({ { "p", { { ModKind::Dll, "A", true } } } }, lib, good));
    const std::string text = slurp(good), head = text.substr(0, text.find('\n') + 1);

    const std::string cases[] = {
        "",
        "hello\nworld\n",
        "[disabled]\nfoo\n",
        "folder\tX\nfavorite\tdll:a\n", // a library.ini, no header
        head,                           // cut off right after the header
        text.substr(0, text.size() / 2),
        head + "profile\tq\nmod\tdll\t7\tA\nend\n",
        head + "profile\tq\nmod\texe\t1\tA\nend\n",
        head + "mod\tdll\t1\tA\nend\n", // a mod outside any profile
        head + "profile\t \nend\n",
        head + "profile\tq\nprofile\tQ\nend\n",
        head + "favorite\tnonsense\nend\n",
        head + "member\tdll:a\tNo such folder\nend\n",
        head + "profile\tq\nsomething else\nend\n",
        head + "end\nprofile\tq\n",
        std::string("PK\x03\x04\0\0\0binary", 13),
    };
    for (const auto& c : cases) {
        spit(bad, c);
        Profiles profiles { { "mine", {} } };
        Library mine;
        CHECK(!import_profiles(bad, profiles, mine).error.empty());
        CHECK(profiles.size() == 1 && mine.folders.empty() && mine.favorites.empty() && mine.members.empty());
    }
    Profiles none;
    Library mine;
    CHECK(!import_profiles(dir / L"not there.txt", none, mine).error.empty());

    // Edited in Notepad: BOM and CRLF are fine.
    std::string crlf = "\xEF\xBB\xBF";
    for (char c : text) {
        crlf += c == '\n' ? std::string("\r\n") : std::string(1, c);
    }
    spit(bad, crlf);
    CHECK(import_profiles(bad, none, mine).error.empty() && none.size() == 1 && mine.folders.size() == 1);
}

static void test_renamed_mod_stays_in_profiles()
{
    Profiles all { Profile { "p", { { ModKind::Dll, "Old", true }, { ModKind::Files, "Old", false } } } };
    profiles_rename_mod(all, ModKind::Dll, "old", "New"); // names ignore case, like Windows files
    CHECK(all[0].mods[0].name == "New");
    CHECK(all[0].mods[1].name == "Old"); // the folder of the same name is another mod
}

void run_profile_tests()
{
    test_renamed_mod_stays_in_profiles();
    test_apply_restores_switches_and_order();
    test_order_alone_counts();
    test_missing_mods_are_skipped_and_new_ones_switched_off();
    test_dll_and_file_mod_of_one_name_stay_apart();
    test_apply_that_cannot_succeed_changes_nothing();
    test_names();
    test_store_round_trip_and_broken_store();
    test_export_import_merges();
    test_broken_import_changes_nothing();
}
