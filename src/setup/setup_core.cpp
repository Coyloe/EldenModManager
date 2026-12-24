// Installer file, shortcut and registry work (setup_core.h). Tests: tests/setup_tests.cpp (files and shortcuts only).
#include "manager/lang.h"
#include "setup/setup_core.h"

#define WIN32_LEAN_AND_MEAN
#define NOMINMAX
#include <windows.h>
#include <shlobj.h>
#include <shobjidl.h>

namespace setup {

namespace {

std::string u8(const std::wstring& w)
{
    std::string s(WideCharToMultiByte(CP_UTF8, 0, w.c_str(), (int)w.size(), nullptr, 0, nullptr, nullptr), '\0');
    WideCharToMultiByte(CP_UTF8, 0, w.c_str(), (int)w.size(), s.data(), (int)s.size(), nullptr, nullptr);
    return s;
}

bool write_file(const fs::path& p, const void* data, size_t size)
{
    HANDLE h = CreateFileW(p.c_str(), GENERIC_WRITE, 0, nullptr, CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL, nullptr);
    if (h == INVALID_HANDLE_VALUE) {
        return false;
    }
    DWORD written = 0;
    const bool ok = WriteFile(h, data, (DWORD)size, &written, nullptr) && written == size && FlushFileBuffers(h);
    CloseHandle(h);
    return ok;
}

// A running exe, or a file another program holds open, cannot be opened for writing without sharing.
bool in_use(const fs::path& p)
{
    if (GetFileAttributesW(p.c_str()) == INVALID_FILE_ATTRIBUTES) {
        return false;
    }
    HANDLE h = CreateFileW(p.c_str(), GENERIC_WRITE | DELETE, 0, nullptr, OPEN_EXISTING, 0, nullptr);
    if (h == INVALID_HANDLE_VALUE) {
        return true;
    }
    CloseHandle(h);
    return false;
}

fs::path known_folder(REFKNOWNFOLDERID id)
{
    PWSTR p = nullptr;
    fs::path out;
    if (SUCCEEDED(SHGetKnownFolderPath(id, 0, nullptr, &p))) {
        out = p;
    }
    CoTaskMemFree(p);
    return out;
}

constexpr const wchar_t* k_uninstall_key = L"Software\\Microsoft\\Windows\\CurrentVersion\\Uninstall\\EldenModManager";

} // namespace

std::string install_files(const fs::path& dir, const std::vector<File>& files)
{
    std::error_code ec;
    fs::create_directories(dir, ec);
    if (ec) {
        return tx("Kurulum klasörü oluşturulamadı: ", "Could not create the install folder: ") + u8(dir.native());
    }
    for (const File& f : files) {
        if (in_use(dir / f.name)) {
            return u8(f.name) + tx(" kullanımda (Elden Mod Manager açık olabilir). Kapatıp tekrar dene.", " is in use (Elden Mod Manager may be open). Close it and try again.");
        }
    }
    auto drop_temps = [&] {
        for (const File& f : files) {
            DeleteFileW((dir / (std::wstring(f.name) + L".new")).c_str());
        }
    };
    for (const File& f : files) {
        if (!write_file(dir / (std::wstring(f.name) + L".new"), f.data, f.size)) {
            drop_temps();
            return u8(f.name) + tx(" yazılamadı (disk dolu ya da izin yok).", " could not be written (disk full or no permission).");
        }
    }
    // shortcut: a swap failing halfway leaves a mixed version; the in-use check above makes that unlikely, rerun fixes it.
    for (const File& f : files) {
        const fs::path target = dir / f.name;
        if (!MoveFileExW((target.native() + L".new").c_str(), target.c_str(), MOVEFILE_REPLACE_EXISTING | MOVEFILE_WRITE_THROUGH)) {
            drop_temps();
            return u8(f.name) + tx(" yerine konamadı. Kurulumu yeniden çalıştır.", " could not be put in place. Run setup again.");
        }
    }
    return "";
}

std::string remove_files(const fs::path& dir, const std::vector<std::wstring>& names)
{
    std::vector<std::wstring> all = names;
    all.push_back(L"manager.ini");
    for (const auto& n : all) {
        if (in_use(dir / n)) {
            return u8(n) + tx(" kullanımda (Elden Mod Manager açık olabilir). Kapatıp tekrar dene.", " is in use (Elden Mod Manager may be open). Close it and try again.");
        }
    }
    std::string failed;
    for (const auto& n : all) {
        const fs::path p = dir / n;
        if (GetFileAttributesW(p.c_str()) != INVALID_FILE_ATTRIBUTES && !DeleteFileW(p.c_str())) {
            failed += (failed.empty() ? "" : ", ") + u8(n);
        }
    }
    std::error_code ec;
    if (fs::is_empty(dir, ec) && !ec) {
        fs::remove(dir, ec);
    }
    return failed.empty() ? "" : tx("Silinemedi (kullanımda olabilir): ", "Could not delete (may be in use): ") + failed;
}

fs::path default_dir()
{
    return known_folder(FOLDERID_UserProgramFiles) / L"Elden Mod Manager";
}

fs::path desktop_shortcut()
{
    return known_folder(FOLDERID_Desktop) / L"Elden Mod Manager.lnk";
}

fs::path start_menu_shortcut()
{
    return known_folder(FOLDERID_Programs) / L"Elden Mod Manager.lnk";
}

bool create_shortcut(const fs::path& lnk, const fs::path& target)
{
    IShellLinkW* link = nullptr;
    if (FAILED(CoCreateInstance(CLSID_ShellLink, nullptr, CLSCTX_INPROC_SERVER, IID_PPV_ARGS(&link)))) {
        return false;
    }
    link->SetPath(target.c_str());
    link->SetWorkingDirectory(target.parent_path().c_str());
    link->SetIconLocation(target.c_str(), 0);
    link->SetDescription(tx(L"Elden Ring mod yöneticisi", L"Elden Ring mod manager"));
    IPersistFile* file = nullptr;
    bool ok = SUCCEEDED(link->QueryInterface(IID_PPV_ARGS(&file)));
    if (ok) {
        ok = SUCCEEDED(file->Save(lnk.c_str(), TRUE));
        file->Release();
    }
    link->Release();
    return ok;
}

bool register_uninstall(const fs::path& dir, const char* version, uint64_t size_bytes)
{
    HKEY key = nullptr;
    if (RegCreateKeyExW(HKEY_CURRENT_USER, k_uninstall_key, 0, nullptr, 0, KEY_SET_VALUE, nullptr, &key, nullptr) != ERROR_SUCCESS) {
        return false;
    }
    auto put = [&](const wchar_t* name, const std::wstring& v) {
        return RegSetValueExW(key, name, 0, REG_SZ, (const BYTE*)v.c_str(), (DWORD)((v.size() + 1) * sizeof(wchar_t))) == ERROR_SUCCESS;
    };
    auto put_dword = [&](const wchar_t* name, DWORD v) {
        return RegSetValueExW(key, name, 0, REG_DWORD, (const BYTE*)&v, sizeof(v)) == ERROR_SUCCESS;
    };
    const std::wstring ver(version, version + strlen(version)); // ASCII
    bool ok = put(L"DisplayName", L"Elden Mod Manager") && put(L"DisplayVersion", ver) && put(L"Publisher", L"Elden Mod Loader")
        && put(L"DisplayIcon", (dir / L"EldenModManager.exe").native()) && put(L"InstallLocation", dir.native())
        && put(L"UninstallString", L"\"" + (dir / L"uninstall.exe").native() + L"\" /uninstall")
        && put_dword(L"NoModify", 1) && put_dword(L"NoRepair", 1) && put_dword(L"EstimatedSize", (DWORD)(size_bytes / 1024));
    RegCloseKey(key);
    return ok;
}

void unregister_uninstall()
{
    RegDeleteKeyW(HKEY_CURRENT_USER, k_uninstall_key);
}

} // namespace setup
