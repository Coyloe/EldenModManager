#include "manager/lang.h"
#include "manager/core/manager_core.h"

namespace mgr {

static bool is_disabled_name(const fs::path& p)
{
    return _wcsicmp(p.extension().c_str(), L".disabled") == 0;
}

Conflicts find_conflicts(const std::vector<ModEntry>& mods)
{
    Conflicts all;
    for (const auto& m : mods) { // scan_mods lists file mods in priority order, so the first holder wins
        if (m.kind != ModKind::Files || !m.enabled) {
            continue;
        }
        std::error_code ec;
        for (fs::recursive_directory_iterator it(m.path, fs::directory_options::skip_permission_denied, ec), end; !ec && it != end; it.increment(ec)) {
            if (it->is_regular_file(ec) && !is_disabled_name(it->path())) {
                all[normalize_rel(it->path().lexically_relative(m.path).native())].push_back(m.name);
            }
        }
    }
    std::erase_if(all, [](const auto& kv) { return kv.second.size() < 2; });
    return all;
}

std::string set_file_enabled(const ModEntry& mod, const fs::path& rel, bool enabled)
{
    if (mod.kind != ModKind::Files) {
        return tx("Yalnızca dosya modlarında tek dosya kapatılabilir.", "Single files can only be turned off in file mods.");
    }
    const fs::path norm = rel.lexically_normal();
    if (norm.empty() || norm.is_absolute() || norm.has_root_name() || norm.has_root_directory() || *norm.begin() == L"..") {
        return tx("Dosya bu modun klasöründe değil.", "The file is not in this mod's folder.");
    }
    const fs::path on = mod.path / norm;
    const fs::path off = fs::path(on.native() + L".disabled");
    // No MOVEFILE_REPLACE_EXISTING: an existing target makes the single rename fail and nothing changes.
    if (!MoveFileExW((enabled ? off : on).c_str(), (enabled ? on : off).c_str(), MOVEFILE_WRITE_THROUGH)) {
        const DWORD e = GetLastError();
        return e == ERROR_ALREADY_EXISTS || e == ERROR_FILE_EXISTS ? tx("Aynı adda bir dosya zaten var; hiçbir şey değişmedi.", "A file with the same name already exists; nothing changed.")
             : e == ERROR_SHARING_VIOLATION || e == ERROR_ACCESS_DENIED ? tx("Dosya şu an kullanımda (oyun açık olabilir); hiçbir şey değişmedi.", "The file is in use (the game may be running); nothing changed.")
                                                                        : tx("Dosya yeniden adlandırılamadı (hata ", "Could not rename the file (error ") + std::to_string(e) + ").";
    }
    return "";
}

std::vector<fs::path> disabled_files(const ModEntry& mod)
{
    std::vector<fs::path> out;
    if (mod.kind != ModKind::Files) {
        return out;
    }
    std::error_code ec;
    for (fs::recursive_directory_iterator it(mod.path, fs::directory_options::skip_permission_denied, ec), end; !ec && it != end; it.increment(ec)) {
        if (it->is_regular_file(ec) && is_disabled_name(it->path())) {
            out.push_back(it->path().lexically_relative(mod.path).replace_extension());
        }
    }
    return out;
}

// Prefix -> slot, in head-to-feet order (part_slots keeps this order).
struct Slot {
    const wchar_t* prefix;
    const char *tr, *en;
};
static const Slot kSlots[] = { { L"hd", "Kafa", "Head" }, { L"hr", "Saç", "Hair" }, { L"fc", "Yüz", "Face" },
    { L"fg", "Yüz aksesuarı", "Face accessory" }, { L"bd", "Göğüs", "Chest" }, { L"am", "Kollar", "Arms" }, { L"lg", "Bacaklar", "Legs" }, { L"wp", "Silah", "Weapon" } };

static int slot_index(const std::wstring& name) // name is lower case: "bd_f_1251.partsbnd.dcx"
{
    if (name.size() < 7 || name[2] != L'_' || name[4] != L'_' || !name.ends_with(L".partsbnd.dcx")) {
        return -1;
    }
    for (int i = 0; i < (int)std::size(kSlots); ++i) {
        if (name.compare(0, 2, kSlots[i].prefix) == 0) {
            return i;
        }
    }
    return -1;
}

// Model file stem -> in-game name. The table lists male models; female files use the same model number.
static const char* part_name(std::string stem) // "bd_f_1251"
{
    if (stem.size() < 4) {
        return nullptr;
    }
    static const std::pair<const char*, const char*> names[] = {
#include "part_names.inc"
    };
    for (const char body : { stem[3], 'm' }) {
        stem[3] = body;
        for (const auto& [id, name] : names) { // ~1000 rows, called once per skin file on rescan
            if (stem == id) {
                return name;
            }
        }
    }
    return nullptr;
}

std::string equipment_name(const fs::path& file)
{
    std::wstring name = file.filename().native();
    for (auto& ch : name) {
        ch = (wchar_t)towlower(ch);
    }
    if (slot_index(name) < 0) {
        return "";
    }
    std::wstring stem = name.substr(0, name.find(L'.'));
    if (stem.ends_with(L"_l")) { // low-detail copy of the same piece
        stem.resize(stem.size() - 2);
    }
    if (const char* known = part_name(u8(stem))) {
        return known;
    }
    const bool bare = !name.starts_with(L"wp_") && _wtoi(name.c_str() + 5) == 0; // *_0000: the bare body under armour
    return bare ? tx("Çıplak vücut", "Bare body") : "";
}

std::string describe_part(const fs::path& file)
{
    std::wstring name = file.filename().native();
    for (auto& ch : name) {
        ch = (wchar_t)towlower(ch);
    }
    const int i = slot_index(name);
    if (i < 0) {
        return "";
    }
    std::string label = tx(kSlots[i].tr, kSlots[i].en);
    if (!name.starts_with(L"wp_")) { // wp_a_0716: the letter is the weapon class (a = axe), not a body type
        label += std::string("  ·  ") + (name[3] == L'm' ? tx("Erkek", "Male") : name[3] == L'f' ? tx("Kadın", "Female") : tx("Hepsi", "Both"));
    }
    const std::string known = equipment_name(file);
    return known.empty() ? label : label + "  ·  " + known;
}

std::string part_slots(const ModEntry& mod)
{
    bool used[std::size(kSlots)] = {};
    std::error_code ec;
    for (fs::directory_iterator it(mod.path / L"parts", ec), end; !ec && it != end; it.increment(ec)) {
        std::wstring name = it->path().filename().native();
        for (auto& ch : name) {
            ch = (wchar_t)towlower(ch);
        }
        if (const int i = slot_index(name); i >= 0) { // ".disabled" files fail the suffix check: off in game
            used[i] = true;
        }
    }
    std::string out;
    for (size_t i = 0; i < std::size(kSlots); ++i) {
        if (used[i]) {
            out += (out.empty() ? "" : ", ") + std::string(tx(kSlots[i].tr, kSlots[i].en));
        }
    }
    return out;
}

} // namespace mgr
