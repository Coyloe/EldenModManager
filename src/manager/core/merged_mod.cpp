#include "manager/core/merged_mod.h"

#include "manager/lang.h"
#include "manager/core/game_archive.h"
#include "manager/core/originals.h"
#include "manager/core/pack_merge.h"
#include "manager/core/text_merge.h"

#include <algorithm>
#include <fstream>
#include <map>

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

// Containers of many small files, which mods change one by one: animations, materials, menu pictures, enemy behaviour,
// dialogue, effects. A model and its textures are one thing, however many files they are: those are not among them.
struct PackFolder {
    const wchar_t *folder, *ending;
};
constexpr PackFolder k_packs[] = { { L"chr", L".anibnd.dcx" }, { L"material", L".matbinbnd.dcx" }, { L"menu\\hi", L".tpf.dcx" }, { L"menu\\hi", L".sblytbnd.dcx" },
    { L"menu\\low", L".tpf.dcx" }, { L"menu\\low", L".sblytbnd.dcx" }, { L"script", L".luabnd.dcx" }, { L"script\\talk", L".talkesdbnd.dcx" }, { L"sfx", L".ffxbnd.dcx" } };

bool is_text(const std::wstring& rel)
{
    return rel.starts_with(L"msg\\") && rel.ends_with(L".msgbnd.dcx");
}

bool is_pack(const std::wstring& rel)
{
    const size_t cut = rel.rfind(L'\\');
    return cut != std::wstring::npos
        && std::any_of(std::begin(k_packs), std::end(k_packs), [&](const PackFolder& p) { return rel.compare(0, cut, p.folder) == 0 && rel.ends_with(p.ending); });
}

// What is merged in one go: the pictures of a menu with the file that says where each one is, anything else by itself.
std::wstring job_of(const std::wstring& rel)
{
    for (const std::wstring_view ending : { L".tpf.dcx", L".sblytbnd.dcx" }) {
        if (rel.starts_with(L"menu\\") && rel.ends_with(ending)) {
            return rel.substr(0, rel.size() - ending.size());
        }
    }
    return rel;
}

struct MergeFile {
    std::wstring rel; // as the loader serves it: "msg\\engus\\item.msgbnd.dcx", lower case
    std::string stamp;
};
// What a mod gives to a merge.
struct Brings {
    std::string tables;           // stamp of its regulation.bin, "-" when it has none
    std::vector<MergeFile> files; // texts and containers, sorted

    bool own() const // values or texts: these count even when no other mod has them
    {
        return tables != "-" || std::any_of(files.begin(), files.end(), [](const MergeFile& f) { return is_text(f.rel); });
    }
};

Brings brings(const fs::path& mod_dir)
{
    Brings out { stamp(mod_dir / L"regulation.bin"), {} };
    std::vector<fs::path> folders;
    std::error_code ec;
    for (fs::directory_iterator lang(mod_dir / L"msg", ec), end; !ec && lang != end; lang.increment(ec)) {
        std::error_code e;
        if (lang->is_directory(e)) {
            folders.push_back(lang->path());
        }
    }
    for (const PackFolder& p : k_packs) {
        if (folders.empty() || folders.back() != mod_dir / p.folder) {
            folders.push_back(mod_dir / p.folder);
        }
    }
    for (const fs::path& folder : folders) {
        const std::wstring in = normalize_rel(folder.lexically_relative(mod_dir).native()) + L"\\";
        std::error_code e;
        for (fs::directory_iterator it(folder, e), end; !e && it != end; it.increment(e)) {
            std::wstring rel = in + normalize_rel(it->path().filename().native());
            std::error_code e2;
            if ((is_text(rel) || is_pack(rel)) && it->is_regular_file(e2)) { // the listing already knows size and time
                out.files.push_back({ std::move(rel), std::to_string(it->file_size(e2)) + "," + std::to_string(it->last_write_time(e2).time_since_epoch().count()) });
            }
        }
    }
    std::sort(out.files.begin(), out.files.end(), [](const MergeFile& a, const MergeFile& b) { return a.rel < b.rel; });
    return out;
}

// Stamp of everything a mod gives to a merge. With nothing but regulation.bin it is that one's alone, as older records have it.
std::string stamp_of(const Brings& b)
{
    uint64_t h = 14695981039346656037ull;
    for (const MergeFile& f : b.files) {
        for (const char c : u8(f.rel) + ":" + f.stamp + ";") {
            h = (h ^ (uint8_t)c) * 1099511628211ull;
        }
    }
    return b.files.empty() ? b.tables : b.tables + ",t" + std::to_string(h);
}

