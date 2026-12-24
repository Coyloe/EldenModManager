#include "manager/lang.h"
#include "manager/core/manager_core.h"
#include "manager/core/coop_update.h" // sha256_file

#include <algorithm>
#include <cstdio>
#include <fstream>
#include <sstream>
#include <shellapi.h>
#include <tlhelp32.h>

namespace mgr {

std::vector<fs::path> parse_steam_libraries(std::string_view vdf)
{
    std::vector<fs::path> libs;
    constexpr std::string_view key = "\"path\"";
    for (size_t pos = vdf.find(key); pos != std::string_view::npos; pos = vdf.find(key, pos)) {
        size_t open = vdf.find('"', pos + key.size());
        if (open == std::string_view::npos) {
            break;
        }
        std::string value;
        size_t i = open + 1;
        for (; i < vdf.size() && vdf[i] != '"'; ++i) {
            if (vdf[i] == '\\' && i + 1 < vdf.size()) {
                ++i; // vdf escapes backslashes as "\\"
            }
            value += vdf[i];
        }
        libs.emplace_back(wide(value));
        pos = i;
    }
    return libs;
}

std::optional<fs::path> find_game_in_libraries(const std::vector<fs::path>& libraries)
{
    for (const auto& lib : libraries) {
        fs::path game = lib / L"steamapps" / L"common" / L"ELDEN RING" / L"Game";
        std::error_code ec;
        if (fs::exists(game / L"eldenring.exe", ec)) {
            return game;
        }
    }
    return std::nullopt;
}

std::optional<fs::path> steam_dir()
{
    wchar_t buf[MAX_PATH * 2];
    DWORD size = sizeof(buf);
    if (RegGetValueW(HKEY_CURRENT_USER, L"Software\\Valve\\Steam", L"SteamPath", RRF_RT_REG_SZ, nullptr, buf, &size) != ERROR_SUCCESS) {
        return std::nullopt;
    }
    return fs::path(buf).make_preferred();
}

std::optional<fs::path> find_game_dir()
{
    const auto steam = steam_dir();
    if (!steam) {
        return std::nullopt;
    }
    std::ifstream in(*steam / L"steamapps" / L"libraryfolders.vdf", std::ios::binary);
    std::stringstream vdf;
    vdf << in.rdbuf();

    auto libs = parse_steam_libraries(vdf.str());
    libs.insert(libs.begin(), *steam);
    return find_game_in_libraries(libs);
}

std::optional<FileVersion> read_file_version(const fs::path& file)
{
    DWORD size = GetFileVersionInfoSizeW(file.c_str(), nullptr);
    if (size == 0) {
        return std::nullopt;
    }
    std::vector<uint8_t> data(size);
    if (!GetFileVersionInfoW(file.c_str(), 0, size, data.data())) {
        return std::nullopt;
    }

    FileVersion out;
    VS_FIXEDFILEINFO* fixed = nullptr;
    UINT len = 0;
    if (VerQueryValueW(data.data(), L"\\", (void**)&fixed, &len) && fixed) {
        out.version = ((uint64_t)fixed->dwFileVersionMS << 32) | fixed->dwFileVersionLS;
    }

    struct LangCodePage {
        WORD lang;
        WORD codepage;
    }* tr = nullptr;
    // The Translation entry first; some DLLs (fakenvapi) list a codepage their string block does not use.
    std::vector<std::wstring> blocks;
    if (VerQueryValueW(data.data(), L"\\VarFileInfo\\Translation", (void**)&tr, &len) && tr && len >= sizeof(*tr)) {
        wchar_t block[16];
        swprintf_s(block, L"%04x%04x", tr->lang, tr->codepage);
        blocks.push_back(block);
    }
    for (const wchar_t* b : { L"040904b0", L"040904e4", L"000004b0", L"000004e4" }) {
        blocks.push_back(b);
    }
    for (const auto& b : blocks) {
        wchar_t* product = nullptr;
        if (VerQueryValueW(data.data(), (L"\\StringFileInfo\\" + b + L"\\ProductName").c_str(), (void**)&product, &len) && product && len > 0) {
            out.product = product;
            break;
        }
    }
    return out;
}

std::string version_string(uint64_t v)
{
    char buf[32];
    snprintf(buf, sizeof(buf), "%u.%u.%u.%u", (unsigned)(v >> 48), (unsigned)(v >> 32) & 0xFFFF,
        (unsigned)(v >> 16) & 0xFFFF, (unsigned)v & 0xFFFF);
    return buf;
}

std::string game_version(uint64_t v)
{
    const unsigned major = (unsigned)(v >> 48), minor = (unsigned)(v >> 32) & 0xFFFF, patch = (unsigned)(v >> 16) & 0xFFFF;
    if (major != 1 && major != 2) {
        return version_string(v); // a scheme this mapping does not know: the raw number, never a guess
    }
    char buf[32];
    snprintf(buf, sizeof(buf), major == 1 ? "1.%02u" : "1.%u", major == 1 ? minor : minor + 10); // 2.x is 1.(10+x)
    std::string out = buf;
    return patch ? out + "." + std::to_string(patch) : out;
}

LoaderState loader_state(const fs::path& game_dir, uint64_t bundled_version)
{
    const fs::path dll = game_dir / L"dinput8.dll";
    std::error_code ec;
    if (!fs::exists(dll, ec)) {
        return LoaderState::Missing;
    }
    auto v = read_file_version(dll);
    if (!v || v->product != L"Elden Mod Loader") {
        return LoaderState::Foreign;
    }
    return v->version < bundled_version ? LoaderState::Outdated : LoaderState::Installed;
}

bool is_game_running()
{
    HANDLE snap = CreateToolhelp32Snapshot(TH32CS_SNAPPROCESS, 0);
    if (snap == INVALID_HANDLE_VALUE) {
        return false;
    }
    PROCESSENTRY32W pe { sizeof(pe) };
    bool found = false;
    for (BOOL ok = Process32FirstW(snap, &pe); ok && !found; ok = Process32NextW(snap, &pe)) {
        found = _wcsicmp(pe.szExeFile, L"eldenring.exe") == 0;
    }
    CloseHandle(snap);
    return found;
}

bool close_game(bool force)
{
    std::vector<DWORD> pids;
    HANDLE snap = CreateToolhelp32Snapshot(TH32CS_SNAPPROCESS, 0);
    if (snap != INVALID_HANDLE_VALUE) {
        PROCESSENTRY32W pe { sizeof(pe) };
        for (BOOL ok = Process32FirstW(snap, &pe); ok; ok = Process32NextW(snap, &pe)) {
            if (_wcsicmp(pe.szExeFile, L"eldenring.exe") == 0) {
                pids.push_back(pe.th32ProcessID);
            }
        }
        CloseHandle(snap);
    }
    for (DWORD pid : pids) {
        if (force) {
            if (HANDLE h = OpenProcess(PROCESS_TERMINATE, FALSE, pid)) {
                TerminateProcess(h, 1);
                CloseHandle(h);
            }
        }
    }
    if (!force && !pids.empty()) {
        EnumWindows([](HWND w, LPARAM lp) -> BOOL {
            DWORD pid = 0;
            GetWindowThreadProcessId(w, &pid);
            const auto& list = *(const std::vector<DWORD>*)lp;
            if (std::find(list.begin(), list.end(), pid) != list.end() && IsWindowVisible(w)) {
                PostMessageW(w, WM_CLOSE, 0, 0);
            }
            return TRUE;
        }, (LPARAM)&pids);
    }
    return !pids.empty();
}

std::string fingerprint_problem(const fs::path& file, std::string_view expected_sha256)
{
    std::error_code ec;
    if (!fs::is_regular_file(file, ec)) {
        return u8(file.filename().native()) + tx(" yöneticinin yanında yok; yöneticiyi yeniden kur.", " is not next to the manager; reinstall the manager.");
    }
    if (sha256_file(file) != expected_sha256) {
        return u8(file.filename().native()) + tx(" yöneticiyle birlikte gelen dosya değil (değişmiş ya da bozulmuş); kullanılmadı. Yöneticiyi resmi sayfadan yeniden indirip kur.",
            " is not the file that came with this manager (changed or damaged); it was not used. Download the manager again from the official page and install it.");
    }
    return "";
}

bool install_loader(const fs::path& game_dir, const fs::path& bundled_dll)
{
    std::error_code ec;
    fs::copy_file(bundled_dll, game_dir / L"dinput8.dll", fs::copy_options::overwrite_existing, ec);
    return !ec;
}

fs::path launch_target(const fs::path& game_dir)
{
    return game_dir / (eac_state(game_dir).state == EacState::On ? L"start_protected_game.exe" : L"eldenring.exe");
}

bool launch_game(const fs::path& game_dir, HANDLE* process)
{
    // Without SteamAppId the exe restarts itself through Steam, which goes through the EAC launcher.
    SetEnvironmentVariableW(L"SteamAppId", L"1245620");
    SetEnvironmentVariableW(L"EMM_COOP", nullptr); // left over from an earlier co-op start
    std::wstring exe = launch_target(game_dir).native();
    STARTUPINFOW si { sizeof(si) };
    PROCESS_INFORMATION pi {};
    if (!CreateProcessW(exe.c_str(), nullptr, nullptr, nullptr, FALSE, 0, nullptr, game_dir.c_str(), &si, &pi)) {
        return false;
    }
    CloseHandle(pi.hThread);
    if (process) {
        *process = pi.hProcess;
    } else {
        CloseHandle(pi.hProcess);
    }
    return true;
}

} // namespace mgr

