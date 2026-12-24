// Manager core tests. Runs from build\Release, next to the freshly built dinput8.dll.
#include "check.h"
#include "contract.h"

using namespace mgr;

void run_external_tests();          // external_tests.cpp
void dump_external(const char* dir); // external_tests.cpp
void run_eac_tests();               // eac_tests.cpp
void run_save_tests();              // save_tests.cpp
void dump_save(const char* path);   // save_tests.cpp
void run_save_manager_tests();      // save_manager_tests.cpp
void run_save_editor_tests();       // save_editor_tests.cpp
void run_setup_tests();             // setup_tests.cpp
void run_conflict_tests();          // conflict_tests.cpp
void run_install_tests();           // install_tests.cpp
void run_integrity_tests();         // integrity_tests.cpp
void run_mod_config_tests();        // mod_config_tests.cpp
void run_model_tests();             // model_tests.cpp
void run_preview_tests();           // preview_tests.cpp
void run_crash_tests();             // crash_tests.cpp
void run_library_tests();           // library_tests.cpp
void run_update_tests();            // update_tests.cpp
void run_mod_backup_tests();        // mod_backup_tests.cpp
void run_coop_tests();              // coop_tests.cpp
void run_profile_tests();           // profile_tests.cpp
void run_regulation_tests();
void run_originals_tests();         // originals_tests.cpp
void run_text_merge_tests();
void run_pack_merge_tests();        // pack_merge_tests.cpp
void run_option_tests();
void run_package_tests();           // package_tests.cpp
void run_randomizer_tests();        // randomizer_tests.cpp
void run_previous_tests();          // previous_tests.cpp
void run_nexus_tests();             // nexus_tests.cpp
void run_help_tests();              // help_tests.cpp
void run_facts_tests();             // facts_tests.cpp
void run_lang_tests();              // lang_tests.cpp
void dump_texts(const fs::path& game, const fs::path& out);
void dump_text_changes(const fs::path& game, const fs::path& file);      // regulation_tests.cpp
void dump_regulation(const char* in, const char* out);
void dump_merge(int count, char** files);
void run_extras_tests();            // extras_tests.cpp

void test_steam_ready_needs_a_live_steam_and_a_user()
{
    auto names = [](uint32_t pid) -> std::wstring {
        return pid == 100 ? LR"(C:\Program Files (x86)\Steam\STEAM.exe)" : pid == 200 ? LR"(C:\Windows\notepad.exe)" : L"";
    };
    CHECK(mgr::steam_ready(100, 891, names));
    CHECK(!mgr::steam_ready(100, 0, names));   // client up, nobody signed in yet
    CHECK(!mgr::steam_ready(300, 891, names)); // stale pid left in the registry after Steam exited
    CHECK(!mgr::steam_ready(200, 891, names)); // pid reused by another program
    CHECK(!mgr::steam_ready(0, 891, names));
}

static void test_parse_steam_libraries()
{
    const char* vdf = R"("libraryfolders"
{
	"0"
	{
		"path"		"C:\\Program Files (x86)\\Steam"
		"apps" { "228980" "1" }
	}
	"1"
	{
		"path"		"D:\\SteamLibrary"
	}
})";
    auto libs = parse_steam_libraries(vdf);
    CHECK(libs.size() == 2);
    CHECK(libs.size() == 2 && libs[0] == fs::path(L"C:\\Program Files (x86)\\Steam"));
    CHECK(libs.size() == 2 && libs[1] == fs::path(L"D:\\SteamLibrary"));
    CHECK(parse_steam_libraries("").empty());
}

static void test_find_game_in_libraries()
{
    fs::path lib1 = fresh_dir(L"lib1");
    fs::path lib2 = fresh_dir(L"lib2");
    touch(lib2 / L"steamapps\\common\\ELDEN RING\\Game\\eldenring.exe");

    auto game = find_game_in_libraries({ lib1, lib2 });
    CHECK(game.has_value() && *game == lib2 / L"steamapps\\common\\ELDEN RING\\Game");
    CHECK(!find_game_in_libraries({ lib1 }).has_value());
}

