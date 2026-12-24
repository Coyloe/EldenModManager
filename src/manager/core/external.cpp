#include "manager/lang.h"
#include "manager/core/manager_core.h"

#include <algorithm>
#include <fstream>

// "Other mods": what sits in the game folder next to eldenring.exe that this manager did not install.
// Recognition is by VERSIONINFO ProductName plus known companion file names; see spec/SPEC-delta-v2.md.

namespace mgr {

namespace {

const wchar_t* const k_game_names[] = { L"eldenring.exe", L"start_protected_game.exe", L"amd_ags_x64.dll", L"bink2w64.dll",
    L"eossdk-win64-shipping.dll", L"oo2core_6_win64.dll", L"steam_api64.dll", L"regulation.bin",
    L"easyanticheat", L"mods", L"movie", L"movie_dlc", L"sd" };

const std::wstring k_disabled = L".disabled";

std::wstring lower(std::wstring_view s)
{
    std::wstring r(s);
    for (auto& c : r) {
        c = (wchar_t)towlower(c);
    }
    return r;
}

// Lowercased file name without a trailing ".disabled".
std::wstring base_name(const fs::path& p, bool* disabled = nullptr)
{
    std::wstring n = lower(p.filename().native());
    const bool off = n.size() > k_disabled.size() && n.ends_with(k_disabled);
    if (off) {
        n.resize(n.size() - k_disabled.size());
    }
    if (disabled) {
        *disabled = off;
    }
    return n;
}

// The file name as shown: original case, no ".disabled".
std::string display_name(const fs::path& p)
{
    std::wstring n = p.filename().native();
    if (lower(n).ends_with(k_disabled)) {
        n.resize(n.size() - k_disabled.size());
    }
    return u8(n);
}

bool contains(const std::wstring& haystack, const wchar_t* needle)
{
    return haystack.find(needle) != std::wstring::npos;
}

struct Entry {
    fs::path path;
    std::wstring base;
    bool disabled;
    bool dir;
    bool claimed;
};

struct Scan {
    std::vector<Entry> all;

