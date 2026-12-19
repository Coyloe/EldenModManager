#include "check.h"
#include "manager/core/coop.h"
#include "manager/core/coop_share.h"
#include "manager/core/coop_update.h"

#include <iterator>

using namespace mgr;

static std::string slurp(const fs::path& p)
{
    std::ifstream f(p, std::ios::binary);
    return std::string(std::istreambuf_iterator<char>(f), std::istreambuf_iterator<char>());
}

static bool zip_folder(const fs::path& from, const fs::path& zip)
{
    wchar_t sys[MAX_PATH];
    GetSystemDirectoryW(sys, MAX_PATH);
    const std::wstring cmd = L"\"\"" + std::wstring(sys) + L"\\tar.exe\" -a -cf \"" + zip.native() + L"\" -C \"" + from.native() + L"\" .\"";
    return _wsystem(cmd.c_str()) == 0;
}

static void run_coop_update_tests()
{
    const std::string json = R"({"tag_name": "v2.1", "published_at": "2026-11-11T19:02:41Z", "assets": [{"uploader": {"id": 1}, "size": 8217385,
        "digest": "sha256:)" + std::string(64, 'a') + R"(", "browser_download_url": "https://github.com/x/y/releases/download/v2.1/r.zip"}]})";
    const auto r = parse_coop_release(json);
    CHECK(r && r->tag == "v2.1" && r->size == 8217385 && r->sha256 == std::string(64, 'a') && r->published == 1794423761);
    std::string bad = json;
    bad.replace(bad.find("https://github.com/"), 19, "https://evil.example/");
    CHECK(!parse_coop_release(bad) && !parse_coop_release("{}"));

    CHECK(!coop_update_available({ "v2.1", 0 }, *r) && coop_update_available({ "v2.0.3", 0 }, *r));
    CHECK(coop_update_available({ "", r->published - 90000 }, *r) && !coop_update_available({ "", r->published - 3600 }, *r));
    CHECK(!coop_update_available({ "", 0 }, *r)); // not installed

    const fs::path hashed = fresh_dir(L"coop_hash") / L"f";
    touch(hashed, "abc");
    CHECK(sha256_file(hashed) == "ba7816bf8f01cfea414140de5dae2223b00361a396177a9cb410ff61f20015ad");

    const fs::path game = fresh_dir(L"coop_up_game"), pkg = fresh_dir(L"coop_up_pkg"), out = fresh_dir(L"coop_up_out");
    touch(game / L"ersc_launcher.exe", "old");
    touch(game / L"SeamlessCoop" / L"ersc.dll", "old");
    touch(coop_settings_path(game), "cooppassword = mine\r\nenemy_health_scaling = 10\r\n");
    touch(pkg / L"ersc_launcher.exe", "new");
    touch(pkg / L"SeamlessCoop" / L"ersc.dll", "newer");
    touch(pkg / L"SeamlessCoop" / L"ersc_settings.ini", "cooppassword =\r\nenemy_health_scaling = 35\r\nnew_option = 1\r\n");
    touch(pkg / L"eldenring.exe", "not ours");
    CHECK(zip_folder(pkg, out / L"r.zip"));
    CoopProgress progress;
    CHECK(install_coop_zip(game, out / L"r.zip", "v2.1", out / L"backup", &progress).empty());
    CHECK(progress.stage == CoopProgress::Copy);
    CoopValues v = read_coop_settings(game);
    CHECK(v["cooppassword"] == "mine" && v["enemy_health_scaling"] == "10" && v["new_option"] == "1");
    CHECK(slurp(game / L"ersc_launcher.exe") == "new" && !fs::exists(game / L"eldenring.exe"));
    CHECK(slurp(out / L"backup" / L"SeamlessCoop" / L"ersc.dll") == "old");
    CHECK(coop_installed_version(game).tag == "v2.1");
    touch(game / L"SeamlessCoop" / L"ersc.dll", "replaced by hand");
    CHECK(coop_installed_version(game).tag.empty());

    touch(out / L"junk.zip", "not a zip");
    CHECK(!install_coop_zip(game, out / L"junk.zip", "v3", out / L"backup").empty());
    CHECK(slurp(game / L"ersc_launcher.exe") == "new");
}