static void test_version_string()
{
    CHECK(version_string(0x0001000100000000ull) == "1.1.0.0");
    CHECK(version_string(0x0002000600010003ull) == "2.6.1.3");
    CHECK(game_version(0x0002000600010000ull) == "1.16.1");
    CHECK(game_version(0x0002000700020000ull) == "1.17.2");
    CHECK(game_version(0x0002000000000000ull) == "1.10");
    CHECK(game_version(0x0001000900000000ull) == "1.09");
    CHECK(game_version(0x0003000100000000ull) == "3.1.0.0");
}

static void test_read_file_version_of_built_loader()
{
    auto v = read_file_version(exe_dir() / L"dinput8.dll");
    CHECK(v.has_value());
    CHECK(v && v->product == L"Elden Mod Loader");
    CHECK(v && version_string(v->version) == LOADER_VERSION_STR ".0");
    CHECK(!read_file_version(exe_dir() / L"no_such_file.dll").has_value());
}

static void test_loader_state()
{
    fs::path game = fresh_dir(L"game");
    const uint64_t ours = read_file_version(exe_dir() / L"dinput8.dll").value_or(FileVersion {}).version;

    CHECK(loader_state(game, ours) == LoaderState::Missing);

    touch(game / L"dinput8.dll", "someone else's dll");
    CHECK(loader_state(game, ours) == LoaderState::Foreign);

    fs::copy_file(exe_dir() / L"dinput8.dll", game / L"dinput8.dll", fs::copy_options::overwrite_existing);
    CHECK(loader_state(game, ours) == LoaderState::Installed);
    CHECK(loader_state(game, ours + 1) == LoaderState::Outdated);
}

static void test_parse_session_log_keeps_last_session_only()
{
    const char* text =
        "SESSION\t2026-12-01 10:00:00\t1.0.0\n"
        "LOADED\tOld\n"
        "SESSION\t2026-12-05 18:30:00\t1.1.0\n"
        "DISABLED\tB\n"
        "Hook CreateFileW: MH_OK\n"
        "FILES\tMy Mod\t12\n"
        "LOADED\tA\n"
        "FAILED\tBroken\t126\n";
    SessionLog log = parse_session_log(text);
    CHECK(log.present);
    CHECK(log.started == "2026-12-05 18:30:00");
    CHECK(log.version == "1.1.0");
    CHECK(log.loaded.count("A") == 1 && log.loaded.count("Old") == 0);
    CHECK(log.failed.count("Broken") == 1 && log.failed["Broken"] == "126");
    CHECK(log.files.count("My Mod") == 1 && log.files["My Mod"] == "12");
    CHECK(!parse_session_log("").present);
    CHECK(!log.crash);
}

static void test_parse_session_log_reads_game_version_and_hook_failures()
{
    SessionLog log = parse_session_log("SESSION\tt\t1.6.0\t2.6.1.0\nHOOKFAIL\tvirtual_to_archive_path\tpattern not found\nHOOKFAIL\tCreateFileW\tMH_ERROR_UNSUPPORTED_FUNCTION\n");
    CHECK(log.game_version == "2.6.1.0");
    CHECK(log.hook_failed.size() == 2 && log.hook_failed["virtual_to_archive_path"] == "pattern not found");
    log = parse_session_log("SESSION\tt\t1.5.0\nLOADED\tA\n"); // a log from an older loader has neither
    CHECK(log.game_version.empty() && log.hook_failed.empty());
    log = parse_session_log("SESSION\ta\t1\t1.0.0.0\nHOOKFAIL\tx\ty\nSESSION\tb\t1\t1.0.0.0\n");
    CHECK(log.hook_failed.empty()); // an older session's failures do not count
}

