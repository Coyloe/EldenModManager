// Restore points, config keys, install warnings, play history, co-op profiles.
#include "check.h"
#include "save_fixture.h"
#include "manager/core/profiles.h"
#include "manager/core/restore_point.h"

#include <iterator>

using namespace mgr;

static std::string text_of(const fs::path& p)
{
    std::ifstream f(p, std::ios::binary);
    return std::string(std::istreambuf_iterator<char>(f), std::istreambuf_iterator<char>());
}

static void write_bytes(const fs::path& p, const std::vector<uint8_t>& b)
{
    fs::create_directories(p.parent_path());
    std::ofstream(p, std::ios::binary | std::ios::trunc).write((const char*)b.data(), (std::streamsize)b.size());
}

static void test_restore_point_brings_config_and_save_back()
{
    const fs::path game = fresh_dir(L"rp_game"), saves = fresh_dir(L"rp_saves"), points = fresh_dir(L"rp_points"), backups = fresh_dir(L"rp_bk");
    const fs::path config = game / L"mod_loader_config.ini", save_file = saves / L"76561190000000001" / L"ER0000.sl2";
    touch(game / L"mods" / L"Old" / L"parts" / L"a.dcx");
    touch(config, "[disabled]\n");
    const auto before = fake_save(76561190000000001ull, fake_chars());
    write_bytes(save_file, before);
    CHECK(create_restore_point(points, game, saves).empty());
    const auto list = list_restore_points(points);
    CHECK(list.size() == 1 && list[0].mods == 1 && list[0].saves == 1);

    auto chars = fake_chars();
    chars[0].runes = 777;
    write_bytes(save_file, fake_save(76561190000000001ull, chars));
    touch(config, "[disabled]\nOld\n");
    touch(game / L"mods" / L"New" / L"parts" / L"b.dcx");
    CHECK(apply_restore_point(list[0], game, saves, backups).empty());
    CHECK(save::read_bytes(save_file) == before);
    const auto mods = scan_mods(game, read_ini(config), SessionLog {});
    CHECK(mods.size() == 2);
    for (const auto& m : mods) {
        CHECK(m.enabled == (m.name == "Old")); // the one installed since is off
    }
    CHECK(!fs::is_empty(backups / L"76561190000000001")); // the replaced save was kept
    for (int i = 0; i < 6; ++i) {
        CHECK(create_restore_point(points, game, saves).empty());
    }
    CHECK(list_restore_points(points).size() == k_restore_points);
}

static void test_config_keys()
{
    const fs::path game = fresh_dir(L"cfg_keys");
    const fs::path config = game / L"mod_loader_config.ini";
    touch(config, "; note\n[required]\nA.dll\nB\n[disabled_coop]\n*\n[modloader]\nskip_logos = 0\n");
    CHECK(set_config_key(game, "required", "a", std::nullopt) && set_config_key(game, "modloader", "skip_logos", "1"));
    CHECK(set_config_key(game, "load_after", "B", "C, D"));
    Ini ini = read_ini(config);
    CHECK(ini["required"].size() == 1 && ini["required"][0].first == "B");
    CHECK(*ini_get(ini, "modloader", "skip_logos") == "1" && *ini_get(ini, "load_after", "B") == "C, D");
    CHECK(remove_config_section(game, "disabled_coop"));
    CHECK(!read_ini(config).count("disabled_coop") && text_of(config).find("; note") == 0 && read_ini(config).count("modloader"));
}

static void test_install_warns_about_clashes()
{
    const fs::path game = fresh_dir(L"clash_game"), pkg = fresh_dir(L"clash_pkg") / L"Fresh";
    touch(game / L"mods" / L"Installed" / L"parts" / L"x.dcx");
    touch(game / L"mods" / L"Installed" / L"regulation.bin");
    touch(pkg / L"parts" / L"x.dcx");
    touch(pkg / L"parts" / L"y.dcx");
    const InstallPlan p = plan_install(game, pkg);
    CHECK(p.error.empty() && !p.own_regulation && p.clash_files == 1 && p.clash_mods == std::vector<std::string> { "Installed" });
    touch(pkg / L"regulation.bin");
    const InstallPlan q = plan_install(game, pkg);
    CHECK(q.own_regulation && q.clash_files == 2 && q.clash_joinable == 1 && !p.clash_joinable); // game values can be put together, a model cannot
}

static void test_session_history()
{
    const fs::path game = fresh_dir(L"history");
    const fs::path log = game / L"mod_loader_log.txt", history = game / L"mod_loader_history.txt";
    touch(log, "SESSION\t2026-01-01 10:00:00\t1.7.0\t?\nLOADED\tA\n");
    log_keep_history(log, history);
    touch(log, "SESSION\t2026-01-02 10:00:00\t1.7.0\t?\nCo-op mod list\nCRASH\tA\ta.dll\t0xC0000005\t0x1\n");
    const auto s = read_session_history(game);
    CHECK(s.size() == 2 && s[0].log.started == "2026-01-02 10:00:00" && s[0].coop && s[0].log.crash);
    CHECK(!s[1].coop && s[1].log.loaded.count("A") && !s[1].log.crash);
}

static void test_profile_applies_to_coop_only()
{
    const fs::path game = fresh_dir(L"coop_profile");
    const fs::path config = game / L"mod_loader_config.ini";
    touch(game / L"mods" / L"A" / L"parts" / L"a.dcx");
    touch(config, "[disabled]\n");
    const auto mods = [&] { return scan_mods(game, read_ini(config), SessionLog {}); };
    Profiles profiles;
    auto off = mods();
    off[0].enabled = false;
    CHECK(add_profile(profiles, "none", off).empty());
    CHECK(apply_profile(game, profiles[0], true).empty());
    CHECK(mods()[0].enabled && !scan_mods(game, coop_ini(read_ini(config)), SessionLog {})[0].enabled);
}

void run_extras_tests()
{
    test_restore_point_brings_config_and_save_back();
    test_config_keys();
    test_install_warns_about_clashes();
    test_session_history();
    test_profile_applies_to_coop_only();
}
