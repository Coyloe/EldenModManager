// Layouts of real packages that a plain look at the top folder gets wrong (package.cpp, install.cpp), and what a DLL mod keeps in
// mods\ under a name of its own ([part_of]).
#include "manager/core/nexus.h"
#include "manager/core/package.h"
#include "check.h"

#include <algorithm>

using namespace mgr;

namespace {

fs::path game_in(const wchar_t* name)
{
    const fs::path game = fresh_dir(name) / L"game";
    touch(game / L"eldenring.exe", "game");
    return game;
}

std::string text_of(const fs::path& p)
{
    std::ifstream in(p, std::ios::binary);
    return std::string((std::istreambuf_iterator<char>(in)), {});
}

void write(const fs::path& p, std::string_view bytes)
{
    fs::create_directories(p.parent_path());
    std::ofstream(p, std::ios::binary) << bytes;
}

std::string utf16(const std::wstring& s)
{
    return std::string((const char*)s.data(), s.size() * sizeof(wchar_t));
}

bool zip(const fs::path& folder, const fs::path& file)
{
    fs::create_directories(file.parent_path());
    return run_tar(L"-a -cf \"" + file.native() + L"\" -C \"" + folder.native() + L"\" .");
}

std::vector<ModEntry> scan(const fs::path& game)
{
    return scan_mods(game, read_ini(game / L"mod_loader_config.ini"), SessionLog {});
}

const ModEntry* find(const std::vector<ModEntry>& mods, const char* name)
{
    const auto it = std::find_if(mods.begin(), mods.end(), [&](const ModEntry& m) { return m.name == name; });
    return it == mods.end() ? nullptr : &*it;
}

bool told(const InstallPlan& p, const char* name)
{
    return std::find(p.skipped.begin(), p.skipped.end(), name) != p.skipped.end();
}

void test_names_in_dll()
{
    const fs::path dll = fresh_dir(L"pkg_names") / L"a.dll";
    write(dll, std::string("MZ\0configs/x.ini\0metadata\0", 26) + utf16(L"Overlays") + std::string("\0\0mods\\Lang\\%s\0", 15) + utf16(L"\\MyIcons\\a.png"));
    const std::set<std::wstring> all { L"configs", L"data", L"overlays", L"lang", L"icons", L"myicons", L"absent" };
    CHECK((names_in_dll(dll, all) == std::set<std::wstring> { L"configs", L"overlays", L"lang", L"myicons" }));
    CHECK(names_in_dll(dll.parent_path() / L"none.dll", all).empty());
}

void test_parts_of_dll_mods()
{
    const fs::path game = game_in(L"pkg_parts"), dl = game.parent_path() / L"dl", mods = game / L"mods";
    write(dl / L"Bar\\PostureBar.dll", std::string("MZ\0", 3) + utf16(L"mods\\BarImages\\Boss.png"));
    touch(dl / L"Bar\\BarSettings.ini", "size=1");
    touch(dl / L"Bar\\BarImages\\Boss.png", "one");
    touch(dl / L"Bar\\Source\\main.cpp");
    touch(dl / L"Bar\\readme.txt");
    InstallPlan p = plan_install(game, dl / L"Bar");
    CHECK(p.error.empty() && p.kind == ModKind::Dll && p.name == "PostureBar" && p.parts.size() == 2);
    CHECK(told(p, "Source") && p.skipped.size() == 1); // a note is not worth telling
    CHECK(run_install(game, p));
    CHECK(fs::exists(mods / L"BarImages\\Boss.png") && fs::exists(mods / L"BarSettings.ini") && !fs::exists(mods / L"Source"));

    // The folder is no mod of its own, and the settings are the mod's.
    auto list = scan(game);
    CHECK(list.size() == 1 && list[0].name == "PostureBar" && list[0].enabled);
    const auto configs = mod_config_files(list[0]);
    CHECK(configs.size() == 1 && configs[0] == mods / L"BarSettings.ini");

    // An update brings its files again, and the user's settings stay.
    touch(mods / L"BarSettings.ini", "size=5");
    touch(dl / L"Bar\\BarImages\\Boss.png", "two");
    CHECK(run_install(game, plan_install(game, dl / L"Bar")));
    CHECK(text_of(mods / L"BarImages\\Boss.png") == "two" && text_of(mods / L"BarSettings.ini") == "size=5");

    // Another DLL mod that looks for the same folder: it stays until both are gone.
    write(dl / L"Two\\Second.dll", "MZ BarImages/x");
    touch(dl / L"Two\\BarImages\\More.png");
    CHECK(run_install(game, plan_install(game, dl / L"Two")));
    CHECK(fs::exists(mods / L"BarImages\\Boss.png") && fs::exists(mods / L"BarImages\\More.png"));
    const Ini ini = read_ini(game / L"mod_loader_config.ini");
    CHECK((part_owners(ini, "barimages") == std::vector<std::string> { "PostureBar", "Second" }));
    list = scan(game);
    CHECK(list.size() == 2 && find(list, "PostureBar"));
    CHECK(rename_mod(game, *find(list, "PostureBar"), "Bars").empty());
    CHECK((part_owners(read_ini(game / L"mod_loader_config.ini"), "BarImages") == std::vector<std::string> { "Bars", "Second" }));
    list = scan(game);
    CHECK(list.size() == 2 && find(list, "Bars") && find(list, "Second"));
    CHECK(remove_mod(game, *find(list, "Bars"), false));
    CHECK(fs::exists(mods / L"BarImages") && !fs::exists(mods / L"BarSettings.ini"));

    // A game file mod that happens to have the name: it gets another one, and the DLL's folder stays as it is.
    touch(dl / L"BarImages\\parts\\bd_m_1000.partsbnd.dcx");
    p = plan_install(game, dl / L"BarImages");
    CHECK(p.error.empty() && p.name == "BarImages (2)" && !p.exists && run_install(game, p));
    list = scan(game);
    CHECK(list.size() == 2 && find(list, "BarImages (2)"));
    CHECK(remove_mod(game, *find(list, "Second"), false));
    CHECK(!fs::exists(mods / L"BarImages") && part_owners(read_ini(game / L"mod_loader_config.ini"), "BarImages").empty());

    // The other way round: the folder is a mod already, so the DLL's own is not laid over it.
    touch(mods / L"Shared\\parts\\bd_m_1000.partsbnd.dcx", "mine");
    write(dl / L"Three\\Third.dll", "MZ Shared\\x");
    touch(dl / L"Three\\Shared\\x.txt");
    p = plan_install(game, dl / L"Three");
    CHECK(p.error.empty() && p.parts.empty() && told(p, "Shared"));

    // A changed config cannot make a part of another mod's files or of anything outside mods\.
    touch(mods / L"Other.dll");
    touch(mods / L"Other\\data.bin");
    touch(mods / L"Mine.dll");
    touch(game / L"mod_loader_config.ini", "[part_of]\nOther = Mine\nOther.dll = Mine\n..\\eldenring.exe = Mine\n.. = Mine\n. = Mine\n");
    list = scan(game);
    CHECK(find(list, "Mine") && mod_parts(game, read_ini(game / L"mod_loader_config.ini"), *find(list, "Mine")).empty());
}

void test_package_of_packages()
{
    const fs::path game = game_in(L"pkg_inner"), dl = game.parent_path() / L"dl", in = game.parent_path() / L"in";
    touch(in / L"low\\map\\m10\\a.mapbnd.dcx", "low");
    touch(in / L"high\\map\\m10\\a.mapbnd.dcx", "high");
    CHECK(zip(in / L"low", in / L"all\\LOD\\Low LOD.zip") && zip(in / L"high", in / L"all\\LOD\\High LOD.zip"));
    touch(in / L"all\\Broken.zip", "no zip");
    CHECK(zip(in / L"all", dl / L"Boost.zip"));
    const InstallPlan p = plan_install(game, dl / L"Boost.zip");
    CHECK(p.error.empty() && p.options.size() == 2 && told(p, "Broken.zip"));
    if (p.options.size() != 2) {
        return;
    }
    CHECK(p.options[0].name == "LOD / High LOD" && !p.options[0].excludes.empty());
    const InstallPlan q = choose_options(game, p, { 0 });
    CHECK(q.error.empty() && q.name == "Boost" && told(q, "Broken.zip") && run_install(game, q));
    CHECK(text_of(game / L"mods\\Boost\\map\\m10\\a.mapbnd.dcx") == "high" && !fs::exists(q.temp));

    // Only archives that do not open: the package is what is described, not an empty folder.
    touch(in / L"bad\\one.zip", "no zip");
    CHECK(zip(in / L"bad", dl / L"Bad.zip"));
    const InstallPlan bad = plan_install(game, dl / L"Bad.zip");
    CHECK(bad.unknown && bad.content_count == 1 && bad.skipped.empty());
}

void test_layouts()
{
    const fs::path game = game_in(L"pkg_layouts"), dl = game.parent_path() / L"dl", mods = game / L"mods";
    const auto put = [&](const fs::path& pkg) {
        const InstallPlan p = plan_install(game, dl / pkg);
        CHECK(p.error.empty() && run_install(game, p));
        return p;
    };
    // A game folder inside a folder whose name says nothing, with a spreadsheet beside it.
    touch(dl / L"Amber\\Game\\regulation.bin");
    touch(dl / L"Amber\\CSV's\\a.csv");
    CHECK(put(L"Amber").name == "Amber" && fs::exists(mods / L"Amber\\regulation.bin"));
    // A whole ModEngine2 in a folder, and a mod's name that is not in Latin letters.
    touch(dl / L"\u81EA\u4F5C\\ModEngine-2.0.0-preview3\\mod\\regulation.bin");
    touch(dl / L"\u81EA\u4F5C\\ModEngine-2.0.0-preview3\\modengine2\\bin\\modengine2.dll");
    CHECK(fs::exists(mods / wide(put(L"\u81EA\u4F5C").name) / L"regulation.bin") && fs::exists(mods / L"\u81EA\u4F5C\\regulation.bin"));
    // One language of the game's texts without its msg\.
    touch(dl / L"Chinese\\zhocn\\item.msgbnd.dcx");
    CHECK(put(L"Chinese").name == "Chinese" && fs::exists(mods / L"Chinese\\msg\\zhocn\\item.msgbnd.dcx"));
    // Its own loader and programs beside mods\: only the mods in it are wanted.
    touch(dl / L"Wide\\dinput8.dll");
    touch(dl / L"Wide\\mod_loader_config.ini");
    touch(dl / L"Wide\\toggle_anti_cheat.exe");
    touch(dl / L"Wide\\mods\\UltrawideFix.dll");
    touch(dl / L"Wide\\mods\\SkipIntro.dll");
    const InstallPlan wide_fix = put(L"Wide");
    CHECK(told(wide_fix, "toggle_anti_cheat.exe") && wide_fix.skipped.size() == 1);
    CHECK(fs::exists(mods / L"UltrawideFix.dll") && fs::exists(mods / L"SkipIntro.dll") && !fs::exists(game / L"dinput8.dll") && !fs::exists(game / L"toggle_anti_cheat.exe"));
    // A ModEngine2 pack with its regulation.bin beside it instead of in its mod\.
    touch(dl / L"Ascended\\regulation.bin", "values");
    touch(dl / L"Ascended\\ModEngine\\mod\\chr\\c0000.anibnd.dcx");
    touch(dl / L"Ascended\\ModEngine\\modengine2_launcher.exe");
    CHECK(put(L"Ascended").skipped.empty());
    CHECK(text_of(mods / L"Ascended\\regulation.bin") == "values" && fs::exists(mods / L"Ascended\\chr\\c0000.anibnd.dcx") && !fs::exists(mods / L"Ascended\\ModEngine"));
    // "Mod" and "mod" are one folder: what goes in is not told as left out.
    touch(dl / L"Torrent\\Mod\\action\\script\\a.hks");
    touch(dl / L"Torrent\\Mod\\readme.txt");
    CHECK(put(L"Torrent").skipped.empty() && fs::exists(mods / L"Torrent\\action\\script\\a.hks"));
    // Another loader whose mod\ only says "put your mods here".
    touch(dl / L"Lazy\\dinput8.dll");
    touch(dl / L"Lazy\\lazyLoad.ini");
    touch(dl / L"Lazy\\mod\\put mods here.txt");
    CHECK(plan_install(game, dl / L"Lazy").unknown);
}

void test_launcher_pack_brings_its_dlls()
{
    // Elden Ring Reforged: its launcher loads the DLLs from its own folder, away from mod\.
    const fs::path game = game_in(L"pkg_launcher"), dl = game.parent_path() / L"dl", pack = dl / L"pack", pkg = pack / L"ERRv2.3.11.4", mods = game / L"mods";
    touch(pkg / L"mod\\regulation.bin");
    touch(pkg / L"mod\\dll\\own.dll", "own");
    touch(pkg / L"dll\\optional\\erquestlog.dll");
    touch(pkg / L"internals\\launcher\\ReforgedLauncher.exe");
    touch(pkg / L"internals\\launcher\\libzstd.dll");
    touch(pkg / L"internals\\modengine\\bin\\win64\\me3.exe");
    touch(pkg / L"internals\\modengine\\bin\\win64\\me3_mod_host.dll");
    touch(pkg / L"internals\\modengine\\dll\\reforged.dll");
    touch(pkg / L"internals\\modengine\\dll\\ertransmogrify.dll");
    touch(pkg / L"internals\\modengine\\dll\\ertransmogrify.ini");
    touch(pkg / L"internals\\modengine\\dll\\own.dll", "launcher's");
    touch(pkg / L"internals\\addons\\Bars\\menu\\a.gfx");
    const InstallPlan p = plan_install(game, pack);
    CHECK(p.error.empty() && p.name == "ERR" && p.savefile == "ER0000.err" && !p.note.empty());
    CHECK(told(p, "dll\\optional") && told(p, "internals\\addons") && p.skipped.size() == 2);
    CHECK(run_install(game, p));
    const fs::path dll = mods / L"ERR\\dll";
    CHECK(fs::exists(dll / L"reforged.dll") && fs::exists(dll / L"ertransmogrify.dll") && fs::exists(dll / L"ertransmogrify.ini") && !fs::exists(dll / L"libzstd.dll"));
    CHECK(text_of(dll / L"own.dll") == "own"); // the mod's own comes first
    CHECK(!fs::exists(mods / L"ERR\\internals"));
    const auto list = scan(game);
    CHECK(list.size() == 1 && list[0].enabled && list[0].savefile == "ER0000.err");

    // Put in under its full name by an earlier version of this app: the next one still goes over it.
    fs::rename(mods / L"ERR", mods / L"ERRv2.3.11.4");
    CHECK(plan_install(game, pack).name == "ERRv2.3.11.4" && plan_install(game, pack).exists);

    // A launch file names DLLs lying elsewhere in the package.
    touch(dl / L"Vins\\mod\\chr\\a.chrbnd.dcx");
    touch(dl / L"Vins\\extra\\Bar.dll");
    touch(dl / L"Vins\\extra\\Bar.ini");
    touch(dl / L"Vins\\extra\\Unused.dll");
    touch(dl / L"Vins\\vins.me3", "# path = 'extra/Unused.dll'\n[[natives]]\npath = 'extra/Bar.dll'\n[[packages]]\npath = 'mod'\n[[natives]]\npath = '../../outside.dll'\n");
    touch(dl / L"outside.dll");
    CHECK(run_install(game, plan_install(game, dl / L"Vins")));
    CHECK(fs::exists(mods / L"Vins\\dll\\Bar.dll") && fs::exists(mods / L"Vins\\dll\\Bar.ini") && !fs::exists(mods / L"Vins\\dll\\Unused.dll") && !fs::exists(mods / L"Vins\\dll\\outside.dll"));
}

void test_save_package()
{
    const fs::path game = game_in(L"pkg_save"), dl = game.parent_path() / L"dl", in = game.parent_path() / L"in";
    touch(in / L"Level 125\\ER0000.sl2");
    touch(in / L"Level 125\\ER0000.sl2.bak");
    CHECK(zip(in, dl / L"Save.zip"));
    const InstallPlan p = plan_install(game, dl / L"Save.zip");
    CHECK(p.unknown && p.saves.size() == 1 && p.copies.empty());
    CHECK(!p.temp.empty() && fs::exists(p.saves[0])); // it stays: a character can be taken from it
    discard_install(p);
    CHECK(!fs::exists(p.temp));

    // The user wants a character: a mod next to the save is left alone, and a package without a save says so.
    touch(in / L"mod\\regulation.bin");
    CHECK(zip(in, dl / L"Both.zip"));
    InstallPlan both = plan_install(game, dl / L"Both.zip");
    CHECK(both.error.empty() && !both.copies.empty() && both.saves.empty());
    keep_only_saves(both);
    CHECK(!both.error.empty() && both.copies.empty() && both.saves.size() == 1 && fs::exists(both.saves[0]));
    discard_install(both);
    CHECK(!fs::exists(both.temp));
    touch(dl / L"only\\regulation.bin");
    CHECK(zip(dl / L"only", dl / L"Mod.zip"));
    InstallPlan none = plan_install(game, dl / L"Mod.zip");
    const fs::path temp = none.temp;
    CHECK(!temp.empty() && fs::exists(temp));
    keep_only_saves(none);
    CHECK(!none.error.empty() && !none.unknown && none.saves.empty() && none.temp.empty() && !fs::exists(temp));
    InstallPlan broken = plan_install(game, dl / L"missing.zip");
    const std::string why = broken.error;
    keep_only_saves(broken);
    CHECK(!why.empty() && broken.error == why && broken.saves.empty());
}

void test_names_without_version()
{
    CHECK(without_version("ERRv2.3.11.4") == "ERR" && without_version("Mod2v1.0") == "Mod2" && without_version("LevelV1.2") == "Level");
    CHECK(without_version("Rev2.0") == "Rev2.0" && without_version("Map for Goblins v1.17") == "Map for Goblins" && without_version("v1.2") == "v1.2");
}

} // namespace

void run_package_tests()
{
    test_names_in_dll();
    test_parts_of_dll_mods();
    test_package_of_packages();
    test_layouts();
    test_launcher_pack_brings_its_dlls();
    test_save_package();
    test_names_without_version();
}