static void test_parse_session_log_reads_crash_line()
{
    SessionLog log = parse_session_log("SESSION\tt\t1.1.0\nLOADED\tFps\nCRASH\tFps\tFps.dll\t0xC0000005\t0x7FF612345678\n");
    CHECK(log.crash && log.crash->mod == "Fps" && log.crash->module == "Fps.dll");
    CHECK(log.crash && log.crash->code == "0xC0000005" && log.crash->address == "0x7FF612345678");
    log = parse_session_log("SESSION\tt\t1.1.0\nCRASH\t-\teldenring.exe\t0xC00000FD\t0x1\n");
    CHECK(log.crash && log.crash->mod.empty() && log.crash->module == "eldenring.exe");
    log = parse_session_log("SESSION\ta\t1\nCRASH\tFps\tFps.dll\t0xC0000005\t0x1\nSESSION\tb\t1\n");
    CHECK(!log.crash); // an older session's crash does not count
    CHECK(crash_code_text("0xC0000005").find("bellek") != std::string::npos);
    CHECK(crash_code_text("0xc00000fd").find("yığın") != std::string::npos);
    CHECK(crash_code_text("0x12345678") == "0x12345678");
}

static const ModEntry* find_mod(const std::vector<ModEntry>& mods, const char* name)
{
    for (const auto& m : mods) {
        if (m.name == name) {
            return &m;
        }
    }
    return nullptr;
}

static void test_scan_mods_lists_dll_and_file_mods_with_last_session()
{
    fs::path game = fresh_dir(L"scan");
    touch(game / L"mods\\A.dll");
    touch(game / L"mods\\A\\load.txt", "1"); // companion folder of A.dll, not a file mod
    touch(game / L"mods\\B.dll");
    touch(game / L"mods\\Z\\regulation.bin");
    touch(game / L"mods\\Y\\parts\\x.dcx");
    touch(game / L"mods\\Y\\parts\\y.dcx");
    std::ofstream(game / L"cfg.ini") << "[disabled]\nB\n";
    const Ini ini = read_ini(game / L"cfg.ini");
    const SessionLog log = parse_session_log("SESSION\tt\t1.1.0\nLOADED\tA\nFILES\tZ\t1\n");

    auto mods = scan_mods(game, ini, log);
    CHECK(mods.size() == 4);
    const ModEntry* a = find_mod(mods, "A");
    const ModEntry* b = find_mod(mods, "B");
    const ModEntry* y = find_mod(mods, "Y");
    const ModEntry* z = find_mod(mods, "Z");
    CHECK(a && a->kind == ModKind::Dll && a->enabled && a->order == 1 && a->last == LastSession::Loaded);
    CHECK(b && b->kind == ModKind::Dll && !b->enabled && b->last == LastSession::NotSeen);
    CHECK(y && y->kind == ModKind::Files && y->enabled && y->order == 0 && y->file_count == 2 && y->last == LastSession::NotSeen);
    CHECK(z && z->kind == ModKind::Files && z->enabled && z->order == 1 && z->last == LastSession::Loaded);
}

static void test_scan_mods_respects_files_list()
{
    fs::path game = fresh_dir(L"scan_files");
    touch(game / L"mods\\Z\\regulation.bin");
    touch(game / L"mods\\Y\\parts\\x.dcx");
    std::ofstream(game / L"cfg.ini") << "[files]\nZ = mods\\Z\n";
    auto mods = scan_mods(game, read_ini(game / L"cfg.ini"), SessionLog {});
    const ModEntry* y = find_mod(mods, "Y");
    const ModEntry* z = find_mod(mods, "Z");
    CHECK(z && z->enabled && z->order == 0);
    CHECK(y && !y->enabled); // not in [files], so the loader skips it
}

static void test_scan_mods_failed_dll_carries_error()
{
    fs::path game = fresh_dir(L"scan_failed");
    touch(game / L"mods\\Broken.dll");
    auto mods = scan_mods(game, Ini {}, parse_session_log("SESSION\tt\t1.1.0\nFAILED\tBroken\t126\n"));
    CHECK(mods.size() == 1 && mods[0].last == LastSession::Failed && mods[0].last_detail == "126");
}

static std::string read_all(const fs::path& p)
{
    std::ifstream in(p, std::ios::binary);
    return std::string((std::istreambuf_iterator<char>(in)), {});
}

