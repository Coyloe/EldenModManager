// Tests for the "other mods" scan: mods in the game folder that this manager did not install.
#include "check.h"

using namespace mgr;

static const ExternalMod* find_ext(const std::vector<ExternalMod>& list, const char* name)
{
    for (const auto& m : list) {
        if (m.name == name) {
            return &m;
        }
    }
    return nullptr;
}

static bool has_file(const ExternalMod* m, const wchar_t* filename)
{
    if (!m) {
        return false;
    }
    for (const auto& f : m->files) {
        if (_wcsicmp(f.filename().c_str(), filename) == 0) {
            return true;
        }
    }
    return false;
}

// Fixture DLLs with a VERSIONINFO ProductName are built next to the test exe (CMakeLists.txt, fx_<name>.dll).
static void copy_fixture(const char* product, const fs::path& to)
{
    fs::copy_file(exe_dir() / (std::wstring(L"fx_") + wide(product) + L".dll"), to, fs::copy_options::overwrite_existing);
}

static fs::path other_mods_game()
{
    fs::path game = fresh_dir(L"external");
    for (const wchar_t* f : { L"eldenring.exe", L"start_protected_game.exe", L"steam_api64.dll", L"bink2w64.dll", L"oo2core_6_win64.dll" }) {
        touch(game / f);
    }
    fs::copy_file(exe_dir() / L"dinput8.dll", game / L"dinput8.dll"); // ours: never listed
    copy_fixture("OptiScaler", game / L"dxgi.dll");
    touch(game / L"OptiScaler.ini");
    copy_fixture("ReShade", game / L"_dxgi.dll");
    touch(game / L"ReShade.ini");
    touch(game / L"reshade-shaders/Shaders/a.fx");
    copy_fixture("fakenvapi", game / L"fakenvapi.dll");
    touch(game / L"fakenvapi.ini");
    touch(game / L"libxess.dll");
    touch(game / L"winmm.dll.disabled");
    touch(game / L"start_game_in_offline_mode.exe");
    touch(game / L"eac_bypass_enabled.json");
    touch(game / L"anti_cheat_toggler_config.ini", "[anti_cheat_toggler]\nauto_toggle_mods = 1\n");
    touch(game / L"winhttp.dll");
    touch(game / L"toggle_anti_cheat.exe");
    touch(game / L"SeamlessCoop/ersc.dll");
    touch(game / L"ersc_launcher.exe");
    touch(game / L"mods/Mine.dll"); // ours too: the "Modlarım" list shows it
    return game;
}

static void test_external_groups_tools_and_hides_game_files()
{
    const fs::path game = other_mods_game();
    const auto list = scan_external(game);

    for (const auto& m : list) {
        for (const auto& f : m.files) {
            CHECK(!is_game_file(game, f));
            CHECK(_wcsicmp(f.filename().c_str(), L"dinput8.dll") != 0);
            CHECK(_wcsicmp(f.filename().c_str(), L"mods") != 0);
        }
    }
    const ExternalMod* opti = find_ext(list, "OptiScaler");
    CHECK(opti && opti->kind == ExternalKind::Tool && opti->enabled && opti->version == "1.2.3.4");
    CHECK(has_file(opti, L"dxgi.dll") && has_file(opti, L"OptiScaler.ini"));
    const ExternalMod* reshade = find_ext(list, "ReShade");
    CHECK(has_file(reshade, L"_dxgi.dll") && has_file(reshade, L"ReShade.ini") && has_file(reshade, L"reshade-shaders"));
    const ExternalMod* nvapi = find_ext(list, "fakenvapi");
    CHECK(nvapi && nvapi->kind == ExternalKind::Tool && has_file(nvapi, L"fakenvapi.ini"));
    const ExternalMod* xess = find_ext(list, "libxess.dll");
    CHECK(xess && xess->kind == ExternalKind::Library);
    const ExternalMod* winmm = find_ext(list, "winmm.dll");
    CHECK(winmm && winmm->kind == ExternalKind::UnknownDll && !winmm->enabled);
    const ExternalMod* offline = find_ext(list, "EAC Disabler");
    CHECK(has_file(offline, L"start_game_in_offline_mode.exe") && has_file(offline, L"eac_bypass_enabled.json"));
    CHECK(offline && offline->kind == ExternalKind::Tool && offline->redundant);
    const ExternalMod* toggler = find_ext(list, "Anti-cheat Toggler");
    CHECK(has_file(toggler, L"winhttp.dll") && has_file(toggler, L"toggle_anti_cheat.exe") && has_file(toggler, L"anti_cheat_toggler_config.ini"));
    CHECK(toggler && !toggler->warnings.empty()); // auto_toggle_mods = 1 renames our dinput8.dll too
    CHECK(toggler && toggler->redundant);
    for (const auto& m : list) { // plain words: what happens + what to do, no config keys (spec/SPEC-delta-v4.md §0)
        for (const auto& w : m.warnings) {
            CHECK(w.find("Ne yapmalısın:") != std::string::npos && w.find("auto_toggle_mods") == std::string::npos);
        }
    }
    const ExternalMod* coop = find_ext(list, "Seamless Co-op");
    CHECK(has_file(coop, L"SeamlessCoop") && has_file(coop, L"ersc_launcher.exe") && coop && !coop->redundant);
    CHECK(list.size() == 8);
}

