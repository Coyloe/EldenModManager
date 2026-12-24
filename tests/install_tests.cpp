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

// The install deletes its destination first, so a destination that is not one mod's own entry loses the user's files.
static void test_install_never_deletes_what_is_already_there()
{
    const fs::path game = game_in(L"inst_wipe");
    touch(game / L"mods\\Keep\\parts\\a.partsbnd.dcx", "keep");
    touch(game.parent_path() / L"dl\\pkg\\parts\\b.partsbnd.dcx");
    // "...zip" has the stem "..", which would make the destination mods\.. - the game folder itself.
    const fs::path zip = game.parent_path() / L"dl\\...zip";
    const std::wstring cmd = L"tar.exe -a -c -f \"" + zip.native() + L"\" -C \"" + (game.parent_path() / L"dl\\pkg").native() + L"\" parts";
    CHECK(_wsystem(cmd.c_str()) == 0);
    InstallPlan p = plan_install(game, zip);
    CHECK(!p.error.empty() && p.copies.empty());
    discard_install(p);

    // Adding an installed mod from its own place would delete it before copying it.
    const InstallPlan own = plan_install(game, game / L"mods\\Keep");
    CHECK(!own.error.empty() && own.copies.empty());
    touch(game / L"mods\\Tool.dll");
    CHECK(!plan_install(game, game / L"mods\\Tool.dll").error.empty());
    CHECK(fs::exists(game / L"mods\\Keep\\parts\\a.partsbnd.dcx") && fs::exists(game / L"mods\\Tool.dll"));
}

static void test_install_refuses_this_app()
{
    const fs::path game = game_in(L"inst_self"), dl = game.parent_path() / L"dl";
    touch(dl / L"EldenModManager.exe");
    touch(dl / L"EldenModManager (1).exe");
    touch(dl / L"EldenModManager-Setup.exe");
    touch(dl / L"pack\\EldenModManager.exe"); // the downloaded folder: app and loader together
    touch(dl / L"pack\\dinput8.dll");
    touch(dl / L"ersc_launcher.exe");
    for (const wchar_t* n : { L"EldenModManager.exe", L"EldenModManager (1).exe", L"EldenModManager-Setup.exe", L"pack" }) {
        const InstallPlan p = plan_install(game, dl / n);
        CHECK(p.error.find("Elden Mod Manager") != std::string::npos && p.copies.empty() && !run_install(game, p));
    }
    CHECK(plan_install(game, dl / L"ersc_launcher.exe").error.empty()); // other programs still go in
}

static void test_install_lists_programs_and_scripts()
{
    const fs::path game = game_in(L"inst_programs");
    const fs::path pack = game.parent_path() / L"dl\\Skin";
    touch(pack / L"parts\\a.partsbnd.dcx");
    touch(pack / L"parts\\Setup.EXE");
    touch(pack / L"run.bat");
    const InstallPlan p = plan_install(game, pack);
    CHECK(p.error.empty() && p.programs.size() == 2);

    touch(game.parent_path() / L"dl\\Plain\\Plain.dll");
    CHECK(plan_install(game, game.parent_path() / L"dl\\Plain").programs.empty()); // a DLL mod is not warned about
    touch(game.parent_path() / L"dl\\tool.exe");
    CHECK(plan_install(game, game.parent_path() / L"dl\\tool.exe").programs.size() == 1);
}

void run_install_tests()
{
    test_install_refuses_this_app();
    test_install_lists_programs_and_scripts();
    test_install_never_deletes_what_is_already_there();
    test_install_me3_pack_keeps_its_own_save();
    test_install_lone_exe_goes_to_game_folder();
    test_install_launcher_and_folder_pack_goes_to_game_folder();
    test_install_proxy_dll_pack_goes_to_game_folder();
    test_install_never_replaces_game_files();
}
