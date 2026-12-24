#include "manager/lang.h"
#include "contract.h"
#include "manager/core/manager_core.h"

#include <algorithm>
#include <fstream>
#include <set>
#include <sstream>

namespace mgr {

static std::vector<std::string_view> split_tabs(std::string_view line)
{
    std::vector<std::string_view> fields;
    for (size_t start = 0;;) {
        size_t tab = line.find('\t', start);
        fields.push_back(line.substr(start, tab == std::string_view::npos ? std::string_view::npos : tab - start));
        if (tab == std::string_view::npos) {
            return fields;
        }
        start = tab + 1;
    }
}

SessionLog parse_session_log(std::string_view text)
{
    SessionLog log;
    for (size_t pos = 0; pos < text.size();) {
        size_t end = text.find('\n', pos);
        if (end == std::string_view::npos) {
            end = text.size();
        }
        std::string_view line = text.substr(pos, end - pos);
        pos = end + 1;
        if (!line.empty() && line.back() == '\r') {
            line.remove_suffix(1);
        }

        auto f = split_tabs(line);
        if (f.size() < 2) {
            continue; // human-readable lines
        }
        std::string name(f[1]);
        std::string detail = f.size() > 2 ? std::string(f[2]) : std::string();
        if (f[0] == LOG_SESSION) {
            log = SessionLog {}; // only the last session counts
            log.present = true;
            log.started = name;
            log.version = detail;
            log.game_version = f.size() > 3 ? std::string(f[3]) : std::string();
        } else if (f[0] == LOG_HOOKFAIL) {
            log.hook_failed[name] = detail;
        } else if (f[0] == LOG_LOADED) {
            log.loaded[name] = detail;
        } else if (f[0] == LOG_FAILED) {
            log.failed[name] = detail;
        } else if (f[0] == LOG_FILES) {
            log.files[name] = detail;
        } else if (f[0] == LOG_CRASH && f.size() >= 5) {
            log.crash = SessionLog::Crash { name == "-" ? "" : name, detail, std::string(f[3]), std::string(f[4]) };
        }
    }
    return log;
}

std::string crash_code_text(const std::string& code)
{
    const std::pair<uint32_t, const char*> known[] = {
        { 0xC0000005, tx("bellek erişim hatası", "memory access error") },
        { 0xC00000FD, tx("yığın taşması (sonsuz döngü ya da çok derin çağrı)", "stack overflow (endless loop or very deep calls)") },
        { 0xC0000094, tx("sıfıra bölme", "division by zero") },
        { 0xC000001D, tx("geçersiz işlemci komutu", "illegal processor instruction") },
        { 0xC0000409, tx("güvenlik denetimi: bellek taşması", "security check: buffer overrun") },
        { 0xC0000374, tx("bellek yığını bozuldu", "heap corruption") },
        { 0x80000003, tx("kesme noktası", "breakpoint") },
    };
    const uint32_t v = (uint32_t)strtoul(code.c_str(), nullptr, 16);
    for (const auto& [k, text] : known) {
        if (k == v) {
            return code + "  ·  " + text;
        }
    }
    return code;
}

SessionLog read_session_log(const fs::path& game_dir)
{
    std::ifstream in(game_dir / L"mod_loader_log.txt", std::ios::binary);
    std::stringstream text;
    text << in.rdbuf();
    return parse_session_log(text.str());
}

std::vector<PlaySession> parse_session_history(std::string_view text)
{
    std::vector<size_t> starts;
    const std::string_view tag = LOG_SESSION "\t";
    for (size_t at = text.find(tag); at != std::string_view::npos; at = text.find(tag, at + 1)) {
        if (at == 0 || text[at - 1] == '\n') {
            starts.push_back(at);
        }
    }
    std::vector<PlaySession> out;
    for (size_t i = starts.size(); i-- > 0 && out.size() < 30;) {
        const std::string_view part = text.substr(starts[i], (i + 1 < starts.size() ? starts[i + 1] : text.size()) - starts[i]);
        out.push_back({ parse_session_log(part), part.find("\nCo-op mod list") != std::string_view::npos });
    }
    return out;
}

std::vector<PlaySession> read_session_history(const fs::path& game_dir)
{
    std::stringstream text;
    for (const wchar_t* name : { L"mod_loader_history.txt", L"mod_loader_log.txt" }) {
        std::ifstream in(game_dir / name, std::ios::binary);
        if (in && in.peek() != std::char_traits<char>::eof()) {
            text << in.rdbuf() << '\n';
        }
    }
    return parse_session_history(text.str());
}

std::vector<std::string> loaded_mods(const SessionLog& log, const Ini& ini)
{
    std::vector<std::string> out;
    for (const auto& [name, _] : log.loaded) {
        out.push_back(name);
    }
    for (const auto& [name, _] : log.files) {
        if (part_owners(ini, name).empty()) { // else a DLL mod's own folder, which the loader reports like a mod
            out.push_back(name);
        }
    }
    return out;
}

static size_t count_files(const fs::path& dir)
{
    size_t n = 0;
    std::error_code ec;
    for (fs::recursive_directory_iterator it(dir, fs::directory_options::skip_permission_denied, ec), end; !ec && it != end; it.increment(ec)) {
        n += it->is_regular_file(ec) ? 1 : 0;
    }
    return n;
}

std::vector<ModEntry> scan_mods(const fs::path& game_dir, const Ini& ini, const SessionLog& log)
{
    const fs::path mods_dir = game_dir / L"mods";
    std::vector<ModEntry> out;
    std::set<std::wstring> dll_stems;

    for (const auto& d : list_dll_mods(mods_dir, ini)) {
        ModEntry e { d.name, ModKind::Dll, d.path, !d.disabled, d.order, 0, LastSession::NotSeen, {} };
        if (e.enabled && log.loaded.count(d.name)) {
            e.last = LastSession::Loaded;
        } else if (e.enabled && log.failed.count(d.name)) {
            e.last = LastSession::Failed;
            e.last_detail = log.failed.at(d.name);
        }
        out.push_back(std::move(e));
        dll_stems.insert(normalize_rel(d.path.stem().native()));
    }

    // What a DLL mod in the list looks for in mods\ by its name is no mod.
    const auto is_part = [&](const fs::path& folder) {
        const auto owners = part_owners(ini, u8(folder.filename().native()));
        return normalize_rel(folder.parent_path().native()) == normalize_rel(mods_dir.native())
            && std::any_of(owners.begin(), owners.end(), [&](const std::string& o) { return dll_stems.count(normalize_rel(wide(o))) != 0; });
    };

    // Candidates in loader priority order. With a [files] list, folders missing from it come last, inactive.
    struct Candidate {
        std::string name;
        fs::path path;
        bool listed;
    };
    std::vector<Candidate> candidates;
    std::set<std::wstring> listed_paths;
    const bool has_list = ini.count("files") && !ini.at("files").empty();
    if (has_list) {
        for (const auto& [name, value] : ini.at("files")) {
            fs::path p = wide(value);
            p = p.is_absolute() ? p : game_dir / p;
            if (!is_mod_folder(game_dir, p) || is_part(p)) {
                continue;
            }
            candidates.push_back({ name, p, true });
            listed_paths.insert(normalize_rel(p.native()));
        }
    }
    std::vector<fs::path> folders;
    std::error_code ec;
    for (const auto& e : fs::directory_iterator(mods_dir, ec)) {
        if (e.is_directory() && !is_install_leftover(e.path()) && !dll_stems.count(normalize_rel(e.path().filename().native())) && !is_part(e.path())) {
            folders.push_back(e.path());
        }
    }
    std::sort(folders.begin(), folders.end());
    for (const auto& f : folders) {
        if (!listed_paths.count(normalize_rel(f.native()))) {
            candidates.push_back({ u8(f.filename().native()), f, !has_list });
        }
    }

    for (size_t i = 0; i < candidates.size(); ++i) {
        const auto& c = candidates[i];
        ModEntry e { c.name, ModKind::Files, c.path, c.listed && !is_folder_disabled(ini, c.name), (long long)i,
            count_files(c.path), LastSession::NotSeen, {} };
        if (e.enabled && log.failed.count(c.name)) { // a DLL from its dll\ folder did not load
            e.last = LastSession::Failed;
            e.last_detail = log.failed.at(c.name);
        } else if (e.enabled && log.files.count(c.name)) {
            e.last = LastSession::Loaded;
        }
        if (const std::string* s = ini_get(ini, "savefile", c.name); s && is_save_name(*s)) {
            e.savefile = *s;
        }
        out.push_back(std::move(e));
    }
    return out;
}

} // namespace mgr