static std::vector<ModEntry> scan(const fs::path& game)
{
    return scan_mods(game, read_ini(game / L"mod_loader_config.ini"), SessionLog {});
}

static void test_set_section_lines_keeps_comments_and_other_sections()
{
    const char* text = "; header\n[modloader]\nload_delay = 5000\n\n[disabled]\n; one per line\nOld\n\n[files]\n; c\n";
    std::string out = set_section_lines(text, "disabled", { "A", "B" });
    CHECK(out.find("; header") != std::string::npos);
    CHECK(out.find("load_delay = 5000") != std::string::npos);
    CHECK(out.find("; one per line") != std::string::npos);
    CHECK(out.find("Old") == std::string::npos);
    CHECK(out.find("[files]\n; c") != std::string::npos);

    std::ofstream(fresh_dir(L"ini") / L"x.ini") << out;
    Ini ini = read_ini(fs::temp_directory_path() / L"elden_manager_tests\\ini\\x.ini");
    CHECK(ini["disabled"].size() == 2 && ini["disabled"][0].first == "A" && ini["disabled"][1].first == "B");
    CHECK(ini_get(ini, "modloader", "load_delay") && *ini_get(ini, "modloader", "load_delay") == "5000");

    std::string appended = set_section_lines("[modloader]\nx = 1\n", "files", { "Z = mods\\Z" });
    CHECK(appended.find("[files]\nZ = mods\\Z") != std::string::npos);
    CHECK(appended.find("x = 1") != std::string::npos);
}

static void test_toggle_dll_mod_writes_disabled()
{
    fs::path game = fresh_dir(L"toggle_dll");
    touch(game / L"mods\\A.dll");
    std::ofstream(game / L"mod_loader_config.ini") << "; keep me\n[modloader]\nload_delay = 100\n";

    CHECK(set_enabled(game, scan(game)[0], false));
    CHECK(!scan(game)[0].enabled);
    CHECK(read_all(game / L"mod_loader_config.ini").find("; keep me") != std::string::npos);
    CHECK(set_enabled(game, scan(game)[0], true));
    CHECK(scan(game)[0].enabled);
}

static void test_enable_unlisted_file_mod_adds_it_and_keeps_others_off()
{
    fs::path game = fresh_dir(L"toggle_files");
    touch(game / L"mods\\Z\\regulation.bin");
    touch(game / L"mods\\Y\\parts\\x.dcx");
    touch(game / L"mods\\X\\parts\\y.dcx");
    std::ofstream(game / L"mod_loader_config.ini") << "[files]\nZ = mods\\Z\n";

    auto mods = scan(game);
    const ModEntry* y = find_mod(mods, "Y");
    CHECK(y && !y->enabled);
    CHECK(y && set_enabled(game, *y, true));

    mods = scan(game);
    CHECK(find_mod(mods, "Z") && find_mod(mods, "Z")->enabled && find_mod(mods, "Z")->order == 0);
    CHECK(find_mod(mods, "Y") && find_mod(mods, "Y")->enabled);
    CHECK(find_mod(mods, "X") && !find_mod(mods, "X")->enabled); // untouched, still off
}

static void test_move_file_mod_up_changes_priority()
{
    fs::path game = fresh_dir(L"move_files");
    touch(game / L"mods\\Y\\a");
    touch(game / L"mods\\Z\\b");
    auto mods = scan(game);
    CHECK(find_mod(mods, "Z") && find_mod(mods, "Z")->order == 1);
    CHECK(move_mod(game, *find_mod(mods, "Z"), -1));
    mods = scan(game);
    CHECK(find_mod(mods, "Z") && find_mod(mods, "Z")->order == 0 && find_mod(mods, "Z")->enabled);
    CHECK(find_mod(mods, "Y") && find_mod(mods, "Y")->order == 1 && find_mod(mods, "Y")->enabled);
    CHECK(!move_mod(game, *find_mod(mods, "Z"), -1)); // already first
}

