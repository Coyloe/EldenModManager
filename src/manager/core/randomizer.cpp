#include "manager/core/randomizer.h"

#include "manager/core/merged_mod.h"
#include "manager/core/package.h"

#include <algorithm>
#include <fstream>
#include <utility>

namespace mgr {

namespace {

constexpr const wchar_t* k_programs[] = { L"FogMod.exe", L"EldenRingRandomizer.exe" }; // the first one's mod goes above the other's
constexpr wchar_t k_taken[] = L"emm_randomizer.txt"; // in its folder: the run that was taken over last

int rank_of(const fs::path& program)
{
    const auto it = std::find_if(std::begin(k_programs), std::end(k_programs), [&](const wchar_t* p) { return lower(p) == lower(program.filename()); });
    return it == std::end(k_programs) ? -1 : (int)(it - std::begin(k_programs));
}

fs::path config_of(const fs::path& game_dir)
{
    return game_dir / L"mod_loader_config.ini";
}

// Its files count only above the other file mods'. The app's own merged mod stays above it: that one is made from it.
bool put_first(const fs::path& game_dir, const ModEntry& mod)
{
    const int rank = rank_of(randomizer_program(mod.path));
    int at = 0, target = -1;
    for (const auto& m : scan_mods(game_dir, read_ini(config_of(game_dir)), SessionLog {})) {
        if (m.kind != ModKind::Files) {
            continue;
        }
        if (m.name == mod.name) {
            return target < 0 || move_mod(game_dir, mod, target - at);
        }
        const int other = rank_of(randomizer_program(m.path));
        if (target < 0 && !is_merged_mod(m) && (other < 0 || other > rank)) {
            target = at;
        }
        ++at;
    }
    return false;
}

} // namespace

bool is_randomizer_program(const fs::path& file)
{
    return rank_of(file) >= 0;
}

fs::path randomizer_program(const fs::path& folder)
{
    for (const wchar_t* name : k_programs) {
        std::error_code ec;
        if (fs::is_regular_file(folder / name, ec)) {
            return folder / name;
        }
    }
    return {};
}

// The launch file of the last finished run, empty when there is none.
static fs::path launch_file(const fs::path& folder, RandomizerRun& run)
{
    fs::path file;
    for (const auto& e : entries(folder)) {
        std::error_code ec;
        const std::wstring name = lower(e.path().filename());
        if (!e.is_regular_file(ec) || !(name.ends_with(L".me3") || (name.starts_with(L"config_eldenring") && name.ends_with(L".toml")))) {
            continue;
        }
        if (const auto at = e.last_write_time(ec); !ec && (file.empty() || at > run.at)) {
            file = e.path();
            run.at = at;
            run.id = u8(file.filename().native()) + " " + std::to_string(at.time_since_epoch().count()) + " " + std::to_string(e.file_size(ec));
        }
    }
    std::error_code ec;
    return fs::is_regular_file(folder / L"regulation.bin", ec) ? file : fs::path {};
}

std::string randomizer_run_id(const fs::path& folder)
{
    RandomizerRun run;
    return launch_file(folder, run).empty() ? std::string {} : run.id;
}

std::optional<RandomizerRun> randomizer_run(const fs::path& folder)
{
    RandomizerRun run;
    const fs::path file = launch_file(folder, run);
    if (file.empty()) {
        return std::nullopt;
    }
    bool own = true; // the first mod it names is the randomizer's
    std::ifstream in(file);
    for (std::string line; std::getline(in, line);) {
        const size_t first = line.find_first_not_of(" \t");
        if (first == std::string::npos) {
            continue;
        }
        if (line[first] == '#') {
            constexpr std::string_view says = "Produced by ";
            if (const size_t at = line.find(says); at != std::string::npos && run.made_by.empty()) {
                run.made_by = line.substr(at + says.size(), 80);
                run.made_by.erase(run.made_by.find_last_not_of(" \t\r") + 1);
            }
            continue;
        }
        for (const auto& [key, value] : quoted_values(line)) {
            const fs::path p = (folder / wide(value)).lexically_normal();
            if (key == "savefile") {
                run.savefile = is_save_name(value) ? value : "";
            } else if (lower(p.extension()) == L".dll") {
                run.dlls.push_back(p);
            } else if (key == "path" && !std::exchange(own, false)) {
                run.merged.push_back(p);
            }
        }
    }
    return run;
}

bool randomizer_is_new(const fs::path& folder)
{
    const std::string id = randomizer_run_id(folder);
    std::string taken;
    std::ifstream in(folder / k_taken, std::ios::binary);
    std::getline(in, taken);
    return !id.empty() && id != taken;
}

bool set_randomizer_dlls(const fs::path& folder, const RandomizerRun* run)
{
    bool ok = true;
    for (const auto& e : entries(folder / L"dll")) {
        std::error_code ec;
        const std::wstring name = lower(e.path().filename());
        const bool off = name.ends_with(L".dll.disabled");
        if (!e.is_regular_file(ec) || (!off && !name.ends_with(L".dll"))) {
            continue;
        }
        const fs::path on = off ? fs::path(e.path()).replace_extension() : e.path();
        if (off && fs::exists(on, ec)) { // from before an update, which brought the DLL again
            fs::remove(e.path(), ec);
            continue;
        }
        const bool wanted = !run || std::any_of(run->dlls.begin(), run->dlls.end(), [&](const fs::path& d) { return lower(d.filename()) == lower(on.filename()); });
        if (wanted == off) {
            fs::rename(e.path(), wanted ? on : fs::path(on.native() + L".disabled"), ec);
            ok = ok && !ec;
        }
    }
    return ok;
}

bool use_randomizer(const fs::path& game_dir, const ModEntry& mod)
{
    const auto run = randomizer_run(mod.path);
    if (!run) {
        return false;
    }
    bool ok = set_randomizer_dlls(mod.path, &*run);
    const Ini ini = read_ini(config_of(game_dir));
    const std::string* had = ini_get(ini, "savefile", mod.name);
    if (!run->savefile.empty()) {
        ok = ((had && *had == run->savefile) || set_savefile(game_dir, mod.name, run->savefile)) && ok;
    } else if (had && had->starts_with("ap-")) { // of an earlier Archipelago run; any other name is the user's
        ok = set_config_key(game_dir, "savefile", mod.name, std::nullopt) && ok;
    }
    ok = set_enabled(game_dir, mod, true) && put_first(game_dir, mod) && ok;
    return ok && write_text(mod.path / k_taken, run->id + "\n");
}

std::vector<std::string> randomizer_missing(const fs::path& folder, const RandomizerRun& run, const std::vector<ModEntry>& mods)
{
    std::vector<std::string> out;
    for (const auto& dir : run.merged) {
        // Its regulation.bin is inside the result already; its other files are not.
        const auto list = entries(dir);
        const bool more = std::any_of(list.begin(), list.end(), [](const auto& e) { return e.is_directory() && (is_game_marker(e) || is_rare_marker(e)); });
        const bool on = std::any_of(mods.begin(), mods.end(), [&](const ModEntry& m) {
            std::error_code ec;
            return m.kind == ModKind::Files && m.enabled && fs::equivalent(m.path, dir, ec);
        });
        if (more && !on) {
            out.push_back(u8((lower(dir.filename()) == L"mod" ? dir.parent_path() : dir).filename().native()));
        }
    }
    for (const auto& dll : run.dlls) {
        std::error_code ec;
        const bool own = fs::exists(folder / L"dll" / dll.filename(), ec);
        const bool on = std::any_of(mods.begin(), mods.end(), [&](const ModEntry& m) {
            return m.kind == ModKind::Dll && m.enabled && lower(m.path.filename()) == lower(dll.filename());
        });
        if (!own && !on && lower(dll.filename()) != L"ersc.dll") { // Seamless Co-op is started from its own page
            out.push_back(u8(dll.filename().native()));
        }
    }
    return out;
}

// The mods in the list that are inside m's last run, also those inside a randomizer it was made together with.
static void add_inside(const ModEntry& m, const std::vector<ModEntry>& mods, std::set<std::string>& inside)
{
    const auto run = randomizer_program(m.path).empty() ? std::nullopt : randomizer_run(m.path);
    for (const auto& dir : run ? run->merged : std::vector<fs::path> {}) {
        for (const auto& other : mods) {
            std::error_code ec;
            if (other.kind == ModKind::Files && other.enabled && fs::equivalent(other.path, dir, ec) && inside.insert(other.name).second) {
                add_inside(other, mods, inside);
            }
        }
    }
}

std::set<std::string> take_randomized(const std::vector<ModEntry>& mods, Conflicts& c)
{
    std::set<std::string> out;
    for (const auto& m : mods) {
        std::set<std::string> inside;
        if (m.kind == ModKind::Files && m.enabled) {
            add_inside(m, mods, inside);
        }
        for (auto it = c.begin(); it != c.end() && !inside.empty();) {
            auto& holders = it->second; // the winner first
            const auto own = std::find(holders.begin(), holders.end(), m.name);
            for (auto h = own == holders.end() ? own : own + 1; h != holders.end();) {
                if (inside.count(*h)) {
                    out.insert({ m.name, *h });
                    h = holders.erase(h);
                } else {
                    ++h;
                }
            }
            it = holders.size() < 2 ? c.erase(it) : std::next(it);
        }
    }
    return out;
}

bool after_randomizer_install(const fs::path& game_dir, const std::string& name, bool known)
{
    const Ini ini = read_ini(config_of(game_dir));
    for (const auto& m : scan_mods(game_dir, ini, SessionLog {})) {
        if (m.kind != ModKind::Files || m.name != name) {
            continue;
        }
        if (randomizer_is_new(m.path)) { // the package is the user's own folder, already used
            return use_randomizer(game_dir, m);
        }
        return known || (set_enabled(game_dir, m, false) && (!ini.count("disabled_coop") || set_coop_enabled(game_dir, m, false)));
    }
    return false;
}

} // namespace mgr
