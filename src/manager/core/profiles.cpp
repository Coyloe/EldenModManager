#include "lang.h"
#include "manager/core/profiles.h"

#include <algorithm>
#include <fstream>

// profiles.ini and the export file share one format, tab separated like library.ini. The first line is the header
// and the last is "end", so an unrelated or cut-off file is refused as a whole:
//   profile <name>  |  mod <dll/files> <0/1> <name> (of the profile above)
//   folder <name>  |  favorite <mod key>  |  member <mod key> <folder>      (export file only)

namespace mgr {

namespace {

constexpr const char* k_header = "EldenModManager profiles 1";
constexpr uintmax_t k_max_file = 4 * 1024 * 1024; // far beyond any real list: someone picked the wrong file

std::string lower(const std::string& s)
{
    std::wstring w = wide(s);
    CharLowerBuffW(w.data(), (DWORD)w.size()); // Turkish letters too
    return u8(w);
}

// The same keys as library.cpp: "X.dll" and a file mod "X" stay apart.
std::string mod_key(ModKind kind, const std::string& name)
{
    return (kind == ModKind::Dll ? "dll:" : "files:") + lower(name);
}

std::string label(ModKind kind, const std::string& name)
{
    return kind == ModKind::Dll ? name + ".dll" : name;
}

std::string trimmed(const std::string& s)
{
    const auto b = s.find_first_not_of(' ');
    return b == std::string::npos ? std::string() : s.substr(b, s.find_last_not_of(' ') - b + 1);
}

bool has_control_chars(const std::string& s)
{
    return std::any_of(s.begin(), s.end(), [](char c) { return (unsigned char)c < 32; });
}

size_t find_profile(const Profiles& profiles, const std::string& name)
{
    const std::string n = lower(name);
    for (size_t i = 0; i < profiles.size(); ++i) {
        if (lower(profiles[i].name) == n) {
            return i;
        }
    }
    return profiles.size();
}

// Why name cannot be a profile's name, "" when it can. skip: the profile being renamed.
std::string name_error(const Profiles& profiles, const std::string& name, size_t skip)
{
    if (name.empty()) {
        return tx("Profil adı boş olamaz.", "The profile name cannot be empty.");
    }
    if (has_control_chars(name)) {
        return tx("Profil adında geçersiz karakter var.", "The profile name has an invalid character.");
    }
    const size_t i = find_profile(profiles, name);
    return i != profiles.size() && i != skip ? tx("Bu adda bir profil zaten var.", "A profile with this name already exists.") : "";
}

struct Contents {
    Profiles profiles;
    Library library;
};

bool is_key(const std::string& key)
{
    return (key.starts_with("dll:") && key.size() > 4) || (key.starts_with("files:") && key.size() > 6);
}

// One record into c; false = the file is not one of ours.
bool parse_record(Contents& c, const std::string& line)
{
    const size_t a = line.find('\t');
    if (a == std::string::npos) {
        return false;
    }
    const std::string type = line.substr(0, a), rest = line.substr(a + 1);
    if (type == "profile") {
        if (!name_error(c.profiles, trimmed(rest), c.profiles.size()).empty()) {
            return false;
        }
        c.profiles.push_back({ trimmed(rest), {} });
        return true;
    }
    if (type == "mod") {
        const bool dll = rest.starts_with("dll\t");
        const size_t at = dll ? 4 : 6; // past the kind
        if (c.profiles.empty() || (!dll && !rest.starts_with("files\t")) || rest.size() < at + 3
            || (rest[at] != '0' && rest[at] != '1') || rest[at + 1] != '\t') {
            return false;
        }
        const std::string name = rest.substr(at + 2);
        if (has_control_chars(name)) {
            return false;
        }
        c.profiles.back().mods.push_back({ dll ? ModKind::Dll : ModKind::Files, name, rest[at] == '1' });
        return true;
    }
    if (type == "folder") {
        return !has_control_chars(rest) && create_folder(c.library, rest).empty();
    }
    if (type == "favorite") {
        if (!is_key(rest) || has_control_chars(rest)) {
            return false;
        }
        c.library.favorites.insert(lower(rest));
        return true;
    }
    if (type == "member") {
        const size_t b = rest.find('\t');
        if (b == std::string::npos) {
            return false;
        }
        const std::string key = rest.substr(0, b), folder = rest.substr(b + 1);
        const auto& folders = c.library.folders;
        if (!is_key(key) || std::find(folders.begin(), folders.end(), folder) == folders.end()) {
            return false;
        }
        c.library.members[lower(key)] = folder;
        return true;
    }
    return false;
}

std::optional<Contents> read_contents(const fs::path& file)
{
    std::error_code ec;
    const uintmax_t size = fs::file_size(file, ec);
    if (ec || size > k_max_file) {
        return std::nullopt;
    }
    std::ifstream in(file, std::ios::binary);
    Contents c;
    bool header = false, ended = false;
    for (std::string line; std::getline(in, line);) {
        if (!line.empty() && line.back() == '\r') {
            line.pop_back();
        }
        if (!header) {
            if (line.starts_with("\xEF\xBB\xBF")) { // saved again by Notepad
                line.erase(0, 3);
            }
            if (line != k_header) {
                return std::nullopt;
            }
            header = true;
        } else if (line.empty()) {
            continue;
        } else if (ended) {
            return std::nullopt;
        } else if (line == "end") {
            ended = true;
        } else if (!parse_record(c, line)) {
            return std::nullopt;
        }
    }
    if (!ended) {
        return std::nullopt;
    }
    return c;
}

// Temp file + rename, so the old file survives a failed write.
bool write_file(const fs::path& file, const std::string& text)
{
    fs::path tmp = file;
    tmp += L".tmp";
    {
        std::ofstream out(tmp, std::ios::binary | std::ios::trunc);
        out << text;
        out.close();
        if (!out) {
            return false;
        }
    }
    return MoveFileExW(tmp.c_str(), file.c_str(), MOVEFILE_REPLACE_EXISTING) != 0;
}

std::string profile_text(const Profiles& profiles)
{
    std::string out;
    for (const auto& p : profiles) {
        out += "profile\t" + p.name + '\n';
        for (const auto& m : p.mods) {
            out += std::string("mod\t") + (m.kind == ModKind::Dll ? "dll" : "files") + '\t' + (m.enabled ? '1' : '0') + '\t' + m.name + '\n';
        }
    }
    return out;
}

bool same_mods(const Profile& a, const Profile& b)
{
    return std::equal(a.mods.begin(), a.mods.end(), b.mods.begin(), b.mods.end(), [](const ProfileMod& x, const ProfileMod& y) {
        return x.enabled == y.enabled && mod_key(x.kind, x.name) == mod_key(y.kind, y.name);
    });
}

std::vector<ModEntry> scan(const fs::path& game_dir)
{
    return scan_mods(game_dir, read_ini(game_dir / L"mod_loader_config.ini"), SessionLog {});
}

std::vector<ModEntry> scan_kind(const fs::path& game_dir, ModKind kind)
{
    auto mods = scan(game_dir);
    std::erase_if(mods, [&](const ModEntry& m) { return m.kind != kind; });
    return mods;
}

// Keys of the profile's switched-on mods of one kind that are installed, in the profile's order.
std::vector<std::string> wanted_order(const Profile& profile, const std::vector<ModEntry>& mods, ModKind kind)
{
    std::set<std::string> installed;
    for (const auto& m : mods) {
        installed.insert(mod_key(m.kind, m.name));
    }
    std::vector<std::string> out;
    for (const auto& pm : profile.mods) {
        const std::string key = mod_key(pm.kind, pm.name);
        if (pm.kind == kind && pm.enabled && installed.erase(key)) {
            out.push_back(key);
        }
    }
    return out;
}

// The installed mods of one kind as they are now, with the wanted ones rearranged among their own places.
// The others keep theirs: where a switched-off mod sits changes nothing in the game.
std::pair<std::vector<std::string>, std::vector<std::string>> current_and_desired(const Profile& profile, const std::vector<ModEntry>& mods, ModKind kind)
{
    const auto wanted = wanted_order(profile, mods, kind);
    std::set<std::string> moving(wanted.begin(), wanted.end());
    std::vector<std::string> current;
    for (const auto& m : mods) {
        if (m.kind == kind) {
            current.push_back(mod_key(m.kind, m.name));
        }
    }
    auto desired = current;
    size_t next = 0;
    for (auto& key : desired) {
        if (moving.erase(key)) {
            key = wanted[next++];
        }
    }
    return { current, desired };
}

bool reorder(const fs::path& game_dir, const Profile& profile, ModKind kind)
{
    const auto [current, desired] = current_and_desired(profile, scan(game_dir), kind);
    if (current == desired) {
        return true;
    }
    for (size_t i = 0; i < desired.size(); ++i) {
        const auto mods = scan_kind(game_dir, kind);
        size_t j = i;
        while (j < mods.size() && mod_key(kind, mods[j].name) != desired[i]) {
            ++j;
        }
        if (j < mods.size() && j != i && !move_mod(game_dir, mods[j], (int)i - (int)j)) {
            return false;
        }
    }
    return true;
}

std::string read_bytes(const fs::path& file)
{
    std::ifstream in(file, std::ios::binary);
    return std::string((std::istreambuf_iterator<char>(in)), {});
}

} // namespace

std::optional<Profiles> load_profiles(const fs::path& file)
{
    std::error_code ec;
    if (!fs::exists(file, ec) && !ec) {
        return Profiles {};
    }
    auto c = read_contents(file);
    if (!c) {
        return std::nullopt;
    }
    return std::move(c->profiles);
}

bool save_profiles(const Profiles& profiles, const fs::path& file)
{
    std::error_code ec;
    fs::create_directories(file.parent_path(), ec);
    return write_file(file, std::string(k_header) + '\n' + profile_text(profiles) + "end\n");
}

void update_profile(Profile& profile, const std::vector<ModEntry>& mods)
{
    profile.mods.clear();
    for (const auto& m : mods) {
        profile.mods.push_back({ m.kind, m.name, m.enabled });
    }
}

std::string add_profile(Profiles& profiles, const std::string& name, const std::vector<ModEntry>& mods)
{
    Profile p { trimmed(name), {} };
    std::string error = name_error(profiles, p.name, profiles.size());
    if (error.empty()) {
        update_profile(p, mods);
        profiles.push_back(std::move(p));
    }
    return error;
}

std::string rename_profile(Profiles& profiles, size_t index, const std::string& name)
{
    if (index >= profiles.size()) {
        return tx("Profil bulunamadı.", "Profile not found.");
    }
    const std::string n = trimmed(name);
    std::string error = name_error(profiles, n, index);
    if (error.empty()) {
        profiles[index].name = n;
    }
    return error;
}

ProfilePlan plan_profile(const Profile& profile, const std::vector<ModEntry>& mods)
{
    std::map<std::string, bool> saved;
    for (const auto& pm : profile.mods) {
        saved.emplace(mod_key(pm.kind, pm.name), pm.enabled);
    }
    ProfilePlan plan;
    std::set<std::string> installed;
    for (const auto& m : mods) {
        const std::string key = mod_key(m.kind, m.name);
        installed.insert(key);
        const auto it = saved.find(key);
        if (it == saved.end()) {
            plan.newer.push_back(label(m.kind, m.name));
        }
        const bool want = it != saved.end() && it->second;
        if (m.enabled != want) {
            (want ? plan.turn_on : plan.turn_off).push_back(m);
        }
    }
    for (const auto& pm : profile.mods) {
        if (pm.enabled && !installed.count(mod_key(pm.kind, pm.name))) {
            plan.missing.push_back(label(pm.kind, pm.name));
        }
    }
    for (ModKind kind : { ModKind::Dll, ModKind::Files }) {
        const auto [current, desired] = current_and_desired(profile, mods, kind);
        plan.reorder = plan.reorder || current != desired;
    }
    return plan;
}

bool profile_matches(const Profile& profile, const std::vector<ModEntry>& mods)
{
    const ProfilePlan p = plan_profile(profile, mods);
    return p.turn_on.empty() && p.turn_off.empty() && p.missing.empty() && !p.reorder;
}

std::string apply_profile(const fs::path& game_dir, const Profile& profile, bool coop)
{
    const auto switched = [&] { return coop ? scan_mods(game_dir, coop_ini(read_ini(game_dir / L"mod_loader_config.ini")), SessionLog {}) : scan(game_dir); };
    const auto set = coop ? set_coop_enabled : set_enabled;
    const fs::path config = game_dir / L"mod_loader_config.ini";
    std::error_code ec;
    const bool existed = fs::exists(config, ec);
    // An existing config that cannot be read would be rewritten from nothing.
    if (ec || (existed && !std::ifstream(config, std::ios::binary))) {
        return tx("Mod ayar dosyası okunamadı; hiçbir şey değiştirilmedi.", "Could not read the mod settings file; nothing was changed.");
    }
    const std::string before = existed ? read_bytes(config) : std::string();

    const ProfilePlan plan = plan_profile(profile, switched());
    bool ok = true;
    for (const auto& m : plan.turn_off) {
        ok = ok && set(game_dir, m, false);
    }
    for (const auto& m : plan.turn_on) {
        ok = ok && set(game_dir, m, true);
    }
    ok = ok && reorder(game_dir, profile, ModKind::Dll) && reorder(game_dir, profile, ModKind::Files);
    std::string error;
    if (!ok) {
        error = tx("Profil uygulanamadı (dosya kilitli veya yazma izni yok).", "Could not apply the profile (file locked or no write permission).");
    } else {
        // Trust the result, not the return values: two mods sharing a name share one on / off line, for one.
        const ProfilePlan left = plan_profile(profile, switched());
        if (!left.turn_on.empty() || !left.turn_off.empty() || left.reorder) {
            error = tx("Profil uygulanamadı: bazı modların durumu veya sırası ayarlanamıyor (aynı adlı iki mod olabilir).", "Could not apply the profile: the state or order of some mods cannot be set (two mods may share a name).");
        }
    }
    if (error.empty()) {
        return {};
    }
    // Put the config back as it was.
    bool restored = true;
    if (!existed) {
        fs::remove(config, ec);
        restored = !fs::exists(config, ec);
    } else if (read_bytes(config) != before) {
        restored = write_file(config, before);
    }
    return error + (restored ? tx(" Hiçbir şey değiştirilmedi.", " Nothing was changed.") : tx(" Eski ayarlar geri yüklenemedi; mod listeni kontrol et.", " The old settings could not be restored; check your mod list."));
}

bool export_profiles(const Profiles& profiles, const Library& library, const fs::path& file)
{
    std::string text = std::string(k_header) + '\n' + profile_text(profiles);
    for (const auto& f : library.folders) { // before the members that name them
        text += "folder\t" + f + '\n';
    }
    for (const auto& key : library.favorites) {
        text += "favorite\t" + key + '\n';
    }
    for (const auto& [key, folder] : library.members) {
        text += "member\t" + key + '\t' + folder + '\n';
    }
    return write_file(file, text + "end\n");
}

ImportResult import_profiles(const fs::path& file, Profiles& profiles, Library& library)
{
    const auto in = read_contents(file);
    if (!in) {
        return { tx("Bu dosya okunamadı: bir profil dosyası değil ya da bozuk. Hiçbir şey değiştirilmedi.", "Could not read this file: it is not a profile file or it is damaged. Nothing was changed.") };
    }
    ImportResult result;
    for (const Profile& p : in->profiles) {
        // The first free name among "Ad", "Ad (2)", "Ad (3)"…, unless one of them already holds the same mods.
        std::string name = p.name;
        size_t at = find_profile(profiles, name);
        for (int n = 2; at != profiles.size() && !same_mods(profiles[at], p); ++n) {
            name = p.name + " (" + std::to_string(n) + ")";
            at = find_profile(profiles, name);
        }
        if (at == profiles.size()) {
            profiles.push_back({ name, p.mods });
            ++result.added;
            result.renamed += name != p.name;
        }
    }

    std::map<std::string, std::string> folder_here; // folder in the file -> the folder it is in this library
    for (const auto& f : in->library.folders) {
        const auto it = std::find_if(library.folders.begin(), library.folders.end(), [&](const std::string& mine) { return lower(mine) == lower(f); });
        folder_here[f] = it == library.folders.end() ? f : *it;
        if (it == library.folders.end()) {
            library.folders.push_back(f);
        }
    }
    library.favorites.insert(in->library.favorites.begin(), in->library.favorites.end());
    for (const auto& [key, folder] : in->library.members) {
        library.members.emplace(key, folder_here[folder]); // a mod already in a folder stays there
    }
    return result;
}

void profiles_rename_mod(Profiles& profiles, ModKind kind, const std::string& old_name, const std::string& new_name)
{
    for (auto& p : profiles) {
        for (auto& m : p.mods) {
            if (m.kind == kind && lower(m.name) == lower(old_name)) {
                m.name = new_name;
            }
        }
    }
}

} // namespace mgr