static void test_move_dll_mod_renumbers_load_order()
{
    fs::path game = fresh_dir(L"move_dll");
    touch(game / L"mods\\A.dll");
    touch(game / L"mods\\B.dll");
    touch(game / L"mods\\C.dll");
    std::ofstream(game / L"mod_loader_config.ini") << "[loadorder]\nA = 1\nB = 2\nC = 2\n";
    CHECK(move_mod(game, *find_mod(scan(game), "C"), -1));
    auto mods = scan(game);
    CHECK(mods.size() == 3 && mods[0].name == "A" && mods[1].name == "C" && mods[2].name == "B");
    CHECK(mods.size() == 3 && mods[0].order == 1 && mods[1].order == 2 && mods[2].order == 3);
    CHECK(move_mod(game, *find_mod(mods, "B"), -2)); // "En üste": the others keep their order
    mods = scan(game);
    CHECK(mods.size() == 3 && mods[0].name == "B" && mods[1].name == "A" && mods[2].name == "C");
}

static void test_conflicts_count_enabled_file_mods_only_winner_first()
{
    fs::path game = fresh_dir(L"conflicts");
    touch(game / L"mods\\Hi\\parts\\a.dcx");
    touch(game / L"mods\\Lo\\Parts\\A.dcx"); // same file, other case
    touch(game / L"mods\\Lo\\parts\\b.dcx");
    touch(game / L"mods\\Off\\parts\\b.dcx");
    std::ofstream(game / L"cfg.ini") << "[files]\nHi = mods\\Hi\nLo = mods\\Lo\nOff = mods\\Off\n[disabled]\nOff\n";
    auto mods = scan_mods(game, read_ini(game / L"cfg.ini"), SessionLog {});

    const Conflicts c = find_conflicts(mods);
    CHECK(c.size() == 1); // b.dcx only clashes with a disabled mod
    auto it = c.find(L"parts\\a.dcx");
    CHECK(it != c.end() && it->second == std::vector<std::string>({ "Hi", "Lo" }));
}

static void test_remove_dll_mod_deletes_its_folder_and_entries()
{
    fs::path game = fresh_dir(L"remove");
    touch(game / L"mods\\A.dll");
    touch(game / L"mods\\A\\config.ini");
    touch(game / L"mods\\B.dll");
    std::ofstream(game / L"mod_loader_config.ini") << "[loadorder]\nA.dll = 1\n[disabled]\nA\n";
    CHECK(remove_mod(game, *find_mod(scan(game), "A"), false));
    CHECK(!fs::exists(game / L"mods\\A.dll") && !fs::exists(game / L"mods\\A"));
    CHECK(fs::exists(game / L"mods\\B.dll"));
    const Ini ini = read_ini(game / L"mod_loader_config.ini");
    CHECK(!ini_get(ini, "disabled", "A") && !ini_get(ini, "loadorder", "A.dll"));
}

// --- install ---

static fs::path install_game(const wchar_t* name)
{
    fs::path game = fresh_dir(name) / L"game";
    touch(game / L"eldenring.exe");
    return game;
}

static void test_install_single_dll()
{
    fs::path game = install_game(L"inst_dll");
    touch(game.parent_path() / L"dl\\Fps.dll");
    InstallPlan p = plan_install(game, game.parent_path() / L"dl\\Fps.dll");
    CHECK(p.error.empty() && p.kind == ModKind::Dll && p.name == "Fps" && !p.exists);
    CHECK(run_install(game, p));
    CHECK(fs::exists(game / L"mods\\Fps.dll"));
}

static void test_install_wrapped_dll_with_its_folder()
{
    fs::path game = install_game(L"inst_dllfolder");
    fs::path pkg = game.parent_path() / L"dl\\Pack";
    touch(pkg / L"Coop\\Coop.dll");
    touch(pkg / L"Coop\\Coop\\settings.ini");
    touch(pkg / L"Coop\\dinput8.dll"); // another loader: never copied
    InstallPlan p = plan_install(game, pkg);
    CHECK(p.error.empty() && p.kind == ModKind::Dll && p.name == "Coop");
    CHECK(run_install(game, p));
    CHECK(fs::exists(game / L"mods\\Coop.dll") && fs::exists(game / L"mods\\Coop\\settings.ini"));
    CHECK(!fs::exists(game / L"mods\\dinput8.dll"));
}