static void run_coop_share_tests()
{
    const fs::path game = fresh_dir(L"coop_share");
    touch(game / L"regulation.bin", "vanilla");
    touch(game / L"SeamlessCoop" / L"ersc.dll", "dll");
    touch(coop_settings_path(game), "cooppassword = a=b c\nallow_invaders = 0\nenemy_health_scaling = 35\ndefault_boot_master_volume = 5\n");
    touch(game / L"mods" / L"Armor" / L"parts" / L"x.dcx", "abc");
    std::vector<ModEntry> mods(1);
    mods[0].name = "Armor";
    mods[0].kind = ModKind::Files;
    mods[0].path = game / L"mods" / L"Armor";
    mods[0].enabled = true;

    const CoopProfile a = local_coop_profile(game, mods, "1.17.2");
    CHECK(a.mods.size() == 1 && a.settings.size() == 3 && !a.settings.count("default_boot_master_volume"));
    const auto back = decode_invite("here: " + encode_invite(a).insert(20, "\r\n "));
    CHECK(back && back->game == "1.17.2" && back->settings == a.settings && back->mods == a.mods && compare_coop(a, *back).empty());
    CHECK(!decode_invite("") && !decode_invite("EMM1-!!!") && !decode_invite("hello"));

    touch(mods[0].path / L"settings.ini", "mine"); // personal files do not count
    CHECK(compare_coop(a, local_coop_profile(game, mods, "1.17.2")).empty());
    touch(mods[0].path / L"regulation.bin", "modded");
    const auto diff = compare_coop(a, local_coop_profile(game, mods, "1.16.1"));
    CHECK(diff.size() == 3 && diff[0].kind == CoopDifference::Game && diff[1].kind == CoopDifference::Regulation && diff[2].kind == CoopDifference::ModDiffers);
    mods[0].enabled = false;
    CHECK(compare_coop(a, local_coop_profile(game, mods, "1.17.2")).back().kind == CoopDifference::OnlyMine);

    const CoopValues bad = safe_coop_settings({ { "cooppassword", "a\nb" }, { "allow_invaders", "2" }, { "boss_health_scaling", "-1" }, { "save_file_extension", "sl2" } });
    CHECK(bad.empty());
}

void run_coop_tests()
{
    run_coop_update_tests();
    run_coop_share_tests();
    const char* ini = "[GAMEPLAY]\r\n\r\n; 0=FALSE  1=TRUE\r\nallow_invaders = 1\r\nalways_spectate_on_death = 0 \r\n"
                      "[PASSWORD]\r\ncooppassword =\r\n[LANGUAGE]\r\nmod_language_override =";
    CoopValues v = parse_coop_settings(ini);
    CHECK(v.size() == 4 && v["allow_invaders"] == "1" && v["always_spectate_on_death"] == "0" && v["cooppassword"].empty());

    CHECK(apply_coop_settings(ini, {}) == ini); // nothing to change: byte for byte
    const std::string out = apply_coop_settings(ini, { { "allow_invaders", "0" }, { "cooppassword", "a=b c" }, { "nope", "1" } });
    CHECK(out.find("allow_invaders = 0\r\n") != std::string::npos);
    CHECK(out.find("cooppassword = a=b c\r\n") != std::string::npos);
    CHECK(out.find("; 0=FALSE  1=TRUE\r\n") != std::string::npos && out.find("nope") == std::string::npos);
    CHECK(parse_coop_settings(out)["cooppassword"] == "a=b c");

    const fs::path game = fresh_dir(L"coop_game");
    CHECK(!coop_installed(game) && read_coop_settings(game).empty());
    CHECK(!write_coop_settings(game, { { "cooppassword", "x" } })); // no file: nothing is created
    CHECK(!fs::exists(coop_settings_path(game)));
    touch(game / L"ersc_launcher.exe");
    touch(game / L"SeamlessCoop" / L"ersc.dll");
    touch(coop_settings_path(game), ini);
    CHECK(coop_installed(game));
    CHECK(write_coop_settings(game, { { "cooppassword", "secret" } }));
    CHECK(read_coop_settings(game)["cooppassword"] == "secret");
    CHECK(slurp(coop_settings_path(game)).find("[GAMEPLAY]\r\n") == 0);

    CHECK(coop_save_extension_ok("co2") && coop_save_extension_ok("abc123"));
    CHECK(!coop_save_extension_ok("") && !coop_save_extension_ok("sl2") && !coop_save_extension_ok("SL2") && !coop_save_extension_ok("a.b"));
}
