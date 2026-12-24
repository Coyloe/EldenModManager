#include "restore_point.h"
#include "coop.h"
#include "manager/lang.h"

#include <algorithm>
#include <cstdio>
#include <fstream>
#include <set>

namespace mgr {

namespace {

constexpr const wchar_t* k_config = L"mod_loader_config.ini";
constexpr const wchar_t* k_before = L"mod_loader_config.ini.before-restore";

std::string mod_line(const ModEntry& m) { return (m.kind == ModKind::Dll ? "d:" : "f:") + m.name; }

bool copy_over(const fs::path& from, const fs::path& to)
{
    std::error_code ec;
    fs::create_directories(to.parent_path(), ec);
    return fs::copy_file(from, to, fs::copy_options::overwrite_existing, ec) && !ec;
}

std::vector<std::string> read_lines(const fs::path& file)
{
    std::ifstream in(file, std::ios::binary);
    std::vector<std::string> out;
    for (std::string line; std::getline(in, line);) {
        if (!line.empty()) {
            out.push_back(line);
        }
    }
    return out;
}

} // namespace

std::string create_restore_point(const fs::path& points, const fs::path& game_dir, const fs::path& save_root)
{
    SYSTEMTIME t;
    GetLocalTime(&t);
    char stamp[32];
    snprintf(stamp, sizeof stamp, "%04u-%02u-%02u_%02u-%02u-%02u", t.wYear, t.wMonth, t.wDay, t.wHour, t.wMinute, t.wSecond);
    std::error_code ec;
    fs::path dir = points / stamp;
    for (int n = 2; fs::exists(dir, ec); ++n) {
        dir = points / (std::string(stamp) + "_" + std::to_string(n));
    }
    fs::create_directories(dir, ec);

    bool ok = !ec;
    {
        std::ofstream mods(dir / L"mods.txt", std::ios::binary);
        for (const auto& m : scan_mods(game_dir, read_ini(game_dir / k_config), SessionLog {})) {
            mods << mod_line(m) << "\n";
        }
        ok = ok && mods.flush().good();
    }
    if (fs::exists(game_dir / k_config, ec)) {
        ok = ok && copy_over(game_dir / k_config, dir / k_config);
    }
    if (fs::exists(coop_settings_path(game_dir), ec)) {
        ok = ok && copy_over(coop_settings_path(game_dir), dir / L"ersc_settings.ini");
    }
    for (const auto& s : save::find_saves(save_root)) {
        ok = ok && copy_over(s.path, dir / L"saves" / s.steam_id / s.path.filename());
    }
    if (!ok) {
        fs::remove_all(dir, ec);
        return tx("Geri yükleme noktası oluşturulamadı (disk dolu ya da izin yok).", "Could not create the restore point (disk full or no permission).");
    }
    const auto all = list_restore_points(points);
    for (size_t i = k_restore_points; i < all.size(); ++i) {
        fs::remove_all(all[i].dir, ec);
    }
    return "";
}

std::vector<RestorePoint> list_restore_points(const fs::path& points)
{
    std::vector<RestorePoint> out;
    std::error_code ec;
    for (const auto& d : fs::directory_iterator(points, ec)) {
        std::error_code e2;
        const std::string name = u8(d.path().filename().native());
        if (!d.is_directory(e2) || name.size() < 19 || !fs::exists(d.path() / L"mods.txt", e2)) {
            continue;
        }
        RestorePoint p;
        p.dir = d.path();
        p.created = name.substr(0, 10) + " " + name.substr(11, 2) + ":" + name.substr(14, 2) + ":" + name.substr(17, 2);
        p.mods = read_lines(d.path() / L"mods.txt").size();
        for (fs::recursive_directory_iterator it(d.path() / L"saves", e2), end; !e2 && it != end; it.increment(e2)) {
            p.saves += it->is_regular_file(e2);
        }
        out.push_back(std::move(p));
    }
    std::sort(out.begin(), out.end(), [](const RestorePoint& a, const RestorePoint& b) { return a.dir > b.dir; });
    return out;
}

std::string apply_restore_point(const RestorePoint& point, const fs::path& game_dir, const fs::path& save_root, const fs::path& backups)
{
    std::error_code ec;
    if (!fs::exists(point.dir / L"mods.txt", ec)) {
        return tx("Bu geri yükleme noktası artık yok.", "This restore point no longer exists.");
    }
    // Saves first: if one cannot be restored, the mod settings are still as they were.
    for (fs::recursive_directory_iterator it(point.dir / L"saves", ec), end; !ec && it != end; it.increment(ec)) {
        std::error_code e2;
        if (!it->is_regular_file(e2)) {
            continue;
        }
        const std::wstring id = it->path().parent_path().filename().native();
        const save::SaveFile target { id, save_root / id / it->path().filename(), {} };
        const std::vector<uint8_t> bytes = save::read_bytes(it->path());
        if (fs::exists(target.path, e2)) {
            if (save::read_bytes(target.path) == bytes) {
                continue;
            }
            if (const std::string e = save::backup_save(backups, target, "geri-yukleme-oncesi", false); !e.empty()) {
                return tx("Kayıt yedeklenemediği için geri yüklenmedi: ", "Nothing was restored because a save could not be backed up: ") + e;
            }
        }
        fs::create_directories(target.path.parent_path(), e2);
        if (const std::string e = save::write_save_safely(target.path, bytes); !e.empty()) {
            return tx("Kayıt geri yüklenemedi: ", "Could not restore a save: ") + e;
        }
    }
    // No config in the point: there was none then, every mod was on. Today's is set aside, not lost.
    if (!fs::exists(point.dir / k_config, ec) && fs::exists(game_dir / k_config, ec)
        && !MoveFileExW((game_dir / k_config).c_str(), (game_dir / k_before).c_str(), MOVEFILE_REPLACE_EXISTING)) {
        return tx("Mod ayarları geri yüklenemedi (dosya kilitli olabilir).", "Could not restore the mod settings (the file may be locked).");
    }
    if (fs::exists(point.dir / k_config, ec) && !copy_over(point.dir / k_config, game_dir / k_config)) {
        return tx("Mod ayarları geri yüklenemedi (dosya kilitli olabilir).", "Could not restore the mod settings (the file may be locked).");
    }
    if (fs::exists(point.dir / L"ersc_settings.ini", ec) && fs::exists(coop_settings_path(game_dir), ec)
        && !copy_over(point.dir / L"ersc_settings.ini", coop_settings_path(game_dir))) {
        return tx("Co-op ayarları geri yüklenemedi.", "Could not restore the co-op settings.");
    }
    const auto lines = read_lines(point.dir / L"mods.txt");
    const std::set<std::string> known(lines.begin(), lines.end());
    for (const auto& m : scan_mods(game_dir, read_ini(game_dir / k_config), SessionLog {})) {
        if (known.count(mod_line(m))) {
            continue;
        }
        const bool separate = read_ini(game_dir / k_config).count("disabled_coop") > 0;
        if (!set_enabled(game_dir, m, false) || (separate && !set_coop_enabled(game_dir, m, false))) {
            return tx("Sonradan kurulan bir mod kapatılamadı: ", "A mod installed since could not be switched off: ") + m.name;
        }
    }
    return "";
}

} // namespace mgr
