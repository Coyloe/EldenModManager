#include "manager/core/merged_mod.h"

#include "lang.h"

#include <algorithm>
#include <fstream>

namespace mgr {

namespace {

constexpr wchar_t k_info[] = L"merge_info.txt";
constexpr wchar_t k_new_info[] = L"merge_info.txt.new"; // written before the file, so a cut-off merge is still ours

bool has_record(const fs::path& dir)
{
    std::error_code ec;
    return fs::is_regular_file(dir / k_info, ec) || fs::is_regular_file(dir / k_new_info, ec);
}

// Where the merged mod is: mods\Merged regulation, or wherever a renamed one went.
fs::path merged_dir(const fs::path& game_dir)
{
    const fs::path named = game_dir / L"mods" / wide(k_merged_name);
    std::error_code ec;
    if (has_record(named)) {
        return named;
    }
    for (fs::directory_iterator it(game_dir / L"mods", ec), end; !ec && it != end; it.increment(ec)) {
        std::error_code e;
        if (it->is_directory(e) && has_record(it->path())) {
            return it->path();
        }
    }
    return named;
}

std::vector<ModEntry>::const_iterator find_merged(const fs::path& game_dir, const std::vector<ModEntry>& mods)
{
    const std::string name = u8(merged_dir(game_dir).filename().native());
    return std::find_if(mods.begin(), mods.end(),
        [&](const ModEntry& m) { return m.kind == ModKind::Files && _stricmp(m.name.c_str(), name.c_str()) == 0; });
}

// Size and time of a file: enough to notice that a mod was updated or the game was patched.
std::string stamp(const fs::path& file)
{
    std::error_code ec;
    const uintmax_t size = fs::file_size(file, ec);
    const auto time = fs::last_write_time(file, ec);
    return ec ? std::string("-") : std::to_string(size) + "," + std::to_string(time.time_since_epoch().count());
}

std::vector<std::string> split(const std::string& line)
{
    std::vector<std::string> out(1);
    for (const char c : line) {
        if (c == '|') { // never in a Windows file name or a field name
            out.emplace_back();
        } else if (c != '\r') {
            out.back() += c;
        }
    }
    return out;
}

struct Info {
    std::string game;                                          // stamp of the game's file
    std::vector<std::pair<std::string, std::string>> sources;  // name, stamp
    MergedInfo shown;
};

std::optional<Info> read_info(const fs::path& game_dir)
{
    std::ifstream in(merged_dir(game_dir) / k_info, std::ios::binary);
    if (!in) {
        return std::nullopt;
    }
    Info info;
    for (std::string line; std::getline(in, line);) {
        const auto f = split(line);
        if (f[0] == "game" && f.size() == 2) {
            info.game = f[1];
        } else if (f[0] == "mod" && f.size() == 4) {
            info.sources.push_back({ f[1], f[2] });
            info.shown.sources.push_back({ f[1], (size_t)std::strtoull(f[3].c_str(), nullptr, 10) });
        } else if (f[0] == "clashes" && f.size() == 2) {
            info.shown.clash_count = (size_t)std::strtoull(f[1].c_str(), nullptr, 10);
        } else if (f[0] == "clash" && f.size() == 6) {
            info.shown.clashes.push_back({ f[1], (int32_t)std::strtol(f[2].c_str(), nullptr, 10), f[3], f[4], f[5] });
        }
    }
    return info;
}

} // namespace

bool is_merged_mod(const ModEntry& mod)
{
    return mod.kind == ModKind::Files && (_stricmp(mod.name.c_str(), k_merged_name) == 0 || has_record(mod.path));
}

std::vector<ModEntry> merge_candidates(const std::vector<ModEntry>& mods)
{
    std::vector<ModEntry> out;
    std::error_code ec;
    for (const ModEntry& m : mods) { // scan_mods order: file mods by priority
        if (m.kind == ModKind::Files && !is_merged_mod(m) && fs::is_regular_file(m.path / L"regulation.bin", ec)) {
            out.push_back(m);
        }
    }
    return out;
}

std::vector<MergeMod> merge_sources(const std::vector<ModEntry>& mods)
{
    std::vector<MergeMod> out;
    for (const ModEntry& m : merge_candidates(mods)) {
        if (m.enabled) {
            out.push_back({ m.name, m.path / L"regulation.bin" });
        }
    }
    return out;
}

bool apply_merge_choice(const fs::path& game_dir, const std::set<std::string>& picked)
{
    const auto mods = scan_mods(game_dir, read_ini(game_dir / L"mod_loader_config.ini"), SessionLog {});
    bool ok = true;
    for (const ModEntry& m : merge_candidates(mods)) {
        const bool on = picked.count(m.name) != 0;
        if (m.enabled != on) {
            ok = set_enabled(game_dir, m, on) && ok;
        }
    }
    return ok;
}

MergedState merged_state(const fs::path& game_dir, const std::vector<ModEntry>& mods)
{
    std::error_code ec;
    const auto merged = find_merged(game_dir, mods);
    const auto info = read_info(game_dir);
    if (merged == mods.end() || !info || !fs::is_regular_file(merged_dir(game_dir) / L"regulation.bin", ec)) {
        return MergedState::None;
    }
    if (!merged->enabled) {
        return MergedState::Off;
    }
    const auto sources = merge_sources(mods);
    bool same = info->game == stamp(game_dir / L"regulation.bin") && sources.size() == info->sources.size();
    for (size_t i = 0; same && i < sources.size(); ++i) {
        same = sources[i].name == info->sources[i].first && stamp(sources[i].file) == info->sources[i].second;
    }
    // A mod moved above the merged one would replace it.
    for (auto it = mods.begin(); same && it != merged; ++it) {
        same = it->kind != ModKind::Files || !it->enabled || !fs::is_regular_file(it->path / L"regulation.bin", ec);
    }
    return same ? MergedState::Current : MergedState::Stale;
}

std::optional<MergedInfo> read_merged_info(const fs::path& game_dir)
{
    auto info = read_info(game_dir);
    if (!info) {
        return std::nullopt;
    }
    return std::move(info->shown);
}

MergeResult build_merged_mod(const fs::path& game_dir, const std::vector<MergeMod>& sources)
{
    MergeResult result;
    const auto fail = [&](std::string why) {
        result.error = std::move(why);
        return result;
    };
    const fs::path dir = merged_dir(game_dir), temp = game_dir / L"emm_merge.tmp";
    std::error_code ec;
    if (sources.size() < 2) {
        return fail(tx("Birleştirmek için en az iki mod seçilmeli.", "Choose at least two mods to combine."));
    }
    if (fs::exists(dir, ec) && !fs::exists(dir / k_info, ec) && !fs::is_regular_file(dir / k_new_info, ec) && !fs::is_empty(dir, ec)) {
        return fail(tx("mods klasöründeki \"Merged regulation\" uygulamanın yazdığı bir klasör değil (merge_info.txt yok). Modlarım'dan kaldır, sonra yeniden birleştir.",
            "The \"Merged regulation\" folder in mods was not written by this app (merge_info.txt is missing). Remove it in My Mods, then combine the mods again."));
    }
    // Stamps are taken before reading, so a file changed during the merge shows as out of date.
    std::string info = "game|" + stamp(game_dir / L"regulation.bin") + "\n";
    std::vector<std::string> stamps;
    for (const MergeMod& m : sources) {
        stamps.push_back(stamp(m.file));
    }
    result = merge_regulations(game_dir / L"regulation.bin", sources, temp);
    if (!result.error.empty()) {
        fs::remove(temp, ec);
        return result;
    }
    for (size_t i = 0; i < sources.size(); ++i) {
        info += "mod|" + sources[i].name + "|" + stamps[i] + "|" + std::to_string(result.changes[i]) + "\n";
    }
    info += "clashes|" + std::to_string(result.clash_count) + "\n";
    for (const MergeClash& c : result.clashes) {
        info += "clash|" + c.table + "|" + std::to_string(c.row) + "|" + c.field + "|" + c.winner + "|" + c.loser + "\n";
    }
    const std::string failed = tx("Birleştirilmiş mod yazılamadı.", "The combined mod could not be written.");
    fs::create_directories(dir, ec);
    // The record first: if it cannot be written, the old merged file and its record stay as they were.
    bool written = false;
    {
        std::ofstream out(dir / k_new_info, std::ios::binary | std::ios::trunc);
        out << info;
        written = (bool)out.flush();
    }
    if (written) {
        fs::rename(temp, dir / L"regulation.bin", ec);
        written = !ec;
    }
    if (!written) {
        fs::remove(temp, ec);
        fs::remove(dir / k_new_info, ec);
        return fail(failed);
    }
    fs::rename(dir / k_new_info, dir / k_info, ec);
    return ec ? fail(failed) : result;
}

bool activate_merged_mod(const fs::path& game_dir)
{
    const auto find = [&](std::vector<ModEntry>& mods) { return mods.begin() + (find_merged(game_dir, mods) - mods.cbegin()); };
    const fs::path config = game_dir / L"mod_loader_config.ini";
    auto mods = scan_mods(game_dir, read_ini(config), SessionLog {});
    auto it = find(mods);
    if (it == mods.end() || !set_enabled(game_dir, *it, true)) {
        return false;
    }
    mods = scan_mods(game_dir, read_ini(config), SessionLog {});
    it = find(mods);
    if (it == mods.end()) {
        return false;
    }
    const int above = (int)std::count_if(mods.begin(), it, [](const ModEntry& m) { return m.kind == ModKind::Files; });
    if (above && !move_mod(game_dir, *it, -above)) {
        return false;
    }
    return sync_coop_merged(game_dir, true);
}

bool sync_coop_merged(const fs::path& game_dir, bool turn_on)
{
    const Ini ini = read_ini(game_dir / L"mod_loader_config.ini");
    if (!ini.count("disabled_coop")) {
        return true;
    }
    const auto mods = scan_mods(game_dir, coop_ini(ini), SessionLog {});
    const auto merged = find_merged(game_dir, mods);
    const auto info = read_info(game_dir);
    if (merged == mods.end() || !info) {
        return true;
    }
    bool fits = info->game == stamp(game_dir / L"regulation.bin");
    for (const auto& [name, made_from] : info->sources) {
        fits = fits && std::any_of(mods.begin(), mods.end(), [&](const ModEntry& m) {
            return m.kind == ModKind::Files && m.enabled && m.name == name && stamp(m.path / L"regulation.bin") == made_from;
        });
    }
    if (merged->enabled == fits || (fits && !turn_on)) {
        return true;
    }
    return set_coop_enabled(game_dir, *merged, fits);
}

LaunchMerge prepare_merged_for_launch(const fs::path& game_dir)
{
    LaunchMerge out;
    const fs::path config = game_dir / L"mod_loader_config.ini";
    const auto mods = scan_mods(game_dir, read_ini(config), SessionLog {});
    if (merged_state(game_dir, mods) == MergedState::Stale) {
        const auto sources = merge_sources(mods);
        const MergeResult r = build_merged_mod(game_dir, sources);
        if (r.error.empty() && activate_merged_mod(game_dir)) {
            out.what = LaunchMerge::Rebuilt;
        } else {
            out.why = sources.size() < 2 ? std::string() : r.error; // "choose two mods" explains nothing here
            out.what = set_enabled(game_dir, *find_merged(game_dir, mods), false) ? LaunchMerge::SwitchedOff : LaunchMerge::Failed;
        }
    }
    if (!sync_coop_merged(game_dir, false)) {
        out.what = LaunchMerge::Failed;
    }
    return out;
}

} // namespace mgr
