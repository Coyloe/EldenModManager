// Packages with several versions of the same files, and the warning after a game update.
#include "manager/core/regulation.h"
#include "manager/core/update_risk.h"
#include "check.h"

#include <cstring>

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

std::optional<size_t> option(const InstallPlan& p, const char* name)
{
    for (size_t i = 0; i < p.options.size(); ++i) {
        if (p.options[i].name == name) {
            return i;
        }
    }
    return std::nullopt;
}

void test_choose_one()
{
    const fs::path game = game_in(L"opt_one"), pkg = game.parent_path() / L"dl\\Cape", bd = L"parts\\bd_m_1000.partsbnd.dcx";
    touch(pkg / L"readme.txt");
    touch(pkg / L"Black.png", "beside");
    touch(pkg / L"Body\\Black" / bd, "black");
    touch(pkg / L"Body\\White" / bd, "white");
    touch(pkg / L"Body\\White\\regulation.bin", "values");
    touch(pkg / L"Helmet\\hd_m_1000.partsbnd.dcx", "helmet");
    const InstallPlan p = plan_install(game, pkg);
    CHECK(p.error.empty() && p.name == "Cape" && p.copies.empty() && p.options.size() == 3);
    const auto black = option(p, "Body / Black"), white = option(p, "Body / White"), helmet = option(p, "Helmet");
    CHECK(black && white && helmet);
    if (!black || !white || !helmet) {
        return;
    }
    CHECK(p.options[*black].excludes == std::set<size_t> { *white } && p.options[*helmet].excludes.empty());
    CHECK(!p.options[*black].picture); // Black.png is beside "Body", not beside "Black"
    CHECK(!choose_options(game, p, {}).error.empty());
    CHECK(!choose_options(game, p, { *black, *white }).error.empty());
    CHECK(!choose_options(game, p, { 99 }).error.empty());

    InstallPlan one = choose_options(game, p, { *white });
    CHECK(one.error.empty() && one.options.empty() && one.name == "Cape" && !one.exists && one.own_regulation);
    CHECK(run_install(game, one));
    CHECK(text_of(game / L"mods\\Cape" / bd) == "white" && fs::exists(game / L"mods\\Cape\\regulation.bin"));
    // Another version of the same mod replaces it, together with the part that clashes with nothing.
    InstallPlan two = choose_options(game, p, { *black, *helmet });
    CHECK(two.error.empty() && two.name == "Cape" && two.exists);
    CHECK(run_install(game, two));
    CHECK(text_of(game / L"mods\\Cape" / bd) == "black" && !fs::exists(game / L"mods\\Cape\\regulation.bin"));
    CHECK(text_of(game / L"mods\\Cape\\parts\\hd_m_1000.partsbnd.dcx") == "helmet");
    CHECK(fs::exists(pkg / L"Body\\Black" / bd)); // the user's folder is never touched
}

void test_choose_from_zip()
{
    const fs::path game = game_in(L"opt_zip"), dl = game.parent_path() / L"dl";
    touch(dl / L"in\\Easy\\regulation.bin", "easy");
    touch(dl / L"in\\Hard\\regulation.bin", "hard");
    touch(dl / L"in\\Hard.jpg", "picture");
    CHECK(run_tar(L"-a -cf \"" + (dl / L"Mode.zip").native() + L"\" -C \"" + (dl / L"in").native() + L"\" ."));
    const InstallPlan p = plan_install(game, dl / L"Mode.zip");
    CHECK(p.error.empty() && p.options.size() == 2 && !p.temp.empty() && fs::exists(p.temp));
    const auto hard = option(p, "Hard");
    CHECK(hard && p.options[*hard].picture);
    if (!hard) {
        return;
    }
    const InstallPlan q = choose_options(game, p, { *hard });
    CHECK(q.error.empty() && q.name == "Mode" && q.temp == p.temp && q.source.filename() == L"Hard.jpg");
    CHECK(run_install(game, q));
    CHECK(text_of(game / L"mods\\Mode\\regulation.bin") == "hard" && !fs::exists(p.temp));
}

void test_choose_dll()
{
    const fs::path game = game_in(L"opt_dll"), pkg = game.parent_path() / L"dl\\Speed";
    touch(pkg / L"60 fps\\speed.dll", "60");
    touch(pkg / L"120 fps\\speed.dll", "120");
    touch(pkg / L"120 fps\\speed.ini", "fps=120");
    const InstallPlan p = plan_install(game, pkg);
    const auto fast = option(p, "120 fps");
    CHECK(p.error.empty() && p.options.size() == 2 && fast);
    if (!fast) {
        return;
    }
    const InstallPlan q = choose_options(game, p, { *fast });
    CHECK(q.error.empty() && q.kind == ModKind::Dll && q.name == "speed");
    CHECK(run_install(game, q));
    CHECK(text_of(game / L"mods\\speed.dll") == "120" && fs::exists(game / L"mods\\speed.ini"));
}