    Entry* find(std::wstring_view base)
    {
        for (auto& e : all) {
            if (!e.claimed && e.base == base) {
                return &e;
            }
        }
        return nullptr;
    }
    void claim(ExternalMod& m, std::wstring_view base)
    {
        if (Entry* e = find(base)) {
            e->claimed = true;
            m.files.push_back(e->path);
        }
    }
    void claim_prefix(ExternalMod& m, std::wstring_view prefix)
    {
        for (auto& e : all) {
            if (!e.claimed && e.base.starts_with(prefix)) {
                e.claimed = true;
                m.files.push_back(e.path);
            }
        }
    }
};

std::string version_of(const fs::path& p)
{
    auto v = read_file_version(p);
    return v && v->version ? version_string(v->version) : "";
}

bool is_off(const ExternalMod& m)
{
    bool off = false;
    if (!m.files.empty()) {
        base_name(m.files[0], &off);
    }
    return off;
}

void add_toggler(Scan& s, std::vector<ExternalMod>& out)
{
    if (!s.find(L"anti_cheat_toggler_config.ini")) {
        return;
    }
    ExternalMod m { "Anti-cheat Toggler", ExternalKind::Tool };
    m.redundant = true;
    s.claim(m, L"toggle_anti_cheat.exe");
    if (Entry* w = s.find(L"winhttp.dll"); w && !read_file_version(w->path)) { // its unversioned hook DLL
        s.claim(m, L"winhttp.dll");
    }
    s.claim_prefix(m, L"anti_cheat_toggler_");
    for (const auto& f : m.files) {
        if (base_name(f) == L"anti_cheat_toggler_config.ini") {
            const Ini ini = read_ini(f);
            if (const auto* v = ini_get(ini, "anti_cheat_toggler", "auto_toggle_mods"); v && *v == "1") {
                m.warnings.push_back(tx("Anti-cheat Toggler, EAC'yi açarken modları kendisi kapatacak şekilde ayarlı ve bunu yaparken "
                                     "bizim loader'ı da kapatıyor; sonra modlar yüklenmeyebilir. Ne yapmalısın: EAC'yi bu "
                                     "yöneticinin Anti-cheat anahtarıyla aç/kapat, Toggler'ı kullanma. Loader kartı kırmızıya "
                                     "dönerse oradan yeniden kur.", "Anti-cheat Toggler is set to turn mods off by itself when it turns EAC on, and that also turns off our loader; mods may then not load. What to do: turn EAC on and off with this manager's Anti-cheat switch and do not use the Toggler. If the Loader card turns red, install it again from there."));
            }
        }
    }
    m.enabled = !is_off(m);
    out.push_back(std::move(m));
}

// start_game_in_offline_mode.exe + its eac_bypass_enabled.json: starts the game without EAC.
void add_eac_disabler(Scan& s, std::vector<ExternalMod>& out)
{
    if (!s.find(L"start_game_in_offline_mode.exe")) {
        return;
    }
    ExternalMod m { "EAC Disabler", ExternalKind::Tool };
    m.redundant = true;
    s.claim(m, L"start_game_in_offline_mode.exe");
    s.claim(m, L"eac_bypass_enabled.json");
    m.enabled = !is_off(m);
    out.push_back(std::move(m));
}

void add_seamless(Scan& s, std::vector<ExternalMod>& out)
{
    if (!s.find(L"seamlesscoop") && !s.find(L"ersc_launcher.exe")) {
        return;
    }
    ExternalMod m { "Seamless Co-op", ExternalKind::Tool };
    s.claim(m, L"seamlesscoop");
    s.claim(m, L"ersc_launcher.exe");
    s.claim_prefix(m, L"ersc_");
    if (!m.files.empty()) {
        m.version = version_of(m.files[0] / L"ersc.dll");
    }
    m.enabled = !is_off(m);
    out.push_back(std::move(m));
}

void add_dll(Scan& s, Entry& e, std::vector<ExternalMod>& out)
{
    e.claimed = true;
    auto v = read_file_version(e.path);
    const std::wstring product = v ? v->product : L"";
    const std::wstring prod = lower(product);

    ExternalMod m;
    m.files.push_back(e.path);
    m.enabled = !e.disabled;
    m.version = v && v->version ? version_string(v->version) : "";
    m.detail = u8(product);
    if (contains(prod, L"optiscaler")) {
        m.name = "OptiScaler";
        m.kind = ExternalKind::Tool;
        s.claim(m, L"optiscaler.ini");
        s.claim(m, L"optiscaler.log");
    } else if (contains(prod, L"reshade")) {
        m.name = "ReShade";
        m.kind = ExternalKind::Tool;
        s.claim(m, L"reshade.ini");
        s.claim(m, L"reshade.log");
        s.claim(m, L"reshadepreset.ini");
        s.claim(m, L"reshade-shaders");
    } else if (contains(prod, L"fakenvapi")) {
        m.name = "fakenvapi";
        m.kind = ExternalKind::Tool;
        s.claim(m, L"fakenvapi.ini");
        s.claim(m, L"fakenvapi.log");
    } else if (contains(prod, L"xess") || contains(prod, L"xell") || contains(prod, L"fidelityfx")
               || e.base.starts_with(L"dlssg_") || e.base.starts_with(L"libxe")) {
        m.name = display_name(e.path); // several libraries share a product name
        m.kind = ExternalKind::Library;
    } else {
        m.name = product.empty() ? display_name(e.path) : u8(product);
        m.kind = ExternalKind::UnknownDll;
        m.detail = display_name(e.path);
    }
    out.push_back(std::move(m));
}

std::string toml_field(const std::string& line, const std::string& key)
{
    for (size_t at = line.find(key); at != std::string::npos; at = line.find(key, at + 1)) {
        size_t i = line.find_first_not_of(" \t", at + key.size());
        if (i == std::string::npos || line[i] != '=' || (at && isalnum((unsigned char)line[at - 1]))) {
            continue;
        }
        i = line.find_first_not_of(" \t", i + 1);
        if (i == std::string::npos) {
            return "";
        }
        if (line[i] == '"' || line[i] == '\'') {
            const size_t end = line.find(line[i], i + 1);
            return line.substr(i + 1, end == std::string::npos ? std::string::npos : end - i - 1);
        }
        return line.substr(i, line.find_first_of(",} \t", i) - i);
    }
    return "";
}

// shortcut: reads only one-line "{ enabled = .., name = .., path = .. }" entries under [extension.mod_loader];
// enough for ME2 and TMM output, switch to a real TOML parser if multi-line tables show up.
void add_modengine2(const fs::path& game_dir, const fs::path& toml, std::vector<ExternalMod>& out)
{
    std::ifstream in(toml);
    bool in_loader = false;
    for (std::string line; std::getline(in, line);) {
        const size_t b = line.find_first_not_of(" \t");
        if (b != std::string::npos && line[b] == '[' && line.find('{') == std::string::npos) {
            in_loader = line.find("[extension.mod_loader]") != std::string::npos;
            continue;
        }
        if (!in_loader || line.find('{') == std::string::npos) {
            continue;
        }
        const std::string name = toml_field(line, "name"), path = toml_field(line, "path");
        if (name.empty()) {
            continue;
        }
        ExternalMod m { name, ExternalKind::ModEngine2 };
        m.enabled = toml_field(line, "enabled") != "false";
        m.detail = path + "  (" + u8(toml.lexically_relative(game_dir).native()) + ")";
        std::error_code ec;
        if (!fs::exists(toml.parent_path() / wide(path), ec)) {
            m.warnings.push_back(tx("ModEngine2 bu modu \"", "ModEngine2 looks for this mod in \"") + path + tx("\" klasöründe arıyor ama klasör yok, bu yüzden mod yüklenmiyor. "
                                 "Ne yapmalısın: klasörü taşıdıysan ya da sildiysen ModEngine2'nin ayar dosyasındaki "
                                 "(config_eldenring.toml) yolu düzelt ya da o satırı sil.", "\", but that folder does not exist, so the mod does not load. What to do: if you moved or deleted the folder, fix the path in ModEngine2's settings file (config_eldenring.toml) or delete that line."));
        }
        out.push_back(std::move(m));
    }
}

} // namespace

bool is_game_file(const fs::path& game_dir, const fs::path& p)
{
    if (lower(p.parent_path().lexically_normal().native()) != lower(game_dir.lexically_normal().native())) {
        return true; // only direct children of the game folder are ever touched
    }
    const std::wstring base = base_name(p);
    const std::wstring ext = lower(fs::path(base).extension().native());
    if (ext == L".bdt" || ext == L".bhd") {
        return true;
    }
    return std::any_of(std::begin(k_game_names), std::end(k_game_names), [&](const wchar_t* n) { return base == n; });
}

static bool touchable(const fs::path& game_dir, const ExternalMod& m)
{
    return m.kind != ExternalKind::ModEngine2 && !m.files.empty()
        && std::none_of(m.files.begin(), m.files.end(), [&](const fs::path& f) { return is_game_file(game_dir, f); });
}

bool set_external_enabled(const fs::path& game_dir, const ExternalMod& m, bool enabled)
{
    if (m.kind == ExternalKind::Executable || !touchable(game_dir, m)) {
        return false;
    }
    std::vector<std::pair<fs::path, fs::path>> done;
    for (const auto& f : m.files) {
        bool off = false;
        base_name(f, &off);
        if (off != enabled) {
            continue; // already in the wanted state
        }
        fs::path to = f;
        if (enabled) {
            to.replace_filename(f.filename().native().substr(0, f.filename().native().size() - k_disabled.size()));
        } else {
            to += k_disabled;
        }
        if (!MoveFileExW(f.c_str(), to.c_str(), 0)) { // no overwrite: a file of that name is someone else's
            for (auto it = done.rbegin(); it != done.rend(); ++it) {
                MoveFileExW(it->second.c_str(), it->first.c_str(), 0);
            }
            return false;
        }
        done.push_back({ f, to });
    }
    return true;
}

bool remove_external(const fs::path& game_dir, const ExternalMod& m, bool to_recycle_bin)
{
    return touchable(game_dir, m) && delete_paths(m.files, to_recycle_bin);
}

std::vector<ExternalMod> scan_external(const fs::path& game_dir)
{
    Scan s;
    std::error_code ec;
    for (fs::directory_iterator it(game_dir, ec), end; !ec && it != end; it.increment(ec)) {
        bool off = false;
        std::wstring base = base_name(it->path(), &off);
        bool skip = is_game_file(game_dir, it->path());
        if (base == L"dinput8.dll") { // ours is shown as "Loader", not as another mod
            auto v = read_file_version(it->path());
            skip = skip || (v && v->product == L"Elden Mod Loader");
        }
        s.all.push_back({ it->path(), std::move(base), off, it->is_directory(ec), skip });
    }
    std::sort(s.all.begin(), s.all.end(), [](const Entry& a, const Entry& b) { return a.base < b.base; });

    std::vector<ExternalMod> out;
    add_toggler(s, out);
    add_eac_disabler(s, out);
    add_seamless(s, out);
    for (auto& e : s.all) {
        const std::wstring ext = fs::path(e.base).extension().native();
        if (!e.claimed && !e.dir && (ext == L".dll" || ext == L".asi")) {
            add_dll(s, e, out);
        }
    }
    for (auto& e : s.all) {
        if (!e.claimed && !e.dir && fs::path(e.base).extension() == L".exe") {
            e.claimed = true;
            ExternalMod m { display_name(e.path), ExternalKind::Executable, { e.path }, !e.disabled, version_of(e.path) };
            out.push_back(std::move(m));
        }
    }
    for (const fs::path& toml : { game_dir / L"config_eldenring.toml", game_dir / L".tmm_virtual_vfs" / L"config_eldenring.toml" }) {
        add_modengine2(game_dir, toml, out);
    }

    const bool opti_off = std::any_of(out.begin(), out.end(), [](const ExternalMod& m) { return m.name == "OptiScaler" && !m.enabled; });
    for (auto& m : out) {
        if (!m.enabled) { // a switched-off mod cannot cause the trouble its warnings describe
            m.warnings.clear();
            continue;
        }
        if (opti_off && m.kind == ExternalKind::Library) {
            m.warnings.push_back(tx("OptiScaler kapalı olduğu için bu kütüphane büyük olasılıkla hiçbir işe yaramıyor; oyun onu "
                                 "kendiliğinden yüklemez. Ne yapmalısın: bir şey yapman gerekmiyor. OptiScaler'ı "
                                 "kullanmayacaksan bu dosyayı kaldırabilirsin.", "OptiScaler is off, so this library most likely does nothing; the game does not load it by itself. What to do: nothing is required. If you will not use OptiScaler you can remove this file."));
        }
    }
    std::stable_sort(out.begin(), out.end(), [](const ExternalMod& a, const ExternalMod& b) {
        return a.kind != b.kind ? a.kind < b.kind : _stricmp(a.name.c_str(), b.name.c_str()) < 0;
    });
    return out;
}

} // namespace mgr
