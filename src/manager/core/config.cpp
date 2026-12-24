#include "manager/core/merged_mod.h"
#include "manager/lang.h"
#include "manager/core/manager_core.h"

#include <algorithm>
#include <fstream>
#include <shellapi.h>
#include <sstream>

// The manager's model of the config: [disabled] holds every mod that is off, [files] (once it exists) lists
// every file mod in priority order, [loadorder] (once the user reorders) gives every DLL mod an explicit order.

namespace mgr {

static std::string trim(std::string_view s)
{
    auto b = s.find_first_not_of(" \t\r");
    if (b == std::string_view::npos) {
        return {};
    }
    return std::string(s.substr(b, s.find_last_not_of(" \t\r") - b + 1));
}

static bool is_header(const std::string& line, std::string* name = nullptr)
{
    std::string t = trim(line);
    if (t.size() < 2 || t.front() != '[' || t.back() != ']') {
        return false;
    }
    if (name) {
        *name = trim(std::string_view(t).substr(1, t.size() - 2));
    }
    return true;
}

std::string set_section_lines(std::string_view text, const std::string& section, const std::vector<std::string>& lines)
{
    if (text.starts_with("\xEF\xBB\xBF")) { // a header behind a BOM would not be found, and be written twice
        text.remove_prefix(3);
    }
    std::vector<std::string> in;
    std::stringstream ss { std::string(text) };
    for (std::string l; std::getline(ss, l);) {
        if (!l.empty() && l.back() == '\r') {
            l.pop_back();
        }
        in.push_back(l);
    }

    std::vector<std::string> out;
    bool found = false;
    for (size_t i = 0; i < in.size();) {
        std::string name;
        if (!is_header(in[i], &name) || _stricmp(name.c_str(), section.c_str()) != 0) {
            out.push_back(in[i++]);
            continue;
        }
        const bool again = found; // the section a second time: read as one with the first, so its lines are in lines too
        found = true;
        if (!again) {
            out.push_back(in[i]);
        }
        ++i;
        for (; i < in.size() && !is_header(in[i]); ++i) {
            std::string t = trim(in[i]);
            if (!t.empty() && (t[0] == ';' || t[0] == '#')) {
                out.push_back(in[i]); // comments stay, key lines are replaced
            }
        }
        if (!again) {
            out.insert(out.end(), lines.begin(), lines.end());
            out.push_back("");
        }
    }
    if (!found) {
        if (!out.empty() && !trim(out.back()).empty()) {
            out.push_back("");
        }
        out.push_back("[" + section + "]");
        out.insert(out.end(), lines.begin(), lines.end());
    }

    std::string result;
    for (const auto& l : out) {
        result += l + "\n";
    }
    return result;
}

static fs::path config_file(const fs::path& game_dir)
{
    return game_dir / L"mod_loader_config.ini";
}

static std::string read_text(const fs::path& p)
{
    std::ifstream in(p, std::ios::binary);
    return std::string((std::istreambuf_iterator<char>(in)), {});
}

bool write_text(const fs::path& p, const std::string& text)
{
    fs::path tmp = p;
    tmp += L".tmp";
    std::ofstream out(tmp, std::ios::binary | std::ios::trunc);
    out << text;
    out.close(); // a full disk shows only here: until now the text sat in a buffer
    if (out && MoveFileExW(tmp.c_str(), p.c_str(), MOVEFILE_REPLACE_EXISTING)) {
        return true;
    }
    std::error_code ec;
    fs::remove(tmp, ec);
    return false;
}

// One line of a section, as read_ini gives it.
static std::string ini_line(const std::string& name, const std::string& value)
{
    return value.empty() ? ini_key(name) : ini_key(name) + " = " + value;
}

static std::string path_for_config(const fs::path& game_dir, const fs::path& p)
{
    fs::path rel = p.lexically_relative(game_dir);
    return !rel.empty() && *rel.begin() != L".." ? u8(rel.native()) : u8(p.native());
}

static bool has_section(const Ini& ini, const char* section)
{
    auto it = ini.find(section);
    return it != ini.end() && !it->second.empty();
}

// The mod's line in [disabled]: its name, or "X.dll" / "X/" when a mod of the other kind has the same name.
static std::string off_line(const std::vector<ModEntry>& mods, const ModEntry& mod)
{
    const bool twin = std::any_of(mods.begin(), mods.end(), [&](const ModEntry& m) { return m.kind != mod.kind && _stricmp(m.name.c_str(), mod.name.c_str()) == 0; });
    return !twin ? mod.name : mod.name + (mod.kind == ModKind::Dll ? ".dll" : "/");
}

// Writes [disabled] from the entries' enabled flags, plus [files] / [loadorder] from their order when asked.
static bool save(const fs::path& game_dir, const std::vector<ModEntry>& mods, bool files_list, bool load_order)
{
    std::vector<std::string> disabled, files, order;
    for (const auto& m : mods) {
        if (!m.enabled) {
            disabled.push_back(ini_key(off_line(mods, m)));
        }
        if (m.kind == ModKind::Files) {
            files.push_back(ini_key(m.name) + " = " + path_for_config(game_dir, m.path));
        } else {
            order.push_back(ini_key(m.name + ".dll") + " = " + std::to_string(m.order));
        }
    }
    std::string text = set_section_lines(read_text(config_file(game_dir)), "disabled", disabled);
    if (files_list) {
        text = set_section_lines(text, "files", files);
    }
    if (load_order) {
        text = set_section_lines(text, "loadorder", order);
    }
    return write_text(config_file(game_dir), text);
}

static std::vector<ModEntry>::iterator find_entry(std::vector<ModEntry>& mods, const ModEntry& mod)
{
    return std::find_if(mods.begin(), mods.end(), [&](const ModEntry& m) { return m.kind == mod.kind && m.name == mod.name; });
}

bool set_enabled(const fs::path& game_dir, const ModEntry& mod, bool enabled)
{
    const Ini ini = read_ini(config_file(game_dir));
    auto mods = scan_mods(game_dir, ini, SessionLog {});
    auto it = find_entry(mods, mod);
    if (it == mods.end()) {
        return false;
    }
    it->enabled = enabled;
    // With a [files] list, a file mod is only active when listed: rewrite the list so it includes this one.
    return save(game_dir, mods, mod.kind == ModKind::Files && has_section(ini, "files"), false);
}

bool set_coop_enabled(const fs::path& game_dir, const ModEntry& mod, bool enabled)
{
    const Ini ini = read_ini(config_file(game_dir));
    auto mods = scan_mods(game_dir, coop_ini(ini), SessionLog {});
    auto it = find_entry(mods, mod);
    if (it == mods.end()) {
        return false;
    }
    it->enabled = enabled;
    // "*" is no file name: it keeps the section there when nothing is off, so co-op stays separate.
    std::vector<std::string> off { "*" };
    for (const auto& m : mods) {
        if (!m.enabled) {
            off.push_back(ini_key(off_line(mods, m)));
        }
    }
    std::string text = set_section_lines(read_text(config_file(game_dir)), "disabled_coop", off);
    // With a [files] list, a folder missing from it loads in neither mode: list it, and keep it off outside co-op.
    const bool unlisted = enabled && mod.kind == ModKind::Files && has_section(ini, "files") && !ini_get(ini, "files", mod.name);
    if (unlisted) {
        std::vector<std::string> files, main_off;
        for (const auto& [name, value] : ini.at("files")) {
            files.push_back(ini_key(name) + " = " + value);
        }
        files.push_back(ini_key(mod.name) + " = " + path_for_config(game_dir, it->path));
        if (const auto d = ini.find("disabled"); d != ini.end()) {
            for (const auto& [name, _] : d->second) {
                main_off.push_back(ini_key(name));
            }
        }
        main_off.push_back(ini_key(off_line(mods, *it)));
        text = set_section_lines(set_section_lines(text, "files", files), "disabled", main_off);
    }
    if (!write_text(config_file(game_dir), text)) {
        return false;
    }
    // A mod that may be inside the merged one changed: the merged one goes off or comes back with it.
    if (it->kind == ModKind::Files && !is_merged_mod(*it) && has_merge_files(it->path)) {
        return sync_coop_merged(game_dir, true);
    }
    return true;
}

bool set_config_key(const fs::path& game_dir, const std::string& section, const std::string& key, const std::optional<std::string>& value)
{
    const Ini ini = read_ini(config_file(game_dir));
    std::vector<std::string> lines;
    if (const auto it = ini.find(section); it != ini.end()) {
        for (const auto& [name, v] : it->second) {
            if (_stricmp(name.c_str(), key.c_str()) != 0 && _stricmp(name.c_str(), (key + ".dll").c_str()) != 0) {
                lines.push_back(ini_line(name, v));
            }
        }
    }
    if (value) {
        lines.push_back(ini_line(key, *value));
    }
    return write_text(config_file(game_dir), set_section_lines(read_text(config_file(game_dir)), section, lines));
}

bool remove_config_section(const fs::path& game_dir, const std::string& section)
{
    const std::string text = read_text(config_file(game_dir));
    const std::string header = "[" + section + "]";
    std::string out;
    bool inside = false;
    for (size_t pos = 0; pos < text.size();) {
        size_t end = text.find('\n', pos);
        end = end == std::string::npos ? text.size() : end + 1;
        const std::string line = text.substr(pos, end - pos);
        pos = end;
        const size_t first = line.find('[');
        if (first != std::string::npos && line.find_first_not_of(" \t\xEF\xBB\xBF") == first) {
            inside = _strnicmp(line.c_str() + first, header.c_str(), header.size()) == 0;
        }
        if (!inside) {
            out += line;
        }
    }
    return out == text || write_text(config_file(game_dir), out);
}

bool move_mod(const fs::path& game_dir, const ModEntry& mod, int delta)
{
    auto mods = scan_mods(game_dir, read_ini(config_file(game_dir)), SessionLog {});
    std::vector<size_t> same_kind;
    for (size_t i = 0; i < mods.size(); ++i) {
        if (mods[i].kind == mod.kind) {
            same_kind.push_back(i);
        }
    }
    auto it = find_entry(mods, mod);
    if (it == mods.end()) {
        return false;
    }
    const auto pos = std::find(same_kind.begin(), same_kind.end(), (size_t)(it - mods.begin())) - same_kind.begin();
    const long long target = pos + delta;
    if (target < 0 || target >= (long long)same_kind.size()) {
        return false;
    }
    // Take the mod out and put it back at target; the others keep their relative order (delta ±1 is a swap).
    std::vector<ModEntry> seq;
    for (size_t i : same_kind) {
        seq.push_back(mods[i]);
    }
    if (target < pos) {
        std::rotate(seq.begin() + target, seq.begin() + pos, seq.begin() + pos + 1);
    } else {
        std::rotate(seq.begin() + pos, seq.begin() + pos + 1, seq.begin() + target + 1);
    }
    for (size_t k = 0; k < same_kind.size(); ++k) {
        mods[same_kind[k]] = seq[k];
    }

    if (mod.kind == ModKind::Files) {
        return save(game_dir, mods, true, false);
    }
    // Renumber 1..n; a leading run of order-0 mods (load before the game runs) keeps 0.
    long long next = 1;
    bool leading_zero = true;
    for (size_t i : same_kind) {
        leading_zero = leading_zero && mods[i].order == 0;
        mods[i].order = leading_zero ? 0 : next++;
    }
    return save(game_dir, mods, false, true);
}

bool delete_paths(const std::vector<fs::path>& paths, bool to_recycle_bin)
{
    if (!to_recycle_bin) {
        std::error_code ec;
        for (const auto& p : paths) {
            fs::remove_all(p, ec);
            if (ec) {
                return false;
            }
        }
        return true;
    }
    std::wstring list; // double-null-terminated
    // What is gone already needs no deleting: the shell reports an error for it, and its mod could never be removed.
    for (const auto& p : paths) {
        std::error_code ec;
        if (fs::symlink_status(p, ec).type() != fs::file_type::not_found) {
            list += p.native();
            list += L'\0';
        }
    }
    if (list.empty()) {
        return true;
    }
    list += L'\0';
    SHFILEOPSTRUCTW op {};
    op.wFunc = FO_DELETE;
    op.pFrom = list.c_str();
    // FOF_WANTNUKEWARNING: what does not fit the Recycle Bin is not deleted for good without asking.
    op.fFlags = FOF_ALLOWUNDO | FOF_NOCONFIRMATION | FOF_SILENT | FOF_NOERRORUI | FOF_WANTNUKEWARNING;
    op.hwnd = GetActiveWindow();
    return SHFileOperationW(&op) == 0 && !op.fAnyOperationsAborted;
}

// Drops the given keys (case-insensitive) from a section, if the section exists.
static std::string without_keys(const std::string& text, const Ini& ini, const char* section, const std::vector<std::string>& keys)
{
    auto it = ini.find(section);
    if (it == ini.end()) {
        return text;
    }
    std::vector<std::string> lines;
    for (const auto& [k, v] : it->second) {
        bool drop = std::any_of(keys.begin(), keys.end(), [&](const std::string& key) { return _stricmp(k.c_str(), key.c_str()) == 0; });
        if (!drop) {
            lines.push_back(ini_line(k, v));
        }
    }
    return set_section_lines(text, section, lines);
}

bool set_savefile(const fs::path& game_dir, const std::string& mod_name, const std::string& savefile)
{
    const Ini ini = read_ini(config_file(game_dir));
    std::vector<std::string> lines;
    if (auto it = ini.find("savefile"); it != ini.end()) {
        for (const auto& [k, v] : it->second) {
            if (_stricmp(k.c_str(), mod_name.c_str()) != 0) {
                lines.push_back(ini_key(k) + " = " + v);
            }
        }
    }
    lines.push_back(ini_key(mod_name) + " = " + savefile);
    return write_text(config_file(game_dir), set_section_lines(read_text(config_file(game_dir)), "savefile", lines));
}

std::vector<std::string> part_owners(const Ini& ini, const std::string& entry)
{
    std::vector<std::string> out;
    if (const std::string* v = ini_get(ini, "part_of", entry)) {
        for (size_t from = 0; from < v->size();) {
            const size_t to = std::min(v->find('|', from), v->size());
            if (std::string name = trim(std::string_view(*v).substr(from, to - from)); !name.empty()) {
                out.push_back(std::move(name));
            }
            from = to + 1;
        }
    }
    return out;
}

static std::string owners_line(const std::vector<std::string>& owners)
{
    std::string out;
    for (const auto& o : owners) {
        out += (out.empty() ? "" : "|") + o; // no file name can hold a '|'
    }
    return out;
}

bool set_part_owners(const fs::path& game_dir, const std::string& entry, const std::vector<std::string>& owners)
{
    return set_config_key(game_dir, "part_of", entry, owners.empty() ? std::nullopt : std::optional(owners_line(owners)));
}

std::vector<fs::path> mod_parts(const fs::path& game_dir, const Ini& ini, const ModEntry& mod)
{
    std::vector<fs::path> out;
    const auto parts = ini.find("part_of");
    if (mod.kind != ModKind::Dll || parts == ini.end()) {
        return out;
    }
    for (const auto& [name, _] : parts->second) {
        const auto owners = part_owners(ini, name);
        const std::wstring w = wide(name);
        const fs::path f = game_dir / L"mods" / w;
        std::error_code ec;
        // The config is only text: a line of it must not reach another mod's DLL or folder, or anything outside mods\.
        const bool plain = !w.empty() && w.find_first_of(L"\\/:") == std::wstring::npos && w.find_last_not_of(L". ") == w.size() - 1
            && _wcsicmp(f.extension().c_str(), L".dll") != 0 && !fs::exists(f.native() + L".dll", ec);
        if (plain && fs::exists(f, ec) && std::any_of(owners.begin(), owners.end(), [&](const std::string& o) { return _stricmp(o.c_str(), mod.name.c_str()) == 0; })) {
            out.push_back(f);
        }
    }
    return out;
}

static constexpr const wchar_t* k_config_exts[] = { L".ini", L".toml", L".json", L".cfg" }; // config a mod keeps beside its .dll

bool remove_mod(const fs::path& game_dir, const ModEntry& mod, bool to_recycle_bin)
{
    std::vector<fs::path> paths { mod.path };
    std::error_code ec;
    if (mod.kind == ModKind::Dll) {
        fs::path own_folder = mod.path.parent_path() / mod.path.stem();
        if (fs::is_directory(own_folder, ec)) {
            paths.push_back(own_folder);
        }
        for (const wchar_t* ext : k_config_exts) {
            if (const fs::path f = own_folder.native() + ext; fs::is_regular_file(f, ec)) {
                paths.push_back(f);
            }
        }
    }
    const Ini before = read_ini(config_file(game_dir));
    const auto was = scan_mods(game_dir, before, SessionLog {});
    const std::string line = off_line(was, mod);
    // The other DLL mods that still look for a part of this one.
    const auto left = [&](const std::string& part) {
        auto owners = part_owners(before, part);
        std::erase_if(owners, [&](const std::string& o) {
            return _stricmp(o.c_str(), mod.name.c_str()) == 0
                || std::none_of(was.begin(), was.end(), [&](const ModEntry& m) { return m.kind == ModKind::Dll && _stricmp(m.name.c_str(), o.c_str()) == 0; });
        });
        return owners;
    };
    for (const auto& part : mod_parts(game_dir, before, mod)) {
        if (left(u8(part.filename().native())).empty()) {
            paths.push_back(part);
        }
    }
    if (!delete_paths(paths, to_recycle_bin)) {
        return false;
    }

    const Ini ini = read_ini(config_file(game_dir));
    std::string text = read_text(config_file(game_dir));
    text = without_keys(text, ini, "disabled", { line });
    text = without_keys(text, ini, "disabled_coop", { line });
    if (mod.kind == ModKind::Dll) {
        for (const char* section : { "loadorder", "required", "load_after", "load_before" }) {
            text = without_keys(text, ini, section, { mod.name, mod.name + ".dll" });
        }
        if (const auto parts = ini.find("part_of"); parts != ini.end()) {
            std::vector<std::string> lines;
            for (const auto& [part, _] : parts->second) {
                if (const auto owners = left(part); !owners.empty()) {
                    lines.push_back(ini_key(part) + " = " + owners_line(owners));
                }
            }
            text = set_section_lines(text, "part_of", lines);
        }
    } else {
        text = without_keys(text, ini, "files", { mod.name });
        text = without_keys(text, ini, "savefile", { mod.name });
    }
    return write_text(config_file(game_dir), text);
}

// Why name cannot be a mod's new name, "" when it can: Windows file name rules, then what the config can hold.
static std::string mod_name_error(const std::string& name)
{
    if (name.find_first_not_of(' ') == std::string::npos) {
        return tx("Ad boş olamaz.", "The name cannot be empty.");
    }
    if (std::any_of(name.begin(), name.end(), [](char c) { return (unsigned char)c < 32 || strchr("<>:\"/\\|?*", c); })) {
        return tx("Adda şu karakterler kullanılamaz: < > : \" / \\ | ? *", "The name cannot contain these characters: < > : \" / \\ | ? *");
    }
    if (name.front() == ' ' || name.back() == ' ' || name.back() == '.') {
        return tx("Ad boşlukla başlayamaz; boşluk veya noktayla bitemez.", "The name cannot start with a space, or end with a space or a dot.");
    }
    std::string base = name.substr(0, name.find('.')); // "NUL.txt" is reserved too
    base.erase(base.find_last_not_of(' ') + 1);
    const bool port = base.size() == 4 && (_strnicmp(base.c_str(), "COM", 3) == 0 || _strnicmp(base.c_str(), "LPT", 3) == 0)
        && base[3] >= '1' && base[3] <= '9';
    if (port || _stricmp(base.c_str(), "CON") == 0 || _stricmp(base.c_str(), "PRN") == 0 || _stricmp(base.c_str(), "AUX") == 0
        || _stricmp(base.c_str(), "NUL") == 0) {
        return tx("Bu ad Windows'a ayrılmış, başka bir ad seç.", "Windows reserves this name, choose another one.");
    }
    // In the config '=' splits key and value; a line starting with these is a comment or a section.
    if (name.find('=') != std::string::npos || name[0] == ';' || name[0] == '#' || name[0] == '[') {
        return tx("Adda \"=\" kullanılamaz; ad \";\", \"#\" veya \"[\" ile başlayamaz.", "The name cannot contain \"=\", or start with \";\", \"#\" or \"[\".");
    }
    return {};
}

static bool same_file_name(const std::wstring& a, const std::wstring& b)
{
    return CompareStringOrdinal(a.c_str(), -1, b.c_str(), -1, TRUE) == CSTR_EQUAL;
}

std::string rename_mod(const fs::path& game_dir, const ModEntry& mod, const std::string& new_name, const fs::path& previews_dir)
{
    const Ini ini = read_ini(config_file(game_dir));
    auto mods = scan_mods(game_dir, ini, SessionLog {});
    auto it = find_entry(mods, mod);
    if (it == mods.end()) {
        return tx("Mod bulunamadı.", "Mod not found.");
    }
    const std::string old_name = it->name;
    if (new_name == old_name) {
        return {};
    }
    if (std::string error = mod_name_error(new_name); !error.empty()) {
        return error;
    }
    const std::wstring old_w = wide(old_name), new_w = wide(new_name);
    const bool case_only = same_file_name(old_w, new_w);
    const bool dll = mod.kind == ModKind::Dll;
    const fs::path mods_dir = game_dir / L"mods";
    std::error_code ec;

    // [disabled] is keyed by name alone, so no two mods may share one, whatever their kind.
    const bool taken = std::any_of(mods.begin(), mods.end(), [&](const ModEntry& m) { return &m != &*it && same_file_name(wide(m.name), new_w); });
    // mods\<name>.dll and mods\<name> belong together: both must be free.
    if (!case_only && (taken || fs::exists(mods_dir / (new_w + L".dll"), ec) || fs::exists(mods_dir / new_w, ec))) {
        return tx("Bu adda bir mod veya klasör zaten var.", "A mod or folder with this name already exists.");
    }

    std::vector<std::pair<fs::path, fs::path>> moves; // from -> to
    fs::path new_path = it->path;
    if (dll) {
        new_path = mods_dir / (new_w + L".dll");
        moves.push_back({ it->path, new_path });
        if (fs::is_directory(mods_dir / old_w, ec)) {
            moves.push_back({ mods_dir / old_w, mods_dir / new_w });
        }
        for (const wchar_t* ext : k_config_exts) {
            if (fs::is_regular_file(mods_dir / (old_w + ext), ec)) {
                if (!case_only && fs::exists(mods_dir / (new_w + ext), ec)) {
                    return tx("Bu adda bir ayar dosyası zaten var: ", "A settings file with this name already exists: ") + u8(new_w + ext);
                }
                moves.push_back({ mods_dir / (old_w + ext), mods_dir / (new_w + ext) });
            }
        }
    } else if (same_file_name(it->path.parent_path().native(), mods_dir.native()) && fs::is_directory(it->path, ec)) {
        new_path = mods_dir / new_w;
        moves.push_back({ it->path, new_path });
    } // else: a [files] entry pointing somewhere else. Only its name changes; the folder stays where it is.

    // The config: entries under the old name move to the new one, leftovers under the new name go.
    const std::string original = read_text(config_file(game_dir));
    std::string text = original;
    const bool twin = std::any_of(mods.begin(), mods.end(), [&](const ModEntry& m) { return &m != &*it && _stricmp(m.name.c_str(), old_name.c_str()) == 0; });
    const std::string off_suffix = dll ? ".dll" : "/";
    // All spellings of a key in one pass: each pass rewrites the whole section from what was read.
    auto rekey = [&](const char* section, const std::vector<std::string>& suffixes, bool keep_old) {
        auto s = ini.find(section);
        if (s == ini.end()) {
            return;
        }
        std::vector<std::string> lines;
        bool changed = false;
        for (const auto& [k, v] : s->second) {
            const auto line = [&](const std::string& key) { return ini_line(key, v); };
            const auto matches = [&](const std::string& name) {
                return std::find_if(suffixes.begin(), suffixes.end(), [&](const std::string& x) { return _stricmp(k.c_str(), (name + x).c_str()) == 0; });
            };
            if (auto x = matches(old_name); x != suffixes.end()) {
                const std::string to = new_name + *x;
                if (keep_old && x->empty()) { // "X" also speaks for the other mod named X
                    lines.push_back(line(k));
                }
                const bool path = _stricmp(section, "files") == 0 && new_path != it->path;
                lines.push_back(path ? ini_key(to) + " = " + path_for_config(game_dir, new_path) : line(to));
                changed = true;
            } else if (matches(new_name) != suffixes.end()) {
                changed = true;
            } else {
                lines.push_back(line(k));
            }
        }
        if (changed) {
            text = set_section_lines(text, section, lines);
        }
    };
    rekey("disabled", { "", off_suffix }, twin);
    rekey("disabled_coop", { "", off_suffix }, twin);
    // [load_after] / [load_before]: the old name is renamed on both sides of "Mod = Other, Another".
    auto rules = [&](const char* section) {
        auto s = ini.find(section);
        if (s == ini.end()) {
            return;
        }
        const auto is = [](const std::string& text, const std::string& name) {
            return _stricmp(text.c_str(), name.c_str()) == 0 || _stricmp(text.c_str(), (name + ".dll").c_str()) == 0;
        };
        const auto renamed = [&](const std::string& text) {
            return _stricmp(text.c_str(), old_name.c_str()) == 0 ? new_name : new_name + ".dll";
        };
        std::vector<std::string> lines;
        bool changed = false;
        for (const auto& [k, v] : s->second) {
            std::string key = k, value;
            if (is(k, old_name)) {
                key = renamed(k);
                changed = true;
            } else if (is(k, new_name)) {
                changed = true;
                continue;
            }
            for (size_t from = 0; from <= v.size();) {
                size_t to = v.find(',', from);
                to = to == std::string::npos ? v.size() : to;
                std::string item = v.substr(from, to - from);
                from = to + 1;
                const size_t b = item.find_first_not_of(" \t");
                if (b == std::string::npos) {
                    continue;
                }
                item = item.substr(b, item.find_last_not_of(" \t") - b + 1);
                if (is(item, old_name)) {
                    item = renamed(item);
                    changed = true;
                }
                value += (value.empty() ? "" : ", ") + item;
            }
            lines.push_back(ini_line(key, value));
        }
        if (changed) {
            text = set_section_lines(text, section, lines);
        }
    };
    if (dll) {
        rekey("loadorder", { "", ".dll" }, false);
        rekey("required", { "", ".dll" }, false);
        rules("load_after");
        rules("load_before");
        if (const auto parts = ini.find("part_of"); parts != ini.end()) { // the DLL looks for them by their own names: those stay
            std::vector<std::string> lines;
            for (const auto& [part, _] : parts->second) {
                auto owners = part_owners(ini, part);
                for (auto& o : owners) {
                    o = _stricmp(o.c_str(), old_name.c_str()) == 0 ? new_name : o;
                }
                lines.push_back(ini_key(part) + " = " + owners_line(owners));
            }
            text = set_section_lines(text, "part_of", lines);
        }
    } else {
        rekey("files", { "" }, false);
        rekey("savefile", { "" }, false);
        // The loader knows Convergence's save by this folder name (mod_save_name): say it in the config instead.
        if (_stricmp(old_name.c_str(), "ConvergenceER") == 0 && !case_only && !ini_get(ini, "savefile", old_name)) {
            std::vector<std::string> lines;
            if (auto s = ini.find("savefile"); s != ini.end()) {
                for (const auto& [k, v] : s->second) {
                    lines.push_back(ini_key(k) + " = " + v);
                }
            }
            lines.push_back(new_name + " = ER0000.cnv");
            text = set_section_lines(text, "savefile", lines);
        }
        // Without a [files] list priority is alphabetical: if the new name would sort elsewhere, write the current order.
        if (!has_section(ini, "files")) {
            std::vector<fs::path> order;
            for (const auto& m : mods) {
                if (m.kind == ModKind::Files) {
                    order.push_back(&m == &*it ? new_path : m.path);
                }
            }
            if (!std::is_sorted(order.begin(), order.end())) {
                std::vector<std::string> lines;
                for (const auto& m : mods) {
                    if (m.kind == ModKind::Files) {
                        const bool self = &m == &*it;
                        lines.push_back(ini_key(self ? new_name : m.name) + " = " + path_for_config(game_dir, self ? new_path : m.path));
                    }
                }
                text = set_section_lines(text, "files", lines);
            }
        }
    }

    size_t done = 0;
    auto undo = [&] {
        while (done > 0) {
            --done;
            MoveFileW(moves[done].second.c_str(), moves[done].first.c_str());
        }
    };
    for (; done < moves.size(); ++done) {
        if (!MoveFileW(moves[done].first.c_str(), moves[done].second.c_str())) {
            undo();
            return tx("Ad değiştirilemedi. Modun dosyaları başka bir programda açık olabilir.", "Could not rename. The mod's files may be open in another program.");
        }
    }
    if (text != original && !write_text(config_file(game_dir), text)) {
        undo();
        return tx("Ayar dosyası yazılamadı, ad değiştirilmedi.", "Could not write the settings file, so the name was not changed.");
    }
    if (!previews_dir.empty()) { // only a picture: a failure does not undo the rename
        MoveFileExW(preview_path(previews_dir, old_name).c_str(), preview_path(previews_dir, new_name).c_str(), MOVEFILE_REPLACE_EXISTING);
    }
    return {};
}

} // namespace mgr