static void test_install_file_mod_folder_and_enable_it_in_files_list()
{
    fs::path game = install_game(L"inst_files");
    touch(game / L"mods\\Old\\regulation.bin");
    std::ofstream(game / L"mod_loader_config.ini") << "[files]\nOld = mods\\Old\n";
    fs::path pkg = game.parent_path() / L"dl\\Maps";
    touch(pkg / L"menu\\m.dcx");
    InstallPlan p = plan_install(game, pkg);
    CHECK(p.error.empty() && p.kind == ModKind::Files && p.name == "Maps");
    CHECK(run_install(game, p));
    CHECK(fs::exists(game / L"mods\\Maps\\menu\\m.dcx"));
    const ModEntry* m = find_mod(scan(game), "Maps");
    CHECK(m && m->enabled); // [files] existed, so the new mod had to be added to it
}

static void test_install_modengine2_package_takes_mod_folder()
{
    fs::path game = install_game(L"inst_me2");
    fs::path pkg = game.parent_path() / L"dl\\Convergence";
    touch(pkg / L"modengine2_launcher.exe");
    touch(pkg / L"modengine2\\bin\\modengine2.dll");
    touch(pkg / L"mod\\regulation.bin");
    InstallPlan p = plan_install(game, pkg);
    CHECK(p.error.empty() && p.kind == ModKind::Files && p.name == "Convergence");
    CHECK(run_install(game, p));
    CHECK(fs::exists(game / L"mods\\Convergence\\regulation.bin"));
    CHECK(!fs::exists(game / L"mods\\Convergence\\modengine2_launcher.exe"));
}

static void test_install_wrapped_zip_and_clean_temp()
{
    fs::path game = install_game(L"inst_zip");
    fs::path src = game.parent_path() / L"src";
    touch(src / L"Nice Mod\\parts\\a.dcx");
    fs::path zip = game.parent_path() / L"dl_123.zip";
    const std::wstring cmd = L"tar.exe -a -cf \"" + zip.native() + L"\" -C \"" + src.native() + L"\" \"Nice Mod\"";
    CHECK(_wsystem(cmd.c_str()) == 0);
    InstallPlan p = plan_install(game, zip);
    CHECK(p.error.empty() && p.kind == ModKind::Files && p.name == "Nice Mod");
    CHECK(!p.temp.empty() && fs::exists(p.temp));
    CHECK(run_install(game, p));
    CHECK(fs::exists(game / L"mods\\Nice Mod\\parts\\a.dcx"));
    CHECK(!fs::exists(p.temp));
}

static void test_install_loose_game_files_go_to_their_folder()
{
    // Skin replacers ship bare "*.partsbnd.dcx" files meant for Game\parts\.
    fs::path game = install_game(L"inst_loose");
    fs::path pkg = game.parent_path() / L"dl\\Skin";
    touch(pkg / L"bd_f_0000.partsbnd.dcx");
    touch(pkg / L"c2010.chrbnd.dcx");
    touch(pkg / L"readme.txt");
    InstallPlan p = plan_install(game, pkg);
    CHECK(p.error.empty() && p.kind == ModKind::Files && p.name == "Skin");
    CHECK(run_install(game, p));
    CHECK(fs::exists(game / L"mods\\Skin\\parts\\bd_f_0000.partsbnd.dcx"));
    CHECK(fs::exists(game / L"mods\\Skin\\chr\\c2010.chrbnd.dcx"));
    CHECK(!fs::exists(game / L"mods\\Skin\\readme.txt"));
    CHECK(fs::exists(pkg / L"bd_f_0000.partsbnd.dcx")); // the user's folder is left as it was
    CHECK(!p.temp.empty() && !fs::exists(p.temp));
}