std::string mod_stamp(const fs::path& mod_dir)
{
    return stamp_of(brings(mod_dir));
}

// Which of these mods have something to do with a merge: values, texts, or a container that another one of them brings
// too. A container only one mod has reaches the game as it is.
std::vector<bool> taking_part(const std::vector<Brings>& all)
{
    std::map<std::wstring, std::set<size_t>> holders;
    for (size_t i = 0; i < all.size(); ++i) {
        for (const MergeFile& f : all[i].files) {
            if (is_pack(f.rel)) {
                holders[job_of(f.rel)].insert(i);
            }
        }
    }
    std::vector<bool> out;
    for (const Brings& b : all) {
        out.push_back(b.own() || std::any_of(b.files.begin(), b.files.end(), [&](const MergeFile& f) { return is_pack(f.rel) && holders[job_of(f.rel)].size() > 1; }));
    }
    return out;
}

struct Source {
    const ModEntry* mod;
    Brings what;
};

// File mods that take part, winner first; the merged mod itself is never one.
std::vector<Source> sources_in(const std::vector<ModEntry>& mods, bool enabled_only)
{
    std::vector<Source> out;
    std::vector<Brings> all;
    for (const ModEntry& m : mods) { // scan_mods order: file mods by priority
        if (m.kind == ModKind::Files && (m.enabled || !enabled_only) && !is_merged_mod(m)) {
            all.push_back(brings(m.path));
            out.push_back({ &m, {} });
        }
    }
    const std::vector<bool> in = taking_part(all);
    size_t kept = 0;
    for (size_t i = 0; i < out.size(); ++i) {
        if (in[i]) {
            out[kept++] = { out[i].mod, std::move(all[i]) };
        }
    }
    out.resize(kept);
    return out;
}

// Stamp of the game's packed data: its indexes, one of which changes with every file the game changes.
std::string archives_stamp(const fs::path& game_dir)
{
    std::string out;
    for (const wchar_t* name : { L"Data0.bhd", L"Data1.bhd", L"Data2.bhd", L"Data3.bhd", L"DLC.bhd" }) {
        out += (out.empty() ? "" : ";") + stamp(game_dir / name);
    }
    return out;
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
    std::string archive;                                       // of the packed data the texts came from; "" without texts
    std::string archives;                                      // of all packed data, when there are containers from it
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
        } else if (f[0] == "archive" && f.size() == 2) {
            info.archive = f[1];
        } else if (f[0] == "archives" && f.size() == 2) {
            info.archives = f[1];
        } else if (f[0] == "texts" && f.size() == 2) {
            info.shown.text_files = (size_t)std::strtoull(f[1].c_str(), nullptr, 10);
        } else if (f[0] == "packs" && f.size() == 2) {
            info.shown.pack_files = (size_t)std::strtoull(f[1].c_str(), nullptr, 10);
        } else if (f[0] == "text_error" && f.size() == 2) {
            info.shown.file_error = f[1];
        } else if (f[0] == "mod" && f.size() == 4) {
            info.sources.push_back({ f[1], f[2] });
            info.shown.sources.push_back({ f[1], (size_t)std::strtoull(f[3].c_str(), nullptr, 10) });
        } else if (f[0] == "moved" && f.size() == 3) {
            info.shown.moved[f[1]] = f[2];
        } else if (f[0] == "lost" && f.size() == 2) {
            info.shown.lost = (size_t)std::strtoull(f[1].c_str(), nullptr, 10);
        } else if (f[0] == "clashes" && f.size() == 2) {
            info.shown.clash_count = (size_t)std::strtoull(f[1].c_str(), nullptr, 10);
        } else if (f[0] == "clash" && f.size() == 6) {
            info.shown.clashes.push_back({ f[1], (int32_t)std::strtol(f[2].c_str(), nullptr, 10), f[3], f[4], f[5] });
        }
    }
    return info;
}

// Is the game still the one the merge was made for?
bool same_game(const Info& info, const fs::path& game_dir)
{
    return info.game == stamp(game_dir / L"regulation.bin") && (info.archive.empty() || info.archive == stamp(game_dir / L"Data0.bhd"))
        && (info.archives.empty() || info.archives == archives_stamp(game_dir));
}

} // namespace

bool can_combine(const std::wstring& rel)
{
    return rel == L"regulation.bin" || is_text(rel) || is_pack(rel);
}

bool has_merge_files(const fs::path& mod_dir)
{
    const Brings b = brings(mod_dir);
    return b.tables != "-" || !b.files.empty();
}

bool is_merged_mod(const ModEntry& mod)
{
    return mod.kind == ModKind::Files && (_stricmp(mod.name.c_str(), k_merged_name) == 0 || has_record(mod.path));
}

