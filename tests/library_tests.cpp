// Favorites and folders (library.cpp), and renaming a mod on disk (rename_mod in config.cpp).
#include "check.h"

using namespace mgr;

static ModEntry entry(const std::string& name, ModKind kind)
{
    ModEntry m {};
    m.name = name;
    m.kind = kind;
    return m;
}

static std::vector<ModEntry> scan(const fs::path& game)
{
    return scan_mods(game, read_ini(game / L"mod_loader_config.ini"), SessionLog {});
}

static ModEntry mod_named(const fs::path& game, const std::string& name)
{
    for (const auto& m : scan(game)) {
        if (m.name == name) {
            return m;
        }
    }
    printf("no mod named %s\n", name.c_str());
    ++g_failed;
    return entry(name, ModKind::Files);
}

static std::vector<std::string> names(const fs::path& game)
{
    std::vector<std::string> out;
    for (const auto& m : scan(game)) {
        out.push_back(m.name);
    }
    return out;
}

static void test_favorites_keep_dll_and_file_mod_apart()
{
    Library lib;
    const ModEntry dll = entry("X", ModKind::Dll), files = entry("X", ModKind::Files);
    toggle_favorite(lib, dll);
    CHECK(is_favorite(lib, dll) && !is_favorite(lib, files));
    CHECK(is_favorite(lib, entry("x", ModKind::Dll))); // Windows names ignore case
    toggle_favorite(lib, dll);
    CHECK(!is_favorite(lib, dll));
}

static void test_folders_create_rename_delete()
{
    Library lib;
    CHECK(create_folder(lib, "Zırhlar").empty());
    CHECK(create_folder(lib, "  Silahlar ").empty()); // trimmed
    CHECK(create_folder(lib, "Boş").empty());
    CHECK((lib.folders == std::vector<std::string> { "Zırhlar", "Silahlar", "Boş" }));
    CHECK(!create_folder(lib, "").empty());
    CHECK(!create_folder(lib, "   ").empty());
    CHECK(!create_folder(lib, "silahlar").empty());
    CHECK(!create_folder(lib, "BOŞ").empty()); // Turkish letters ignore case too
    CHECK(!create_folder(lib, "a\tb").empty());

    const ModEntry a = entry("A", ModKind::Dll), b = entry("B", ModKind::Files);
    move_to_folder(lib, a, "Zırhlar");
    move_to_folder(lib, b, "Zırhlar");
    CHECK(folder_of(lib, a) == "Zırhlar" && folder_of(lib, b) == "Zırhlar");
    move_to_folder(lib, a, "Yok");
    CHECK(folder_of(lib, a) == "Zırhlar");

    CHECK(!rename_folder(lib, "Zırhlar", "Silahlar").empty());
    CHECK(!rename_folder(lib, "Zırhlar", " ").empty());
    CHECK(!rename_folder(lib, "Yok", "Yeni").empty());
    CHECK(rename_folder(lib, "Zırhlar", "Giysiler").empty());
    CHECK(lib.folders.size() == 3 && lib.folders[0] == "Giysiler"); // keeps its place
    CHECK(folder_of(lib, a) == "Giysiler" && folder_of(lib, b) == "Giysiler");
    CHECK(rename_folder(lib, "Giysiler", "GİYSİLER").empty()); // only the letter case changes

    move_to_folder(lib, a, "");
    CHECK(folder_of(lib, a).empty());
    delete_folder(lib, "GİYSİLER");
    CHECK(folder_of(lib, b).empty() && lib.members.empty());
}

static void test_library_follows_rename_and_remove()
{
    Library lib;
    create_folder(lib, "F");
    const ModEntry old = entry("Eski", ModKind::Files), twin = entry("Eski", ModKind::Dll);
    toggle_favorite(lib, old);
    move_to_folder(lib, old, "F");
    toggle_favorite(lib, twin);

    library_rename_mod(lib, old, "Yeni Çığ");
    const ModEntry now = entry("Yeni Çığ", ModKind::Files);
    CHECK(is_favorite(lib, now) && folder_of(lib, now) == "F");
    CHECK(!is_favorite(lib, old) && folder_of(lib, old).empty() && is_favorite(lib, twin));

    library_remove_mod(lib, now);
    CHECK(!is_favorite(lib, now) && folder_of(lib, now).empty() && lib.folders.size() == 1);

    // A name used before must not hand its old star to the mod renamed onto it.
    toggle_favorite(lib, now);
    library_rename_mod(lib, entry("Düz", ModKind::Files), "Yeni Çığ");
    CHECK(!is_favorite(lib, now));
}

static void test_library_save_and_load()
{
    const fs::path file = fresh_dir(L"library") / L"Ayarlar ş\\library.ini";
    CHECK(load_library(file).folders.empty());

    Library lib;
    create_folder(lib, "Zırhlar = [güzel] ; #1");
    create_folder(lib, "Boş");
    const ModEntry a = entry("Şövalye = Kılıcı", ModKind::Files), b = entry("[x] ;y", ModKind::Dll);
    toggle_favorite(lib, a);
    move_to_folder(lib, b, "Zırhlar = [güzel] ; #1");
    CHECK(save_library(lib, file));

    const Library in = load_library(file);
    CHECK(in.folders == lib.folders);
    CHECK(is_favorite(in, a) && !is_favorite(in, b));
    CHECK(folder_of(in, b) == "Zırhlar = [güzel] ; #1" && folder_of(in, a).empty());
}

