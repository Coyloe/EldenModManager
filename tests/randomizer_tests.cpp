// Mods made on this PC by a program in their folder (randomizer.cpp). The launch files are written as the Randomizer's own source does.
#include "manager/core/merged_mod.h"
#include "manager/core/randomizer.h"
#include "check.h"

#include <algorithm>

using namespace mgr;

namespace {

std::string text_of(const fs::path& p)
{
    std::ifstream in(p, std::ios::binary);
    return std::string((std::istreambuf_iterator<char>(in)), {});
}

fs::path config(const fs::path& game) { return game / L"mod_loader_config.ini"; }

std::vector<std::string> file_mods(const fs::path& game, bool only_on = false)
{
    std::vector<std::string> out;
    for (const auto& m : scan_mods(game, read_ini(config(game)), SessionLog {})) {
        if (m.kind == ModKind::Files && (m.enabled || !only_on)) {
            out.push_back(m.name);
        }
    }
    return out;
}

ModEntry entry(const fs::path& game, const std::string& name)
{
    for (const auto& m : scan_mods(game, read_ini(config(game)), SessionLog {})) {
        if (m.name == name) {
            return m;
        }
    }
    CHECK(!"no such mod");
    return {};
}

void package(const fs::path& pkg)
{
    touch(pkg / L"EldenRingRandomizer.exe");
    touch(pkg / L"README.txt");
    touch(pkg / L"libzstd.dll");
    touch(pkg / L"diste\\Base\\enemy.txt");
    touch(pkg / L"diste\\ModEngine\\modengine2_launcher.exe");
    touch(pkg / L"dll\\RandomizerCrashFix.dll", "fix 1");
    touch(pkg / L"dll\\RandomizerHelper.dll", "helper 1");
    touch(pkg / L"dll\\RandomizerHelper_config.ini", "equip=0");
    touch(pkg / L"menu\\02_120_worldmap.gfx");
}

std::string escaped(const fs::path& p) // as JSON writes it
{
    std::string out;
    for (const char c : u8(p.native())) {
        out += c == '\\' ? "\\\\" : std::string(1, c);
    }
    return out;
}

// What a finished run leaves, for ModEngine2.
void run_program(const fs::path& folder, const std::vector<fs::path>& dlls, const std::vector<fs::path>& merged = {})
{
    std::string text = "# DO NOT MODIFY THIS FILE!\r\n# AUTO-GENERATED\r\n\r\n# Produced by Elden Ring Randomizer v0.13.1\r\n# <hash>12ab</hash>\r\n\r\n[modengine]\r\ndebug = false\r\nexternal_dlls = [\r\n";
    for (const auto& d : dlls) {
        text += "    \"" + escaped(d) + "\",\r\n";
    }
    text += "]\r\n[extension.mod_loader]\r\nenabled = true\r\nloose_params = false\r\nmods = [\r\n    { enabled = true, name = \"randomizer\", path = \"" + escaped(folder) + "\" },\r\n";
    int n = 1;
    for (const auto& m : merged) {
        text += "    { enabled = true, name = \"mod" + std::to_string(n++) + "\", path = \"" + escaped(m) + "\" },\r\n";
    }
    touch(folder / L"regulation.bin", "random");
    touch(folder / L"config_eldenringrandomizer.toml", (text + "]\r\n").c_str());
}

void test_program_in_its_folder()
{
    const fs::path root = fresh_dir(L"randomizer"), game = root / L"game", dl = root / L"dl", folder = game / L"mods\\randomizer", dll = folder / L"dll";
    touch(game / L"eldenring.exe");
    touch(game / L"mods\\Armor\\parts\\bd_m_1000.partsbnd.dcx");
    touch(config(game), "[disabled_coop]\n*\n");
    package(dl / L"randomizer");
    // The program alone is of no use.
    CHECK(!plan_install(game, dl / L"randomizer\\EldenRingRandomizer.exe").error.empty());

    InstallPlan p = plan_install(game, dl);
    CHECK(p.error.empty() && p.randomizer && p.kind == ModKind::Files && p.name == "randomizer" && !p.game_folder && p.programs.size() == 2);
    CHECK(run_install(game, p));
    CHECK(randomizer_program(folder).filename() == L"EldenRingRandomizer.exe" && fs::exists(folder / L"diste\\Base\\enemy.txt") && !fs::exists(game / L"mods\\libzstd.dll"));
    // Nothing to load yet: off in both lists.
    CHECK(!randomizer_run(folder) && !randomizer_is_new(folder));
    CHECK((file_mods(game, true) == std::vector<std::string> { "Armor" }));
    CHECK(ini_get(read_ini(config(game)), "disabled_coop", "randomizer"));

    // The first run: on, above the others, with the DLLs it chose.
    touch(dl / L"Other\\mod\\chr\\a.chrbnd.dcx");
    touch(dl / L"Values\\regulation.bin");
    run_program(folder, { dll / L"RandomizerCrashFix.dll", L"D:\\x\\Extra.dll", L"D:\\x\\ersc.dll" }, { game / L"mods\\Armor", dl / L"Other\\mod", dl / L"Values" });
    const auto run = randomizer_run(folder);
    CHECK(run && run->made_by == "Elden Ring Randomizer v0.13.1" && run->dlls.size() == 3 && run->merged.size() == 3 && run->savefile.empty());
    CHECK(randomizer_is_new(folder) && use_randomizer(game, entry(game, "randomizer")) && !randomizer_is_new(folder));
    CHECK((file_mods(game, true) == std::vector<std::string> { "randomizer", "Armor" }));
    CHECK(fs::exists(dll / L"RandomizerCrashFix.dll") && !fs::exists(dll / L"RandomizerHelper.dll") && fs::exists(dll / L"RandomizerHelper.dll.disabled"));
    CHECK(ini_get(read_ini(config(game)), "disabled_coop", "randomizer")); // co-op has its own switches
    if (run) {
        const auto mods = scan_mods(game, read_ini(config(game)), SessionLog {});
        CHECK((randomizer_missing(folder, *run, mods) == std::vector<std::string> { "Other", "Extra.dll" }));
    }

    // Switched off by the user, it stays off until there is a new run.
    CHECK(set_enabled(game, entry(game, "randomizer"), false) && !randomizer_is_new(folder));
    // The program offers only the DLLs it finds.
    CHECK(set_randomizer_dlls(folder, nullptr) && fs::exists(dll / L"RandomizerHelper.dll"));
    CHECK(set_randomizer_dlls(folder, &*run) && !fs::exists(dll / L"RandomizerHelper.dll"));

    // An update goes over it: the last result and the user's settings stay, and so does the switch.
    touch(dll / L"RandomizerHelper_config.ini", "equip=1");
    package(dl / L"randomizer");
    touch(dl / L"randomizer\\dll\\RandomizerHelper.dll", "helper 2");
    p = plan_install(game, dl / L"randomizer");
    CHECK(p.exists && p.name == "randomizer" && run_install(game, p));
    CHECK(text_of(folder / L"regulation.bin") == "random" && text_of(dll / L"RandomizerHelper_config.ini") == "equip=1");
    CHECK((file_mods(game, true) == std::vector<std::string> { "Armor" }) && !randomizer_is_new(folder));
    CHECK(set_randomizer_dlls(folder, nullptr) && text_of(dll / L"RandomizerHelper.dll") == "helper 2" && !fs::exists(dll / L"RandomizerHelper.dll.disabled"));

    // A run that failed, or options changed after it: the launch file is gone.
    fs::remove(folder / L"config_eldenringrandomizer.toml");
    CHECK(!randomizer_run(folder) && !use_randomizer(game, entry(game, "randomizer")));
}

void test_me3_and_archipelago()
{
    const fs::path game = fresh_dir(L"randomizer_me3") / L"game", folder = game / L"mods\\randomizer";
    touch(game / L"eldenring.exe");
    package(folder);
    touch(folder / L"regulation.bin");
    const std::string head = "# WARNING: THIS FILE IS AUTOGENERATED\r\n# Produced by Elden Ring Randomizer v0.13.1\r\n\r\nprofileVersion = \"v1\"\r\n";
    const std::string body = "\r\n[[natives]]\r\npath = '''" + u8((folder / L"dll\\RandomizerHelper.dll").native()) + "'''\r\n\r\n[[packages]]\r\nid = \"randomizer\"\r\npath = '''"
        + u8(folder.native()) + "'''\r\n\r\n[[packages]]\r\nid = \"mod1\"\r\npath = '''C:\\Mods\\It's one'''\r\nload_before = [ {\"id\" = \"randomizer\", \"optional\" = false} ]\r\n\r\n[[supports]]\r\ngame = \"eldenring\"\r\n";
    touch(folder / L"randomizer-launcher.me3", (head + "savefile = \"ap-12_ab.sl2\"\r\n" + body).c_str());
    const auto run = randomizer_run(folder);
    CHECK(run && run->savefile == "ap-12_ab.sl2" && run->dlls.size() == 1 && run->merged.size() == 1 && run->merged[0] == L"C:\\Mods\\It's one");
    CHECK(use_randomizer(game, entry(game, "randomizer")) && entry(game, "randomizer").savefile == "ap-12_ab.sl2");
    CHECK(!fs::exists(folder / L"dll\\RandomizerCrashFix.dll"));
    // The next run is an ordinary one: back to the normal save. A name the user set is not touched.
    touch(folder / L"randomizer-launcher.me3", (head + body).c_str());
    CHECK(use_randomizer(game, entry(game, "randomizer")) && entry(game, "randomizer").savefile.empty());
    CHECK(set_savefile(game, "randomizer", "mine.sl2") && use_randomizer(game, entry(game, "randomizer")) && entry(game, "randomizer").savefile == "mine.sl2");
}

void test_order()
{
    const fs::path game = fresh_dir(L"randomizer_order") / L"game", mods = game / L"mods";
    touch(game / L"eldenring.exe");
    touch(mods / L"Armor\\parts\\a.partsbnd.dcx");
    touch(mods / wide(k_merged_name) / L"regulation.bin");
    package(mods / L"randomizer");
    run_program(mods / L"randomizer", {});
    touch(mods / L"zfog\\FogMod.exe");
    touch(mods / L"zfog\\regulation.bin");
    touch(mods / L"zfog\\config_eldenringfogrando.toml", "mods = [\n    { enabled = true, name = \"fog\", path = \"fog\" },\n]\n");
    CHECK(use_randomizer(game, entry(game, "randomizer")));
    CHECK((file_mods(game) == std::vector<std::string> { "randomizer", "Armor", k_merged_name, "zfog" }));
    CHECK(use_randomizer(game, entry(game, "zfog"))); // gates above items
    CHECK((file_mods(game) == std::vector<std::string> { "zfog", "randomizer", "Armor", k_merged_name }));
    CHECK(activate_merged_mod(game));
    run_program(mods / L"randomizer", { L"x.dll" });
    CHECK(move_mod(game, entry(game, "randomizer"), 1) && use_randomizer(game, entry(game, "randomizer")));
    CHECK((file_mods(game) == std::vector<std::string> { k_merged_name, "zfog", "randomizer", "Armor" }));

    // Its package goes over its own folder only.
    const fs::path dl = game.parent_path() / L"dl\\fog";
    touch(dl / L"FogMod.exe");
    touch(dl / L"eldendata\\a.txt");
    const InstallPlan p = plan_install(game, dl);
    CHECK(p.randomizer && p.name == "zfog" && p.exists);
}

void test_merged_mods_are_no_clash()
{
    const fs::path game = fresh_dir(L"randomizer_clash") / L"game", mods = game / L"mods";
    touch(game / L"eldenring.exe");
    for (const wchar_t* name : { L"Armor", L"Values", L"zfog", L"randomizer" }) {
        touch(mods / name / L"regulation.bin");
        touch(mods / name / L"event\\common.emevd.dcx");
    }
    touch(mods / L"Values\\parts\\a.partsbnd.dcx");
    touch(mods / L"Armor\\parts\\a.partsbnd.dcx");
    package(mods / L"randomizer");
    run_program(mods / L"randomizer", {}, { mods / L"Values" });
    CHECK(use_randomizer(game, entry(game, "randomizer")));
    const auto clashes = [&](std::set<std::string>& taken) {
        const auto list = scan_mods(game, read_ini(config(game)), SessionLog {});
        Conflicts c = find_conflicts(list);
        taken = take_randomized(list, c);
        return c;
    };
    std::set<std::string> taken;
    Conflicts c = clashes(taken);
    // Values is inside the result, Armor is not; what the randomizer does not write is still theirs to settle.
    CHECK((taken == std::set<std::string> { "randomizer", "Values" }));
    CHECK((c[L"regulation.bin"] == std::vector<std::string> { "randomizer", "Armor", "zfog" }) && c[L"event\\common.emevd.dcx"].size() == 3);
    CHECK((c[L"parts\\a.partsbnd.dcx"] == std::vector<std::string> { "Armor", "Values" }));

    // Gates made together with the randomizer: what is inside that one is inside this one too.
    touch(mods / L"zfog\\FogMod.exe");
    touch(mods / L"zfog\\config_eldenringfogrando.toml", ("mods = [\n    { path = \"fog\" },\n    { path = \"" + escaped(mods / L"randomizer") + "\" },\n    { path = \"" + escaped(mods / L"Armor") + "\" },\n]\n").c_str());
    CHECK(use_randomizer(game, entry(game, "zfog")));
    c = clashes(taken);
    CHECK((taken == std::set<std::string> { "zfog", "randomizer", "Armor", "Values" }) && !c.count(L"regulation.bin") && c.size() == 1);

    // Above the result, a mod's own file is used instead: that is a clash.
    CHECK(move_mod(game, entry(game, "Values"), -3));
    c = clashes(taken);
    CHECK((c[L"regulation.bin"] == std::vector<std::string> { "Values", "zfog" }));
    // Without a finished run nobody knows what is inside.
    fs::remove(mods / L"zfog\\config_eldenringfogrando.toml");
    CHECK((clashes(taken)[L"regulation.bin"] == std::vector<std::string> { "Values", "zfog", "randomizer", "Armor" }) && taken.empty());
    CHECK(randomizer_run_id(mods / L"zfog").empty() && !randomizer_run_id(mods / L"randomizer").empty());
}

void test_used_folder_is_added()
{
    // The user's own folder from before, with a result in it: it counts at once.
    const fs::path root = fresh_dir(L"randomizer_used"), game = root / L"game", old = root / L"old\\randomizer";
    touch(game / L"eldenring.exe");
    package(old);
    run_program(old, { old / L"dll\\RandomizerCrashFix.dll" });
    CHECK(run_install(game, plan_install(game, old)));
    CHECK((file_mods(game, true) == std::vector<std::string> { "randomizer" }) && !randomizer_is_new(game / L"mods\\randomizer"));
    CHECK(fs::exists(game / L"mods\\randomizer\\dll\\RandomizerHelper.dll.disabled"));
}

} // namespace

void run_randomizer_tests()
{
    test_program_in_its_folder();
    test_me3_and_archipelago();
    test_order();
    test_merged_mods_are_no_clash();
    test_used_folder_is_added();
}
