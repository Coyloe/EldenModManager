#include "lang.h"
#include "manager/core/mod_backup.h"

#include <algorithm>

namespace mgr {

static bool run_tar(const std::wstring& args)
{
    wchar_t sys[MAX_PATH];
    GetSystemDirectoryW(sys, MAX_PATH);
    std::wstring cmd = L"\"" + std::wstring(sys) + L"\\tar.exe\" " + args;
    STARTUPINFOW si { sizeof(si) };
    PROCESS_INFORMATION pi {};
    if (!CreateProcessW(nullptr, cmd.data(), nullptr, nullptr, FALSE, CREATE_NO_WINDOW, nullptr, nullptr, &si, &pi)) {
        return false;
    }
    WaitForSingleObject(pi.hProcess, INFINITE);
    DWORD code = 1;
    GetExitCodeProcess(pi.hProcess, &code);
    CloseHandle(pi.hThread);
    CloseHandle(pi.hProcess);
    return code == 0;
}

std::string make_mod_backup(const fs::path& game_dir, const fs::path& dest_dir, fs::path* out)
{
    std::error_code ec;
    const bool has_mods = fs::is_directory(game_dir / L"mods", ec);
    const bool has_ini = fs::is_regular_file(game_dir / L"mod_loader_config.ini", ec);
    if (!has_mods && !has_ini) {
        return tx("Yedeklenecek mod ya da ayar bulunamadı.", "No mods or settings found to back up.");
    }
    fs::create_directories(dest_dir, ec);
    if (ec) {
        return tx("Yedek klasörü oluşturulamadı.", "Could not create the backup folder.");
    }
    SYSTEMTIME t;
    GetLocalTime(&t);
    wchar_t stamp[40];
    swprintf(stamp, 40, L"mods_%04d-%02d-%02d_%02d-%02d-%02d", t.wYear, t.wMonth, t.wDay, t.wHour, t.wMinute, t.wSecond);
    fs::path file = dest_dir / (std::wstring(stamp) + L".zip");
    for (int n = 2; fs::exists(file, ec); ++n) {
        file = dest_dir / (std::wstring(stamp) + L"_" + std::to_wstring(n) + L".zip");
    }
    fs::path tmp = file.parent_path() / (L"~" + file.filename().native()); // tar picks the zip format from the ".zip" ending
    std::wstring args = L"-a -c -f \"" + tmp.native() + L"\" -C \"" + game_dir.native() + L"\"";
    if (has_mods) {
        args += L" mods";
    }
    if (has_ini) {
        args += L" mod_loader_config.ini";
    }
    if (!run_tar(args)) {
        fs::remove(tmp, ec);
        return tx("Yedek oluşturulamadı (disk dolu ya da dosya kilitli olabilir).", "Could not create the backup (the disk may be full or a file locked).");
    }
    fs::rename(tmp, file, ec);
    if (ec) {
        fs::remove(tmp, ec);
        return tx("Yedek dosyası kaydedilemedi.", "Could not save the backup file.");
    }
    if (out) {
        *out = file;
    }
    return "";
}

std::vector<ModBackup> list_mod_backups(const fs::path& dest_dir)
{
    std::vector<ModBackup> list;
    std::error_code ec;
    for (const auto& e : fs::directory_iterator(dest_dir, ec)) {
        const std::string name = u8(e.path().filename().native());
        if (!e.is_regular_file(ec) || name.rfind("mods_", 0) != 0 || e.path().extension() != L".zip" || name.size() < 24) {
            continue;
        }
        ModBackup b;
        b.file = e.path();
        b.name = name;
        b.size = e.file_size(ec);
        b.when = name.substr(5, 10) + " " + name.substr(16, 2) + ":" + name.substr(19, 2) + ":" + name.substr(22, 2);
        list.push_back(std::move(b));
    }
    std::sort(list.begin(), list.end(), [](const ModBackup& a, const ModBackup& b) { return a.name > b.name; });
    return list;
}

std::string restore_mod_backup(const fs::path& game_dir, const fs::path& zip)
{
    std::error_code ec;
    if (!fs::is_regular_file(zip, ec)) {
        return tx("Yedek dosyası bulunamadı.", "Backup file not found.");
    }
    if (!run_tar(L"-x -f \"" + zip.native() + L"\" -C \"" + game_dir.native() + L"\"")) {
        return tx("Yedek geri yüklenemedi (dosya kilitli olabilir).", "Could not restore the backup (a file may be locked).");
    }
    return "";
}

} // namespace mgr