static void test_rename_dll_mod_takes_folder_config_and_ini_entries()
{
    const fs::path game = fresh_dir(L"rename_dll");
    touch(game / L"mods\\A.dll", "dll");
    touch(game / L"mods\\A\\load.txt", "7");
    touch(game / L"mods\\A.ini", "cfg");
    touch(game / L"mods\\B.dll");
    const fs::path previews = game / L"previews";
    touch(preview_path(previews, "A"), "png");
    std::ofstream(game / L"mod_loader_config.ini") << "; keep me\n[disabled]\nA\n[loadorder]\nA.dll = 3\nB.dll = 2\n";

    CHECK(rename_mod(game, mod_named(game, "A"), "Çok Güzel", previews).empty());
    CHECK(fs::exists(game / L"mods\\Çok Güzel.dll") && fs::exists(game / L"mods\\Çok Güzel\\load.txt"));
    CHECK(fs::exists(game / L"mods\\Çok Güzel.ini"));
    CHECK(!fs::exists(game / L"mods\\A.dll") && !fs::exists(game / L"mods\\A") && !fs::exists(game / L"mods\\A.ini"));
    CHECK(fs::exists(preview_path(previews, "Çok Güzel")) && !fs::exists(preview_path(previews, "A")));
    const ModEntry m = mod_named(game, "Çok Güzel");
    CHECK(m.kind == ModKind::Dll && !m.enabled && m.order == 3);
    CHECK(mod_named(game, "B").enabled && mod_named(game, "B").order == 2);
    CHECK(scan(game).size() == 2);
}

static void test_rename_file_mod_keeps_priority_with_files_list()
{
    const fs::path game = fresh_dir(L"rename_files");
    touch(game / L"mods\\A\\parts\\a.dcx");
    touch(game / L"mods\\M\\parts\\a.dcx");
    touch(game / L"mods\\Z\\parts\\a.dcx");
    touch(game / L"mods\\Unlisted\\x");
    std::ofstream(game / L"mod_loader_config.ini") << "[files]\nA = mods\\A\nM = mods\\M\nZ = mods\\Z\n[disabled]\nM\n[savefile]\nM = ER0000.cnv\n";

    CHECK(rename_mod(game, mod_named(game, "M"), "Zz").empty());
    CHECK(fs::exists(game / L"mods\\Zz\\parts\\a.dcx") && !fs::exists(game / L"mods\\M"));
    CHECK((names(game) == std::vector<std::string> { "A", "Zz", "Z", "Unlisted" }));
    const ModEntry m = mod_named(game, "Zz");
    CHECK(!m.enabled && m.order == 1 && m.savefile == "ER0000.cnv");

    CHECK(rename_mod(game, mod_named(game, "Unlisted"), "Hala Kapalı").empty());
    CHECK(!mod_named(game, "Hala Kapalı").enabled);
    CHECK(mod_named(game, "A").enabled && mod_named(game, "Z").enabled);
}

static void test_rename_file_mod_keeps_priority_without_files_list()
{
    const fs::path game = fresh_dir(L"rename_nolist");
    touch(game / L"mods\\B\\x");
    touch(game / L"mods\\C\\x");
    CHECK(rename_mod(game, mod_named(game, "B"), "Y").empty()); // alphabetically it would drop below C
    CHECK((names(game) == std::vector<std::string> { "Y", "C" }));
    CHECK(mod_named(game, "Y").enabled && mod_named(game, "C").enabled);
}

static void test_rename_ignores_leftover_load_order()
{
    const fs::path game = fresh_dir(L"rename_leftover");
    touch(game / L"mods\\A.dll");
    // "A" is the live entry; "New.dll" was left by a mod removed by hand.
    std::ofstream(game / L"mod_loader_config.ini") << "[loadorder]\nA = 3\nNew.dll = 9\n";
    CHECK(rename_mod(game, mod_named(game, "A"), "New").empty());
    CHECK(mod_named(game, "New").order == 3);
}

static void test_rename_changes_letter_case()
{
    const fs::path game = fresh_dir(L"rename_case");
    touch(game / L"mods\\abc.dll");
    touch(game / L"mods\\abc\\load.txt", "1");
    std::ofstream(game / L"mod_loader_config.ini") << "[disabled]\nabc\n";
    CHECK(rename_mod(game, mod_named(game, "abc"), "ABC").empty());
    CHECK(!mod_named(game, "ABC").enabled);
}

static void test_rename_keeps_convergence_save()
{
    const fs::path game = fresh_dir(L"rename_conv");
    touch(game / L"mods\\ConvergenceER\\regulation.bin");
    CHECK(rename_mod(game, mod_named(game, "ConvergenceER"), "Convergence").empty());
    // The loader knows this pack's save by its name: after a rename the config has to say it.
    CHECK(mod_named(game, "Convergence").savefile == "ER0000.cnv");
}