static void test_external_reads_modengine2_toml_read_only()
{
    const fs::path game = fresh_dir(L"external_me2");
    touch(game / L"eldenring.exe");
    touch(game / L".tmm_virtual_vfs/config_eldenring.toml",
        "[extension.mod_loader]\nenabled = true\nmods = [\n"
        "    { enabled = true, name = \"default\", path = \"mod\" },\n"
        "    { enabled = false, name = \"Convergence\", path = 'C:/mods/conv' }\n]\n");
    const auto list = scan_external(game);
    CHECK(list.size() == 2);
    const ExternalMod* def = find_ext(list, "default");
    const ExternalMod* conv = find_ext(list, "Convergence");
    CHECK(def && def->kind == ExternalKind::ModEngine2 && def->enabled && def->files.empty());
    CHECK(conv && !conv->enabled && conv->detail.find("conv") != std::string::npos);
}

static void test_external_toggle_renames_every_file_and_back()
{
    const fs::path game = other_mods_game();
    const auto reshade_list = scan_external(game); // the pointer below points into it
    const ExternalMod* reshade = find_ext(reshade_list, "ReShade");
    CHECK(reshade && set_external_enabled(game, *reshade, false));
    CHECK(fs::exists(game / L"_dxgi.dll.disabled") && fs::exists(game / L"ReShade.ini.disabled") && fs::exists(game / L"reshade-shaders.disabled"));
    CHECK(!fs::exists(game / L"_dxgi.dll"));

    const auto off = scan_external(game);
    const ExternalMod* again = find_ext(off, "ReShade");
    CHECK(again && !again->enabled);
    CHECK(again && set_external_enabled(game, *again, true));
    CHECK(fs::exists(game / L"_dxgi.dll") && fs::exists(game / L"ReShade.ini") && fs::exists(game / L"reshade-shaders/Shaders/a.fx"));
}

static void test_external_remove_deletes_the_group()
{
    const fs::path game = other_mods_game();
    const auto nvapi_list = scan_external(game); // the pointer below points into it
    const ExternalMod* nvapi = find_ext(nvapi_list, "fakenvapi");
    CHECK(nvapi && remove_external(game, *nvapi, false));
    CHECK(!fs::exists(game / L"fakenvapi.dll") && !fs::exists(game / L"fakenvapi.ini"));
    CHECK(fs::exists(game / L"dxgi.dll"));
}

static void test_external_never_touches_game_files_or_read_only_entries()
{
    const fs::path game = other_mods_game();
    ExternalMod forged { "forged", ExternalKind::Tool, { game / L"eldenring.exe", game / L"mods/Mine.dll" } };
    CHECK(!set_external_enabled(game, forged, false));
    CHECK(!remove_external(game, forged, false));
    CHECK(fs::exists(game / L"eldenring.exe") && fs::exists(game / L"mods/Mine.dll"));

    ExternalMod me2 { "default", ExternalKind::ModEngine2 };
    CHECK(!set_external_enabled(game, me2, false) && !remove_external(game, me2, false));
    const ExternalMod exe { "tool.exe", ExternalKind::Executable, { game / L"start_game_in_offline_mode.exe" } };
    CHECK(!set_external_enabled(game, exe, false)); // plain programs: remove only
}

void run_external_tests()
{
    test_external_groups_tools_and_hides_game_files();
    test_external_reads_modengine2_toml_read_only();
    test_external_toggle_renames_every_file_and_back();
    test_external_remove_deletes_the_group();
    test_external_never_touches_game_files_or_read_only_entries();
}

void dump_external(const char* dir)
{
    static const char* kinds[] = { "TOOL", "LIB", "DLL", "EXE", "ME2" };
    for (const auto& m : scan_external(wide(dir))) {
        printf("%-4s %-3s %-34s %-12s", kinds[(int)m.kind], m.enabled ? "on" : "off", m.name.c_str(), m.version.c_str());
        for (const auto& f : m.files) {
            printf(" %s", u8(f.filename().native()).c_str());
        }
        printf("%s%s\n", m.detail.empty() ? "" : "  | ", m.detail.c_str());
        for (const auto& w : m.warnings) {
            printf("     ! %s\n", w.c_str());
        }
    }
}