void test_no_question_without_a_clash()
{
    const fs::path game = game_in(L"opt_none"), pkg = game.parent_path() / L"dl\\Set";
    touch(pkg / L"Arms\\parts\\am_m_1000.partsbnd.dcx");
    touch(pkg / L"Body\\parts\\bd_m_1000.partsbnd.dcx");
    const InstallPlan p = plan_install(game, pkg); // both go in, as before
    CHECK(p.error.empty() && p.options.empty() && run_install(game, p));
    CHECK(fs::exists(game / L"mods\\Set\\parts\\am_m_1000.partsbnd.dcx") && fs::exists(game / L"mods\\Set\\parts\\bd_m_1000.partsbnd.dcx"));
    // An ordinary mod with a folder of extras is not a choice either.
    const fs::path plain = game.parent_path() / L"dl\\Plain";
    touch(plain / L"parts\\bd_m_1000.partsbnd.dcx");
    touch(plain / L"Extra\\parts\\bd_m_1000.partsbnd.dcx");
    const InstallPlan q = plan_install(game, plain);
    CHECK(q.error.empty() && q.options.empty() && q.copies.size() == 1);
}

void write_regulation_for(const fs::path& file, const char* version)
{
    Regulation r;
    r.iv.assign(16, 7);
    r.dcx_header.assign(0x4c, 0);
    std::memcpy(r.dcx_header.data(), "DCX\0", 4);
    std::memcpy(r.dcx_header.data() + 0x18, "DCS\0", 4);
    std::memcpy(r.dcx_header.data() + 0x28, "ZSTD", 4);
    r.bnd.assign(0x40 + 36 + 16, 0); // a binder of one unnamed file
    std::memcpy(r.bnd.data(), "BND4", 4);
    r.bnd[0x0a] = 1;
    r.bnd[0x0c] = 1;
    std::memcpy(r.bnd.data() + 0x18, version, 8);
    r.bnd[0x20] = 36;
    r.bnd[0x30] = 1;
    r.bnd[0x31] = 0x74;
    r.bnd[0x40 + 8] = r.bnd[0x40 + 16] = 8;
    r.bnd[0x40 + 24] = r.bnd[0x40 + 32] = 0x40 + 36;
    fs::create_directories(file.parent_path());
    CHECK(write_regulation(file, r).empty());
}

void test_update_risk()
{
    const fs::path game = game_in(L"update_risk");
    const auto scan = [&] { return scan_mods(game, read_ini(game / L"mod_loader_config.ini"), SessionLog {}); };
    write_regulation_for(game / L"regulation.bin", "11730034");
    write_regulation_for(game / L"mods\\Fits\\regulation.bin", "11730034");
    touch(game / L"mods\\Look\\parts\\x.partsbnd.dcx");
    CHECK(!update_risk(game, scan(), "2.6.1.0", "2.7.2.0")); // nothing an update could break
    write_regulation_for(game / L"mods\\Old\\regulation.bin", "11610000");
    touch(game / L"mods\\Hook.dll");
    touch(game / L"mods\\Off.dll");
    for (const ModEntry& m : scan()) {
        if (m.name == "Off.dll" || m.name == "Off") {
            CHECK(set_enabled(game, m, false));
        }
    }
    const auto r = update_risk(game, scan(), "2.6.1.0", "2.7.2.0");
    CHECK(r && r->from == "1.16.1" && r->to == "1.17.2" && r->dlls.size() == 1 && r->dlls[0].starts_with("Hook"));
    CHECK(r && r->regulations.size() == 1 && r->regulations[0].first == "Old" && r->regulations[0].second == "11610000" && r->game_data == "11730034");
    CHECK(!update_risk(game, scan(), "2.7.2.0", "2.7.2.0"));
    CHECK(!update_risk(game, scan(), "", "2.7.2.0") && !update_risk(game, scan(), "2.7.2.0", "") && !update_risk(game, scan(), "junk", "2.7.2.0"));
    const auto build = update_risk(game, scan(), "2.7.2.0", "2.7.2.1"); // the game shows the same version for both
    CHECK(build && build->from != build->to);
}

} // namespace

void run_option_tests()
{
    test_choose_one();
    test_choose_from_zip();
    test_choose_dll();
    test_no_question_without_a_clash();
    test_update_risk();
}
