// Packages that only work from the game folder itself: programs, launcher + folder packs, proxy DLLs.
#include "check.h"

using namespace mgr;

static fs::path game_in(const wchar_t* name)
{
    fs::path game = fresh_dir(name) / L"game";
    touch(game / L"eldenring.exe", "game");
    return game;
}

static void test_install_lone_exe_goes_to_game_folder()
{
    const fs::path game = game_in(L"inst_exe");
    touch(game.parent_path() / L"dl\\offline_launcher.exe");
    InstallPlan p = plan_install(game, game.parent_path() / L"dl\\offline_launcher.exe");
    CHECK(p.error.empty() && p.game_folder && p.name == "offline_launcher");
    CHECK(run_install(game, p));
    CHECK(fs::exists(game / L"offline_launcher.exe"));
    CHECK(!fs::exists(game / L"mods\\offline_launcher.exe"));
}

static void test_install_launcher_and_folder_pack_goes_to_game_folder()
{
    // Seamless-style: launcher exe next to the folder holding its DLL; both belong beside eldenring.exe.
    const fs::path game = game_in(L"inst_launcher");
    const fs::path pkg = game.parent_path() / L"dl\\Coop";
    touch(pkg / L"Coop\\coop_launcher.exe");
    touch(pkg / L"Coop\\CoopMod\\coop.dll");
    touch(pkg / L"Coop\\CoopMod\\coop_settings.ini");
    touch(pkg / L"Coop\\readme.txt");
    InstallPlan p = plan_install(game, pkg);
    CHECK(p.error.empty() && p.game_folder && p.name == "Coop" && !p.exists);
    CHECK(run_install(game, p));
    CHECK(fs::exists(game / L"coop_launcher.exe") && fs::exists(game / L"CoopMod\\coop.dll"));
    CHECK(!fs::exists(game / L"readme.txt")); // notes stay in the package
    CHECK(plan_install(game, pkg).exists);    // a second install asks before overwriting
}

static void test_install_proxy_dll_pack_goes_to_game_folder()
{
    const fs::path game = game_in(L"inst_proxy");
    const fs::path pkg = game.parent_path() / L"dl\\Upscaler";
    touch(pkg / L"dxgi.dll");
    touch(pkg / L"libxess.dll");
    touch(pkg / L"Upscaler.ini");
    InstallPlan p = plan_install(game, pkg);
    CHECK(p.error.empty() && p.game_folder);
    CHECK(run_install(game, p));
    CHECK(fs::exists(game / L"dxgi.dll") && fs::exists(game / L"libxess.dll") && !fs::exists(game / L"mods\\libxess.dll"));
}

static void test_install_never_replaces_game_files()
{
    const fs::path game = game_in(L"inst_guard");
    const fs::path pkg = game.parent_path() / L"dl\\Bad";
    touch(pkg / L"tool.exe");
    touch(pkg / L"eldenring.exe", "evil");
    InstallPlan p = plan_install(game, pkg);
    CHECK(!p.error.empty() && p.copies.empty());
    CHECK(!plan_install(game, game.parent_path() / L"dl\\Bad\\eldenring.exe").error.empty());
    std::ifstream in(game / L"eldenring.exe");
    std::string body((std::istreambuf_iterator<char>(in)), {});
    CHECK(body == "game");
}

static void test_install_me3_pack_keeps_its_own_save()
{
    // Convergence-style: mod\ (with dll\), me3\ profiles; the plain profile names its own save file.
    const fs::path game = game_in(L"inst_me3");
    const fs::path pkg = game.parent_path() / L"dl\\ConvergenceER";
    touch(pkg / L"mod\\regulation.bin");
    touch(pkg / L"mod\\dll\\ErdTools.dll");
    touch(pkg / L"me3\\Windows\\me3.exe");
    touch(pkg / L"me3\\convergence - seamless.me3", "profileVersion = \"v1\"\n[[natives]]\npath = 'x.dll'\n");
    touch(pkg / L"me3\\convergence.me3", "profileVersion = \"v1\"\nsavefile = \"ER0000.cnv\"\n");
    touch(pkg / L"Start_Convergence.bat");
    InstallPlan p = plan_install(game, pkg);
    CHECK(p.error.empty() && !p.game_folder && p.kind == ModKind::Files && p.savefile == "ER0000.cnv");
    CHECK(run_install(game, p));
    CHECK(fs::exists(game / L"mods\\ConvergenceER\\dll\\ErdTools.dll") && !fs::exists(game / L"mods\\ConvergenceER\\me3"));

    const Ini ini = read_ini(game / L"mod_loader_config.ini");
    CHECK(ini_get(ini, "savefile", "ConvergenceER") && *ini_get(ini, "savefile", "ConvergenceER") == "ER0000.cnv");
    auto mods = scan_mods(game, ini, SessionLog {});
    CHECK(mods.size() == 1 && mods[0].savefile == "ER0000.cnv");
    CHECK(remove_mod(game, mods[0], false));
    CHECK(!ini_get(read_ini(game / L"mod_loader_config.ini"), "savefile", "ConvergenceER"));

    // A profile naming a path is ignored: the name comes from a download.
    touch(pkg / L"me3\\convergence.me3", "savefile = \"..\\\\..\\\\x.sl2\"\n");
    CHECK(me3_savefile(pkg).empty());
}

void run_install_tests()
{
    test_install_me3_pack_keeps_its_own_save();
    test_install_lone_exe_goes_to_game_folder();
    test_install_launcher_and_folder_pack_goes_to_game_folder();
    test_install_proxy_dll_pack_goes_to_game_folder();
    test_install_never_replaces_game_files();
}