namespace mgr {

namespace {

DWORD steam_value(const wchar_t* name)
{
    DWORD v = 0, size = sizeof(v);
    RegGetValueW(HKEY_CURRENT_USER, LR"(Software\Valve\Steam\ActiveProcess)", name, RRF_RT_REG_DWORD, nullptr, &v, &size);
    return v;
}

// The exe name of a process from the process list: works for programs running as administrator (Steam often does),
// which OpenProcess refuses to a normal program.
std::wstring process_name_from_list(uint32_t pid)
{
    HANDLE snap = CreateToolhelp32Snapshot(TH32CS_SNAPPROCESS, 0);
    if (snap == INVALID_HANDLE_VALUE) {
        return L"";
    }
    PROCESSENTRY32W e { sizeof(e) };
    std::wstring name;
    for (BOOL ok = Process32FirstW(snap, &e); ok; ok = Process32NextW(snap, &e)) {
        if (e.th32ProcessID == pid) {
            name = e.szExeFile;
            break;
        }
    }
    CloseHandle(snap);
    return name;
}

std::wstring process_path(uint32_t pid)
{
    HANDLE h = OpenProcess(PROCESS_QUERY_LIMITED_INFORMATION, FALSE, pid);
    if (!h) {
        return process_name_from_list(pid);
    }
    wchar_t buf[MAX_PATH * 2];
    DWORD len = (DWORD)std::size(buf);
    const bool ok = QueryFullProcessImageNameW(h, 0, buf, &len);
    CloseHandle(h);
    return ok ? std::wstring(buf, len) : process_name_from_list(pid);
}

} // namespace

bool steam_ready(uint32_t pid, uint32_t active_user, const std::function<std::wstring(uint32_t)>& name_of)
{
    if (!pid || !active_user) {
        return false;
    }
    const fs::path exe = name_of(pid);
    return _wcsicmp(exe.filename().c_str(), L"steam.exe") == 0;
}

bool steam_running()
{
    return steam_ready(steam_value(L"pid"), steam_value(L"ActiveUser"), process_path);
}

bool steam_process_up()
{
    return steam_ready(steam_value(L"pid"), 1, process_path);
}

bool steam_installed()
{
    wchar_t buf[MAX_PATH * 2];
    DWORD size = sizeof(buf);
    return RegGetValueW(HKEY_CURRENT_USER, LR"(Software\Valve\Steam)", L"SteamExe", RRF_RT_REG_SZ, nullptr, buf, &size) == ERROR_SUCCESS;
}

void open_steam()
{
    ShellExecuteW(nullptr, L"open", L"steam://open/main", nullptr, nullptr, SW_SHOWNORMAL);
}

} // namespace mgr