static void test_install_game_files_in_option_subfolders_are_merged()
{
    // Armor packs ship one subfolder per piece ("Arms Slot\parts\...", "Mirror\Hair\parts\..."); all of them install.
    fs::path game = install_game(L"inst_slots");
    fs::path pkg = game.parent_path() / L"dl\\Marika";
    touch(pkg / L"Arms Slot\\parts\\am_m_1250.partsbnd.dcx");
    touch(pkg / L"Mirror\\Hair\\parts\\hr_a_0109.partsbnd.dcx");
    InstallPlan p = plan_install(game, pkg);
    CHECK(p.error.empty() && p.kind == ModKind::Files && p.name == "Marika");
    CHECK(run_install(game, p));
    CHECK(fs::exists(game / L"mods\\Marika\\parts\\am_m_1250.partsbnd.dcx"));
    CHECK(fs::exists(game / L"mods\\Marika\\parts\\hr_a_0109.partsbnd.dcx"));

    // Two variants of the same file: refuse rather than pick one silently.
    fs::path twin = game.parent_path() / L"dl\\Twin";
    touch(twin / L"Red\\parts\\bd_f_0000.partsbnd.dcx");
    touch(twin / L"Blue\\parts\\bd_f_0000.partsbnd.dcx");
    CHECK(plan_install(game, twin).options.size() == 2 && !run_install(game, plan_install(game, twin))); // asked, never guessed
}

static void test_install_refuses_unknown_package()
{
    fs::path game = install_game(L"inst_unknown");
    touch(game.parent_path() / L"dl\\Stuff\\readme.txt");
    InstallPlan p = plan_install(game, game.parent_path() / L"dl\\Stuff");
    CHECK(!p.error.empty() && p.copies.empty());
    CHECK(!plan_install(game, game.parent_path() / L"dl\\Stuff\\readme.txt").error.empty());
}

static void test_install_existing_mod_needs_overwrite()
{
    fs::path game = install_game(L"inst_exists");
    touch(game / L"mods\\Maps\\stale.dcx");
    fs::path pkg = game.parent_path() / L"dl\\Maps";
    touch(pkg / L"menu\\m.dcx");
    InstallPlan p = plan_install(game, pkg);
    CHECK(p.error.empty() && p.exists);
    CHECK(run_install(game, p));
    CHECK(fs::exists(game / L"mods\\Maps\\menu\\m.dcx") && !fs::exists(game / L"mods\\Maps\\stale.dcx"));
}

static void test_install_loader_copies_bundled_dll()
{
    fs::path game = install_game(L"inst_loader");
    const uint64_t ours = read_file_version(exe_dir() / L"dinput8.dll")->version;
    CHECK(loader_state(game, ours) == LoaderState::Missing);
    CHECK(install_loader(game, exe_dir() / L"dinput8.dll"));
    CHECK(loader_state(game, ours) == LoaderState::Installed);
}

static void test_coop_list_is_separate_from_the_main_list()
{
    fs::path game = fresh_dir(L"toggle_coop");
    touch(game / L"mods\\A.dll");
    touch(game / L"mods\\B.dll");
    touch(game / L"mods\\Z\\regulation.bin");
    touch(game / L"mods\\Y\\parts\\x.dcx");
    std::ofstream(game / L"mod_loader_config.ini") << "; keep me\n[files]\nZ = mods\\Z\n[disabled]\nB\n";
    const auto coop = [&] { return scan_mods(game, coop_ini(read_ini(game / L"mod_loader_config.ini")), SessionLog {}); };
    const auto on = [](const std::vector<ModEntry>& mods, const char* name) {
        const ModEntry* m = find_mod(mods, name);
        return m && m->enabled;
    };
    CHECK(on(coop(), "A") && !on(coop(), "B")); // no co-op list yet: the main switches

    auto mods = coop();
    CHECK(set_coop_enabled(game, *find_mod(mods, "B"), true));
    CHECK(on(coop(), "B") && !on(scan(game), "B"));
    mods = coop();
    CHECK(set_coop_enabled(game, *find_mod(mods, "A"), false));
    CHECK(!on(coop(), "A") && on(scan(game), "A"));

    mods = coop();
    CHECK(set_coop_enabled(game, *find_mod(mods, "Y"), true)); // unlisted folder: on in co-op only
    CHECK(on(coop(), "Y") && !on(scan(game), "Y") && on(scan(game), "Z"));

    CHECK(set_enabled(game, scan(game)[0], false)); // the main list never rewrites the co-op one
    CHECK(on(coop(), "B") && on(coop(), "Y"));
    CHECK(read_all(game / L"mod_loader_config.ini").find("; keep me") != std::string::npos);
}