static void test_rename_rejects_bad_names()
{
    const fs::path game = fresh_dir(L"rename_bad");
    touch(game / L"mods\\A.dll");
    touch(game / L"mods\\B.dll");
    touch(game / L"mods\\F\\x");
    touch(game / L"mods\\C.ini");
    touch(game / L"mods\\A.ini");
    const ModEntry a = mod_named(game, "A");
    for (const char* bad : { "", "   ", " a", "a ", "a.", ".", "..", "a<b", "a>b", "a:b", "a\"b", "a/b", "a\\b", "a|b", "a?b",
             "a*b", "a\tb", "CON", "nul", "Com1", "LPT9.x", "a=b", ";a", "#a", "[a]", "B", "b", "F", "C" }) {
        const bool refused = !rename_mod(game, a, bad).empty();
        if (!refused) {
            printf("accepted bad name '%s'\n", bad);
        }
        CHECK(refused);
    }
    CHECK(!rename_mod(game, mod_named(game, "F"), "A").empty()); // would become A.dll's own folder
    CHECK(fs::exists(game / L"mods\\A.dll") && fs::exists(game / L"mods\\A.ini") && fs::exists(game / L"mods\\F\\x"));
    CHECK(!fs::exists(game / L"mod_loader_config.ini"));
    CHECK(rename_mod(game, a, "A").empty()); // unchanged name: nothing to do
    CHECK(!rename_mod(game, entry("Yok", ModKind::Dll), "Z").empty());
}

static void test_rename_is_all_or_nothing()
{
    const fs::path game = fresh_dir(L"rename_rollback");
    touch(game / L"mods\\A.dll");
    touch(game / L"mods\\A\\data.bin");
    const char* cfg = "[disabled]\nA\n";
    std::ofstream(game / L"mod_loader_config.ini", std::ios::binary) << cfg;
    const ModEntry a = mod_named(game, "A");
    auto untouched = [&] {
        std::ifstream in(game / L"mod_loader_config.ini", std::ios::binary);
        return fs::exists(game / L"mods\\A.dll") && fs::exists(game / L"mods\\A\\data.bin") && !fs::exists(game / L"mods\\N.dll")
            && !fs::exists(game / L"mods\\N") && std::string((std::istreambuf_iterator<char>(in)), {}) == cfg;
    };

    // An open file inside the companion folder blocks that rename after the .dll already moved.
    HANDLE h = CreateFileW((game / L"mods\\A\\data.bin").c_str(), GENERIC_READ, 0, nullptr, OPEN_EXISTING, 0, nullptr);
    CHECK(h != INVALID_HANDLE_VALUE);
    CHECK(!rename_mod(game, a, "N").empty());
    CloseHandle(h);
    CHECK(untouched());

    // The config cannot be written (its temp file name is taken by a folder).
    fs::create_directories(game / L"mod_loader_config.ini.tmp");
    CHECK(!rename_mod(game, a, "N").empty());
    CHECK(untouched());
}

static void test_notes_roundtrip_and_follow_rename()
{
    Library lib;
    const ModEntry m = entry("Zor", ModKind::Files);
    CHECK(mod_note(lib, m).empty());
    set_mod_note(lib, m, "Boss'ları zorlaştırır\nSatır 2 \\ ters bölü");
    CHECK(mod_note(lib, m) == "Boss'ları zorlaştırır\nSatır 2 \\ ters bölü");
    CHECK(mod_note(lib, entry("Zor", ModKind::Dll)).empty()); // another kind: no note
    const fs::path dir = fresh_dir(L"library_notes");
    CHECK(save_library(lib, dir / L"library.ini"));
    const Library back = load_library(dir / L"library.ini");
    CHECK(mod_note(back, m) == mod_note(lib, m));
    library_rename_mod(lib, m, "Zor2");
    CHECK(mod_note(lib, m).empty() && mod_note(lib, entry("Zor2", ModKind::Files)).find("Boss") == 0);
    set_mod_note(lib, entry("Zor2", ModKind::Files), "   ");
    CHECK(lib.notes.empty()); // a blank note is no note
    set_mod_note(lib, m, "x");
    library_remove_mod(lib, m);
    CHECK(lib.notes.empty());
}

void run_library_tests()
{
    test_notes_roundtrip_and_follow_rename();
    test_favorites_keep_dll_and_file_mod_apart();
    test_folders_create_rename_delete();
    test_library_follows_rename_and_remove();
    test_library_save_and_load();
    test_rename_dll_mod_takes_folder_config_and_ini_entries();
    test_rename_file_mod_keeps_priority_with_files_list();
    test_rename_file_mod_keeps_priority_without_files_list();
    test_rename_ignores_leftover_load_order();
    test_rename_changes_letter_case();
    test_rename_keeps_convergence_save();
    test_rename_rejects_bad_names();
    test_rename_is_all_or_nothing();
}
