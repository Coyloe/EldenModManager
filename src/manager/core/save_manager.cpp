// Save backups and restore (spec/SPEC-delta-v3.md §2). A save is only ever replaced through write_save_safely.
#include "manager/lang.h"
#include "manager/core/manager_core.h"
#include "manager/core/save_core.h"

#include <cctype>
#include <algorithm>
#include <fstream>

namespace save {

namespace {

const wchar_t* k_temp_suffix = L".emm-tmp";

std::string two(int v)
{
    return (v < 10 ? "0" : "") + std::to_string(v);
}

// Written through to disk, so a crash right after still leaves a complete file.
bool write_file(const fs::path& p, const std::vector<uint8_t>& bytes)
{
    HANDLE h = CreateFileW(p.c_str(), GENERIC_WRITE, 0, nullptr, CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL, nullptr);
    if (h == INVALID_HANDLE_VALUE) {
        return false;
    }
    DWORD written = 0;
    const bool ok = WriteFile(h, bytes.data(), (DWORD)bytes.size(), &written, nullptr) && written == bytes.size() && FlushFileBuffers(h);
    CloseHandle(h);
    return ok;
}

// Folder-name safe: no path or reserved characters, no line breaks, at most 40 bytes.
std::string clean_label(const std::string& label)
{
    std::string out;
    for (char c : label) {
        if ((unsigned char)c < 0x20 || std::string_view("<>:\"/\\|?*=[]").find(c) != std::string_view::npos) {
            c = '-';
        }
        out += c;
    }
    if (size_t n = 40; out.size() > n) {
        while (n && ((unsigned char)out[n] & 0xC0) == 0x80) { // whole letters only
            --n;
        }
        out.resize(n);
    }
    out.resize(out.find_last_not_of(". ") + 1); // Windows drops these from a folder's name, which is then not found
    return out;
}

std::string characters_of(const std::vector<uint8_t>& bytes)
{
    std::string out;
    for (const Slot& s : parse_slots(bytes)) {
        if (s.active) {
            out += (out.empty() ? "" : ", ") + ::u8(s.name) + " " + std::to_string(s.level);
        }
    }
    return out;
}

} // namespace

std::vector<uint8_t> read_bytes(const fs::path& file)
{
    std::ifstream in(file, std::ios::binary | std::ios::ate);
    std::vector<uint8_t> out(in ? (size_t)in.tellg() : 0);
    in.seekg(0);
    in.read((char*)out.data(), (std::streamsize)out.size());
    return in ? out : std::vector<uint8_t> {};
}

std::vector<SaveFile> find_saves(const fs::path& root)
{
    std::vector<SaveFile> out;
    std::error_code ec;
    for (const auto& dir : fs::directory_iterator(root, ec)) {
        const std::wstring id = dir.path().filename().native();
        if (!dir.is_directory() || id.size() != 17 || !std::all_of(id.begin(), id.end(), iswdigit)) {
            continue;
        }
        // ER0000.sl2, Seamless Coop's .co2 and mods' own saves (.cnv...): ER0000.<3 chars>; .bak copies have a longer name.
        for (const auto& f : fs::directory_iterator(dir.path(), ec)) {
            const fs::path& p = f.path();
            if (f.is_regular_file(ec) && _wcsicmp(p.stem().c_str(), L"ER0000") == 0 && p.extension().native().size() == 4) {
                out.push_back({ id, p, fs::last_write_time(p, ec) });
            }
        }
    }
    std::sort(out.begin(), out.end(), [](const SaveFile& a, const SaveFile& b) { return a.modified > b.modified; });
    return out;
}

std::string backup_save(const fs::path& backups, const SaveFile& save, const std::string& label, bool automatic, Backup* out)
{
    const std::vector<uint8_t> bytes = read_bytes(save.path);
    if (bytes.empty()) {
        return tx("Kayıt dosyası okunamadı.", "Could not read the save file.");
    }
    SYSTEMTIME t;
    GetLocalTime(&t);
    const std::string date = std::to_string(t.wYear) + "-" + two(t.wMonth) + "-" + two(t.wDay);
    const std::string clean = clean_label(label);
    std::string name = date + "_" + two(t.wHour) + "-" + two(t.wMinute) + "-" + two(t.wSecond) + (clean.empty() ? "" : "_" + clean);

    Backup b;
    b.steam_id = save.steam_id;
    b.dir = backups / save.steam_id / ::wide(name);
    for (int n = 2; fs::exists(b.dir); ++n) { // two backups within one second
        b.dir = backups / save.steam_id / ::wide(name + "_" + std::to_string(n));
    }
    b.file = b.dir / save.path.filename();
    b.created = date + " " + two(t.wHour) + ":" + two(t.wMinute) + ":" + two(t.wSecond) + "." + std::to_string(1000 + t.wMilliseconds).substr(1);
    b.label = clean;
    b.automatic = automatic;

    std::error_code ec;
    fs::create_directories(b.dir, ec);
    const std::vector<uint8_t> copy = write_file(b.file, bytes) ? read_bytes(b.file) : std::vector<uint8_t> {};
    if (copy != bytes) {
        fs::remove_all(b.dir, ec);
        return tx("Yedek yazılamadı (disk dolu ya da izin yok).", "Could not write the backup (disk full or no permission).");
    }
    b.intact = validate_save(copy).empty();
    b.characters = b.intact ? characters_of(copy) : "";
    std::ofstream(b.dir / L"info.ini", std::ios::binary) << "[backup]\nsource = " << ::u8(save.path.native()) << "\ncreated = " << b.created
                                                        << "\nlabel = " << b.label << "\nautomatic = " << (automatic ? 1 : 0)
                                                        << "\nintact = " << (b.intact ? 1 : 0) << "\ncharacters = " << b.characters << "\n";
    if (out) {
        *out = b;
    }
    return "";
}

std::vector<Backup> list_backups(const fs::path& backups, const SaveFile& save)
{
    std::vector<Backup> out;
    std::error_code ec;
    for (const auto& dir : fs::directory_iterator(backups / save.steam_id, ec)) {
        const Ini ini = read_ini(dir.path() / L"info.ini");
        Backup b;
        b.dir = dir.path();
        b.file = dir.path() / save.path.filename();
        if (!fs::is_regular_file(b.file, ec) || ini.empty()) {
            continue; // the other file type's backup, or not ours
        }
        auto get = [&](const char* key) { const std::string* v = ini_get(ini, "backup", key); return v ? *v : std::string(); };
        b.steam_id = save.steam_id;
        b.created = get("created");
        b.label = get("label");
        b.automatic = get("automatic") == "1";
        b.intact = get("intact") == "1";
        b.characters = get("characters");
        out.push_back(std::move(b));
    }
    std::sort(out.begin(), out.end(), [](const Backup& a, const Backup& b) { return a.created != b.created ? a.created > b.created : a.dir > b.dir; });
    return out;
}

std::string write_save_safely(const fs::path& target, const std::vector<uint8_t>& bytes)
{
    if (const std::string e = validate_save(bytes); !e.empty()) {
        return tx("Yazılacak kayıt geçersiz, yazılmadı: ", "The save to be written is invalid and was not written: ") + e;
    }
    fs::path temp = target;
    temp += k_temp_suffix;
    if (!write_file(temp, bytes) || read_bytes(temp) != bytes) {
        DeleteFileW(temp.c_str());
        return tx("Geçici dosya yazılamadı (disk dolu ya da izin yok); kayıt değişmedi.", "Could not write the temporary file (disk full or no permission); the save did not change.");
    }
    if (!MoveFileExW(temp.c_str(), target.c_str(), MOVEFILE_REPLACE_EXISTING | MOVEFILE_WRITE_THROUGH)) {
        DeleteFileW(temp.c_str());
        return tx("Kayıt dosyası kullanımda (oyun ya da Steam açık olabilir); kayıt değişmedi.", "The save file is in use (the game or Steam may be open); the save did not change.");
    }
    return "";
}

std::string restore_backup(const fs::path& backups, const Backup& backup, const SaveFile& target)
{
    if (backup.steam_id != target.steam_id) {
        return tx("Bu yedek başka bir Steam hesabına ait; geri yüklenemez.", "This backup belongs to another Steam account; it cannot be restored.");
    }
    const std::vector<uint8_t> bytes = read_bytes(backup.file);
    if (const std::string e = validate_save(bytes); !e.empty()) {
        return tx("Yedek bozuk, geri yüklenmedi: ", "The backup is damaged and was not restored: ") + e;
    }
    if (std::to_wstring(save_steam_id(bytes)) != target.steam_id) {
        return tx("Yedekteki kayıt başka bir Steam hesabına ait; geri yüklenemez.", "The save in this backup belongs to another Steam account; it cannot be restored.");
    }
    std::error_code ec;
    if (fs::exists(target.path, ec)) {
        if (const std::string e = backup_save(backups, target, "geri-yukleme-oncesi", false); !e.empty()) {
            return tx("Mevcut kaydın güvenlik yedeği alınamadı, geri yüklenmedi: ", "Could not make a safety backup of the current save, so nothing was restored: ") + e;
        }
    }
    return write_save_safely(target.path, bytes);
}

std::string copy_save(const fs::path& backups, const SaveFile& from, const std::string& to_ext)
{
    const std::vector<uint8_t> bytes = read_bytes(from.path);
    if (const std::string e = validate_save(bytes); !e.empty()) {
        return tx("Kaynak kayıt bozuk, kopyalanmadı: ", "The source save is damaged and was not copied: ") + e;
    }
    SaveFile target = from;
    target.path = from.path.parent_path() / ::wide("ER0000." + to_ext);
    std::error_code ec;
    if (fs::exists(target.path, ec)) {
        if (fs::equivalent(target.path, from.path, ec)) {
            return tx("Kaynak ve hedef aynı dosya.", "Source and target are the same file.");
        }
        if (const std::string e = backup_save(backups, target, tx("kopya-oncesi", "before-copy"), false); !e.empty()) {
            return tx("Hedef kaydın güvenlik yedeği alınamadı, kopyalanmadı: ", "Could not back up the target save, so nothing was copied: ") + e;
        }
    }
    return write_save_safely(target.path, bytes);
}

bool delete_backup(const Backup& backup, bool to_recycle_bin)
{
    return mgr::delete_paths({ backup.dir }, to_recycle_bin);
}

void prune_auto_backups(const fs::path& backups, const SaveFile& save, size_t keep, bool to_recycle_bin)
{
    size_t autos = 0;
    for (const Backup& b : list_backups(backups, save)) {
        if (b.automatic && ++autos > keep) {
            delete_backup(b, to_recycle_bin);
        }
    }
}

} // namespace save

namespace save {

std::string save_kind(const std::string& ext, const std::string& coop_ext,
    const std::vector<std::pair<std::string, std::string>>& mod_saves)
{
    const auto lower = [](std::string s) {
        std::transform(s.begin(), s.end(), s.begin(), [](unsigned char c) { return (char)std::tolower(c); });
        return s;
    };
    const std::string e = lower(ext); // with the dot
    const auto named = [&](const char* name) { return name + (" (" + e + ")"); };
    if (e == ".sl2") {
        return named(tx("Normal oyun", "Normal game"));
    }
    if (e == ".co2" || (!coop_ext.empty() && e == "." + lower(coop_ext))) {
        return named("Seamless Co-op");
    }
    // Well-known overhauls keep their name even when the mod's folder is called something longer.
    if (e == ".cnv") {
        return named("Convergence");
    }
    if (e == ".err") {
        return named("Elden Ring Reforged");
    }
    for (const auto& [mod, file] : mod_saves) {
        const size_t dot = file.rfind('.');
        if (dot != std::string::npos && lower(file.substr(dot)) == e) {
            return mod + " (" + e + ")";
        }
    }
    return named(tx("Bilinmeyen mod", "Unknown mod"));
}

} // namespace save
