// Which program Windows opens nxm links with. Only the command is changed, and the one that was there is kept, so another
// mod manager gets its links back.
#include "manager/core/nexus.h"

namespace mgr {

static constexpr wchar_t k_kept[] = L"EldenModManagerPrevious"; // beside the command; empty: there was none

static std::wstring command_key(const std::wstring& classes) { return classes + L"\\nxm\\shell\\open\\command"; }

static std::optional<std::wstring> read_value(const std::wstring& key, const wchar_t* name)
{
    wchar_t buf[2048];
    DWORD size = sizeof(buf);
    if (RegGetValueW(HKEY_CURRENT_USER, key.c_str(), name, RRF_RT_REG_SZ | RRF_RT_REG_EXPAND_SZ, nullptr, buf, &size) != ERROR_SUCCESS) {
        return std::nullopt;
    }
    return std::wstring(buf);
}

static bool write_value(const std::wstring& key, const wchar_t* name, const std::wstring& value)
{
    return RegSetKeyValueW(HKEY_CURRENT_USER, key.c_str(), name, REG_SZ, value.c_str(), (DWORD)((value.size() + 1) * sizeof(wchar_t))) == ERROR_SUCCESS;
}

static std::wstring our_command()
{
    wchar_t exe[MAX_PATH * 2];
    GetModuleFileNameW(nullptr, exe, (DWORD)std::size(exe));
    return L"\"" + std::wstring(exe) + L"\" \"%1\"";
}

static bool names_us(const std::wstring& command)
{
    const std::wstring name = L"eldenmodmanager.exe\"";
    std::wstring low = command;
    CharLowerBuffW(low.data(), (DWORD)low.size());
    return low.find(name) != std::wstring::npos || _wcsicmp(command.c_str(), our_command().c_str()) == 0;
}

std::wstring nxm_command(const std::wstring& classes)
{
    return read_value(command_key(classes), nullptr).value_or(L"");
}

bool nxm_is_ours(const std::wstring& classes)
{
    return _wcsicmp(nxm_command(classes).c_str(), our_command().c_str()) == 0;
}

bool nxm_take(const std::wstring& classes)
{
    const std::wstring key = command_key(classes), had = nxm_command(classes);
    if (!names_us(had) && !write_value(key, k_kept, had)) { // from an older place of this app: what was kept then stays
        return false;
    }
    if (had.empty() && (!write_value(classes + L"\\nxm", nullptr, L"URL:NXM Protocol") || !write_value(classes + L"\\nxm", L"URL Protocol", L""))) {
        return false;
    }
    return write_value(key, nullptr, our_command());
}

bool nxm_give_back(const std::wstring& classes)
{
    const std::wstring key = command_key(classes);
    if (!names_us(nxm_command(classes))) {
        return true;
    }
    const std::wstring kept = read_value(key, k_kept).value_or(L"");
    if (kept.empty()) {
        return RegDeleteTreeW(HKEY_CURRENT_USER, (classes + L"\\nxm").c_str()) == ERROR_SUCCESS;
    }
    if (!write_value(key, nullptr, kept)) {
        return false;
    }
    RegDeleteKeyValueW(HKEY_CURRENT_USER, key.c_str(), k_kept);
    return true;
}

bool nxm_pass_on(const std::wstring& url, const std::wstring& classes)
{
    std::wstring command = read_value(command_key(classes), k_kept).value_or(L"");
    const std::string plain = u8(url);
    const size_t at = command.find(L"%1");
    if (at == std::wstring::npos || names_us(command) || !parse_nxm(plain)) { // parse_nxm: no quotes or spaces get into the command line
        return false;
    }
    command.replace(at, 2, url);
    STARTUPINFOW si { sizeof(si) };
    PROCESS_INFORMATION pi {};
    if (!CreateProcessW(nullptr, command.data(), nullptr, nullptr, FALSE, 0, nullptr, nullptr, &si, &pi)) {
        return false;
    }
    CloseHandle(pi.hThread);
    CloseHandle(pi.hProcess);
    return true;
}

} // namespace mgr