int main(int argc, char** argv)
{
    if (argc == 4 && std::string_view(argv[1]) == "reg") {
        dump_regulation(argv[2], argv[3]);
        return 0;
    }
    if (argc == 4 && std::string_view(argv[1]) == "texts") {
        dump_texts(argv[2], argv[3]);
        return 0;
    }
    if (argc == 4 && std::string_view(argv[1]) == "textdiff") {
        dump_text_changes(argv[2], argv[3]);
        return 0;
    }
    if (argc >= 4 && std::string_view(argv[1]) == "merge") { // game file, output, then mod files, winner first
        dump_merge(argc - 2, argv + 2);
        return 0;
    }
    if (argc > 1) { // read only: a .sl2 / .co2 save, or the other-mods scan of a real game folder
        const fs::path arg(argv[1]);
        if (arg.extension() == ".sl2" || arg.extension() == ".co2") {
            dump_save(argv[1]);
        } else {
            dump_external(argv[1]);
        }
        return 0;
    }
    test_coop_list_is_separate_from_the_main_list();
    run_external_tests();
    run_conflict_tests();
    run_install_tests();
    run_integrity_tests();
    run_mod_config_tests();
    run_model_tests();
    run_preview_tests();
    run_crash_tests();
    run_eac_tests();
    run_save_tests();
    run_save_manager_tests();
    run_save_editor_tests();
    run_setup_tests();
    run_library_tests();
    run_update_tests();
    run_mod_backup_tests();
    run_coop_tests();
    run_profile_tests();
    run_extras_tests();
    run_regulation_tests();
    run_originals_tests();
    run_text_merge_tests();
    run_pack_merge_tests();
    run_option_tests();
    run_package_tests();
    run_randomizer_tests();
    run_previous_tests();
    run_nexus_tests();
    run_help_tests();
    run_facts_tests();
    run_lang_tests();
    test_steam_ready_needs_a_live_steam_and_a_user();
    test_install_single_dll();
    test_install_wrapped_dll_with_its_folder();
    test_install_file_mod_folder_and_enable_it_in_files_list();
    test_install_modengine2_package_takes_mod_folder();
    test_install_wrapped_zip_and_clean_temp();
    test_install_loose_game_files_go_to_their_folder();
    test_install_game_files_in_option_subfolders_are_merged();
    test_install_refuses_unknown_package();
    test_install_existing_mod_needs_overwrite();
    test_install_loader_copies_bundled_dll();
    test_set_section_lines_keeps_comments_and_other_sections();
    test_toggle_dll_mod_writes_disabled();
    test_enable_unlisted_file_mod_adds_it_and_keeps_others_off();
    test_move_file_mod_up_changes_priority();
    test_move_dll_mod_renumbers_load_order();
    test_remove_dll_mod_deletes_its_folder_and_entries();
    test_parse_session_log_keeps_last_session_only();
    test_parse_session_log_reads_crash_line();
    test_parse_session_log_reads_game_version_and_hook_failures();
    test_scan_mods_lists_dll_and_file_mods_with_last_session();
    test_scan_mods_respects_files_list();
    test_scan_mods_failed_dll_carries_error();
    test_conflicts_count_enabled_file_mods_only_winner_first();
    test_parse_steam_libraries();
    test_find_game_in_libraries();
    test_version_string();
    test_read_file_version_of_built_loader();
    test_loader_state();

    fs::remove_all(fs::temp_directory_path() / L"elden_manager_tests");
    printf(g_failed ? "%d FAILED\n" : "OK\n", g_failed);
    return g_failed ? 1 : 0;
}
