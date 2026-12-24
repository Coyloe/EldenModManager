#include "manager/core/report.h"

#include "manager/core/manager_core.h"

#include <cwctype>
#include <lmcons.h>

namespace mgr {

static bool same_char(wchar_t a, wchar_t b)
{
    const auto plain = [](wchar_t c) { return c == L'/' ? L'\\' : (wchar_t)std::towlower(c); };
    return plain(a) == plain(b);
}

static void replace_all(std::wstring& text, const std::wstring& what, const std::wstring& with, bool whole_word)
{
    if (what.empty()) {
        return;
    }
    std::wstring out;
    size_t from = 0;
    for (size_t at = 0; at + what.size() <= text.size();) {
        const bool match = std::equal(what.begin(), what.end(), text.begin() + at, same_char);
        const size_t end = at + match * what.size();
        if (!match || (whole_word && ((at && std::iswalnum(text[at - 1])) || (end < text.size() && std::iswalnum(text[end]))))) {
            ++at;
            continue;
        }
        out.append(text, from, at - from).append(with);
        from = at = end;
    }
    text = out.append(text, from);
}

std::string hide_user(const std::string& text, const std::wstring& profile, const std::wstring& account)
{
    std::wstring t = wide(text);
    replace_all(t, profile, L"%USERPROFILE%", false);
    std::wstring doubled; // as in JSON
    for (const wchar_t c : profile) {
        doubled += c == L'\\' ? L"\\\\" : std::wstring(1, c);
    }
    replace_all(t, doubled, L"%USERPROFILE%", false);
    for (const std::wstring& name : { account, fs::path(profile).filename().native() }) {
        if (name.size() >= 3) { // a shorter one would hit ordinary words
            replace_all(t, name, L"<user>", true);
        }
    }
    for (size_t at = 0; (at = t.find(L"7656119", at)) != std::wstring::npos;) { // Steam account numbers: 17 digits
        size_t end = at;
        while (end < t.size() && std::iswdigit(t[end])) {
            ++end;
        }
        if (end - at == 17 && (!at || !std::iswdigit(t[at - 1]))) {
            t.replace(at, 17, L"<steam id>");
        }
        at += 7;
    }
    return u8(t);
}

std::string hide_user(const std::string& text)
{
    wchar_t home[MAX_PATH * 2] {}, name[UNLEN + 1] {};
    DWORD size = (DWORD)std::size(name);
    if (GetEnvironmentVariableW(L"USERPROFILE", home, (DWORD)std::size(home)) >= std::size(home)) {
        home[0] = 0;
    }
    if (!GetUserNameW(name, &size)) {
        name[0] = 0;
    }
    return hide_user(text, home, name);
}

std::string windows_version()
{
    OSVERSIONINFOW v { sizeof(v) };
    using Get = LONG(WINAPI*)(OSVERSIONINFOW*); // GetVersionEx answers with what the manifest names
    const auto get = (Get)(void*)GetProcAddress(GetModuleHandleW(L"ntdll.dll"), "RtlGetVersion");
    if (!get || get(&v) != 0) {
        return "Windows";
    }
    return "Windows " + std::to_string(v.dwMajorVersion) + "." + std::to_string(v.dwMinorVersion) + "." + std::to_string(v.dwBuildNumber);
}

bool save_report(const fs::path& zip, const std::vector<std::pair<std::wstring, std::string>>& files)
{
    const fs::path dir = new_install_temp();
    std::error_code ec;
    fs::create_directories(dir, ec);
    std::vector<std::wstring> names;
    bool ok = !ec;
    for (const auto& [name, text] : files) {
        ok = ok && write_text(dir / name, hide_user(text));
        names.push_back(name);
    }
    ok = ok && pack_zip(dir, names, zip);
    fs::remove_all(dir, ec);
    return ok;
}

} // namespace mgr