std::vector<ModEntry> merge_candidates(const std::vector<ModEntry>& mods)
{
    std::vector<ModEntry> out;
    for (const Source& s : sources_in(mods, false)) {
        out.push_back(*s.mod);
    }
    return out;
}

std::vector<MergeMod> merge_sources(const std::vector<ModEntry>& mods)
{
    std::vector<MergeMod> out;
    for (const Source& s : sources_in(mods, true)) {
        out.push_back({ s.mod->name, s.mod->path / L"regulation.bin" });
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
    const auto merged = find_merged(game_dir, mods);
    const auto info = read_info(game_dir);
    if (merged == mods.end() || !info || !has_merge_files(merged_dir(game_dir))) {
        return MergedState::None;
    }
    if (!merged->enabled) {
        return MergedState::Off;
    }
    const auto sources = sources_in(mods, true);
    bool same = same_game(*info, game_dir) && sources.size() == info->sources.size();
    for (size_t i = 0; same && i < sources.size(); ++i) {
        same = sources[i].mod->name == info->sources[i].first && stamp_of(sources[i].what) == info->sources[i].second
            && sources[i].mod > &*merged; // one moved above the merged mod would replace it
    }
    return same ? MergedState::Current : MergedState::Stale;
}

std::set<std::string> take_combined(const fs::path& game_dir, const std::vector<ModEntry>& mods, Conflicts& c)
{
    std::set<std::string> out;
    const auto merged = find_merged(game_dir, mods);
    if (merged == mods.end() || merged_state(game_dir, mods) != MergedState::Current) {
        return out;
    }
    std::erase_if(c, [&](const auto& kv) {
        if (!can_combine(kv.first) || kv.second.front() != merged->name) { // a file that could not be merged is still a clash
            return false;
        }
        out.insert(kv.second.begin(), kv.second.end());
        return true;
    });
    return out;
}

std::optional<MergedInfo> read_merged_info(const fs::path& game_dir)
{
    auto info = read_info(game_dir);
    if (!info) {
        return std::nullopt;
    }
    return std::move(info->shown);
}

bool made_for_another(const fs::path& game_dir, const fs::path& regulation)
{
    const std::string own = data_version(regulation), game = data_version(game_dir / L"regulation.bin");
    return !own.empty() && !game.empty() && own != game;
}

MergeResult build_merged_mod(const fs::path& game_dir, const std::vector<MergeMod>& sources, const fs::path& originals, GameFileReader read_game)
{
    MergeResult result;
    const fs::path dir = merged_dir(game_dir), temp = game_dir / L"emm_merge.tmp";
    std::error_code ec;
    const auto fail = [&](std::string why) {
        std::error_code e;
        fs::remove_all(temp, e);
        result.error = std::move(why);
        return result;
    };
    const bool moving = std::any_of(sources.begin(), sources.end(), [&](const MergeMod& m) { return made_for_another(game_dir, m.file); });
    if (sources.size() < 2 && !moving) {
        return fail(tx("Birleştirmek için en az iki mod seçilmeli.", "Choose at least two mods to combine."));
    }
    if (fs::exists(dir, ec) && !fs::exists(dir / k_info, ec) && !fs::is_regular_file(dir / k_new_info, ec) && !fs::is_empty(dir, ec)) {
        return fail(tx("mods klasöründeki \"Merged regulation\" uygulamanın yazdığı bir klasör değil (merge_info.txt yok). Modlarım'dan kaldır, sonra yeniden birleştir.",
            "The \"Merged regulation\" folder in mods was not written by this app (merge_info.txt is missing). Remove it in My Mods, then combine the mods again."));
    }
    const std::string failed = tx("Birleştirilmiş mod yazılamadı.", "The combined mod could not be written.");
    fs::remove_all(temp, ec); // left over from a merge that was cut off
    fs::create_directories(temp, ec);
    if (ec) {
        return fail(failed);
    }
    // Stamps are taken before reading, so a file changed during the merge shows as out of date.
    std::string info = "game|" + stamp(game_dir / L"regulation.bin") + "\n";
    const std::string archive_stamp = stamp(game_dir / L"Data0.bhd"), all_archives = archives_stamp(game_dir);
    std::vector<std::string> names;
    std::vector<Brings> bring;
    std::vector<MergeMod> tables;
    std::vector<size_t> table_mods; // tables[i] is sources[table_mods[i]]
    std::map<std::wstring, std::vector<TextSource>> texts;
    std::map<std::wstring, std::map<std::wstring, std::set<size_t>>> packs; // job, file, the mods that have it
    for (size_t i = 0; i < sources.size(); ++i) {
        const fs::path mod_dir = sources[i].file.parent_path();
        names.push_back(sources[i].name);
        bring.push_back(brings(mod_dir));
        if (bring[i].tables != "-") {
            tables.push_back(sources[i]);
            table_mods.push_back(i);
        }
        for (const MergeFile& f : bring[i].files) {
            if (is_text(f.rel)) {
                texts[f.rel].push_back({ i, mod_dir / f.rel });
            } else {
                packs[job_of(f.rel)][f.rel].insert(i);
            }
        }
    }
    std::erase_if(texts, [](const auto& t) { return t.second.size() < 2; }); // a lone file already reaches the game
    result.changes.assign(sources.size(), 0);
    result.moved_from.assign(sources.size(), "");
    const bool merge_tables = tables.size() >= 2 || moving;
    if (merge_tables) {
        MergeResult r = merge_regulations(game_dir / L"regulation.bin", tables, temp / L"regulation.bin",
            [&](const std::string& version) { return find_original(originals, version); });
        if (!r.error.empty()) {
            result.needs = r.needs;
            return fail(r.error);
        }
        for (size_t i = 0; i < r.changes.size(); ++i) {
            result.changes[table_mods[i]] = r.changes[i];
            result.moved_from[table_mods[i]] = r.moved_from[i];
        }
        result.clashes = std::move(r.clashes);
        result.clash_count = r.clash_count;
        result.lost = r.lost;
    }
    if (!read_game) { // opens nothing before the first file is asked for
        read_game = [archive = std::make_shared<GameArchive>(game_dir)](const std::string& path, std::string& error) { return archive->read(path, error); };
    }
    const fs::path oodle = game_dir / L"oo2core_6_win64.dll";
    const auto from_game = [&](const std::wstring& rel, std::string& error) {
        std::string path = "/" + u8(rel);
        std::replace(path.begin(), path.end(), '\\', '/');
        return read_game(path, error);
    };
    const auto write = [&](const std::wstring& rel, const mdl::Bytes& data) {
        std::error_code e;
        fs::create_directories((temp / rel).parent_path(), e);
        std::ofstream out(temp / rel, std::ios::binary | std::ios::trunc);
        out.write((const char*)data.data(), data.size());
        return (bool)out.flush();
    };
    // The rest is still worth having when a file cannot be merged; the window says which one it was.
    const auto not_merged = [&](const std::wstring& rel, const std::string& why) {
        if (result.file_error.empty()) {
            result.file_error = u8(fs::path(rel).filename().native()) + ": " + why;
        }
    };
    for (const auto& [rel, from] : texts) {
        std::string error;
        const auto game = from_game(rel, error);
        const auto merged = game ? merge_texts(*game, from, names, u8(fs::path(rel).parent_path().filename().native()), oodle, result, error) : std::nullopt;
        if (!merged) {
            not_merged(rel, error);
            continue;
        }
        if (!write(rel, *merged)) {
            return fail(failed);
        }
        ++result.text_files;
    }
    for (const auto& [job, files] : packs) {
        std::set<size_t> mods;
        for (const auto& [rel, holders] : files) {
            mods.insert(holders.begin(), holders.end());
        }
        if (mods.size() < 2) {
            continue;
        }
        std::vector<PackPart> parts;
        std::string error;
        for (const auto& [rel, holders] : files) {
            auto game = from_game(rel, error);
            if (!game) {
                not_merged(rel, error);
                break;
            }
            const fs::path name = fs::path(job).filename();
            const bool menu = rel.starts_with(L"menu\\"); // the same names in hi and low; its two files are shown as one
            parts.push_back({ menu ? u8(name.native()) + " (" + u8(fs::path(rel).parent_path().filename().native()) + ")" : u8(name.stem().native()), std::move(*game) });
        }
        if (parts.size() < files.size()) {
            continue;
        }
        std::vector<PackSource> from;
        for (const size_t i : mods) {
            from.push_back({ i, {} });
            for (const auto& [rel, holders] : files) {
                from.back().files.push_back(holders.count(i) ? sources[i].file.parent_path() / rel : fs::path());
            }
        }
        const auto merged = merge_packs(std::move(parts), from, names, oodle, result, error);
        if (!merged) {
            not_merged(files.begin()->first, error);
            continue;
        }
        size_t part = 0;
        for (const auto& [rel, holders] : files) {
            if (!write(rel, (*merged)[part++])) {
                return fail(failed);
            }
            ++result.pack_files;
        }
    }
    if (!merge_tables && !result.text_files && !result.pack_files) {
        return fail(!result.file_error.empty() ? result.file_error
                                               : tx("Bu modlar aynı şeyleri değiştirmiyor; birleştirmeden de birlikte çalışırlar.",
                                                     "These mods do not change the same things; they already work together without combining."));
    }
    if (result.text_files) {
        info += "archive|" + archive_stamp + "\ntexts|" + std::to_string(result.text_files) + "\n";
    }
    if (result.pack_files) {
        info += "archives|" + all_archives + "\npacks|" + std::to_string(result.pack_files) + "\n";
    }
    if (!result.file_error.empty()) {
        info += "text_error|" + result.file_error + "\n"; // the name older records have for it
    }
    const std::vector<bool> in = taking_part(bring);
    for (size_t i = 0; i < sources.size(); ++i) {
        if (in[i]) { // one that shares nothing is not made from: merge_sources does not name it either
            info += "mod|" + sources[i].name + "|" + stamp_of(bring[i]) + "|" + std::to_string(result.changes[i]) + "\n";
        }
    }
    for (size_t i = 0; i < sources.size(); ++i) {
        if (!result.moved_from[i].empty()) {
            info += "moved|" + sources[i].name + "|" + result.moved_from[i] + "\n";
        }
    }
    info += "clashes|" + std::to_string(result.clash_count) + "\n";
    if (result.lost) {
        info += "lost|" + std::to_string(result.lost) + "\n";
    }
    for (const MergeClash& c : result.clashes) {
        info += "clash|" + c.table + "|" + std::to_string(c.row) + "|" + c.field + "|" + c.winner + "|" + c.loser + "\n";
    }
    fs::create_directories(dir, ec);
    // The record first: if it cannot be written, the old merged files and their record stay as they were.
    bool written = false;
    {
        std::ofstream out(dir / k_new_info, std::ios::binary | std::ios::trunc);
        out << info;
        written = (bool)out.flush();
    }
    if (!written) {
        return fail(failed);
    }
    // The old files step aside into the temp folder, the new ones move in; on a failure everything goes back.
    std::vector<std::pair<fs::path, fs::path>> moved; // from, to
    const auto move = [&](const fs::path& from, const fs::path& to) {
        std::error_code e;
        if (!fs::exists(from, e)) {
            return true;
        }
        fs::rename(from, to, e);
        if (!e) {
            moved.push_back({ from, to });
        }
        return !e;
    };
    for (const wchar_t* part : { L"regulation.bin", L"msg", L"chr", L"material", L"menu", L"script", L"sfx" }) {
        written = written && move(dir / part, temp / (std::wstring(L"old ") + part)) && move(temp / part, dir / part);
    }
    if (!written) {
        for (auto it = moved.rbegin(); it != moved.rend(); ++it) {
            fs::rename(it->second, it->first, ec);
        }
        fs::remove(dir / k_new_info, ec);
        return fail(failed);
    }
    fs::rename(dir / k_new_info, dir / k_info, ec);
    if (ec) {
        return fail(failed);
    }
    fs::remove_all(temp, ec);
    return result;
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
    bool fits = same_game(*info, game_dir);
    for (const auto& [name, made_from] : info->sources) {
        fits = fits && std::any_of(mods.begin(), mods.end(), [&](const ModEntry& m) {
            return m.kind == ModKind::Files && m.enabled && m.name == name && mod_stamp(m.path) == made_from;
        });
    }
    if (merged->enabled == fits || (fits && !turn_on)) {
        return true;
    }
    return set_coop_enabled(game_dir, *merged, fits);
}

LaunchMerge prepare_merged_for_launch(const fs::path& game_dir, const fs::path& originals)
{
    LaunchMerge out;
    const fs::path config = game_dir / L"mod_loader_config.ini";
    const auto mods = scan_mods(game_dir, read_ini(config), SessionLog {});
    if (merged_state(game_dir, mods) == MergedState::Stale) {
        const auto sources = merge_sources(mods);
        const MergeResult r = build_merged_mod(game_dir, sources, originals);
        if (r.error.empty() && activate_merged_mod(game_dir)) {
            out.what = LaunchMerge::Rebuilt;
        } else {
            out.why = sources.size() < 2 && r.needs.empty() ? std::string() : r.error; // "choose two mods" explains nothing here
            out.what = set_enabled(game_dir, *find_merged(game_dir, mods), false) ? LaunchMerge::SwitchedOff : LaunchMerge::Failed;
        }
    }
    if (!sync_coop_merged(game_dir, false)) {
        out.what = LaunchMerge::Failed;
    }
    return out;
}

} // namespace mgr
