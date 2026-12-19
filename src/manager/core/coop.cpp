#include "coop.h"

#include <algorithm>
#include <cctype>
#include <fstream>
#include <iterator>

namespace mgr {

namespace {

std::string_view trim(std::string_view s)
{
    while (!s.empty() && std::isspace((unsigned char)s.front())) {
        s.remove_prefix(1);
    }
    while (!s.empty() && std::isspace((unsigned char)s.back())) {
        s.remove_suffix(1);
    }
    return s;
}

std::string file_text(const fs::path& file)
{
    std::ifstream f(file, std::ios::binary);
    return std::string(std::istreambuf_iterator<char>(f), std::istreambuf_iterator<char>());
}

// Calls fn(line without its '\n') for every line; a last line without '\n' counts too.
template <class Fn>
void each_line(std::string_view text, Fn fn)
{
    while (!text.empty()) {
        const size_t end = text.find('\n');
        const bool newline = end != std::string_view::npos;
        fn(text.substr(0, newline ? end : text.size()), newline);
        text.remove_prefix(newline ? end + 1 : text.size());
    }
}

// The key of a "key = value" line, "" for comments, headings and anything else.
std::string_view key_of(std::string_view line, size_t& eq)
{
    const std::string_view t = trim(line);
    eq = line.find('=');
    if (t.empty() || t.front() == ';' || t.front() == '[' || eq == std::string_view::npos) {
        return {};
    }
    return trim(line.substr(0, eq));
}

} // namespace

bool coop_installed(const fs::path& game_dir)
{
    std::error_code ec;
    return fs::exists(game_dir / L"ersc_launcher.exe", ec) && fs::exists(game_dir / L"SeamlessCoop" / L"ersc.dll", ec);
}

fs::path coop_settings_path(const fs::path& game_dir)
{
    return game_dir / L"SeamlessCoop" / L"ersc_settings.ini";
}

CoopValues parse_coop_settings(std::string_view text)
{
    CoopValues out;
    each_line(text, [&](std::string_view line, bool) {
        size_t eq = 0;
        const std::string_view key = key_of(line, eq);
        if (!key.empty()) {
            out[std::string(key)] = std::string(trim(line.substr(eq + 1)));
        }
    });
    return out;
}

std::string apply_coop_settings(std::string_view text, const CoopValues& values)
{
    std::string out;
    each_line(text, [&](std::string_view line, bool newline) {
        size_t eq = 0;
        const std::string_view key = key_of(line, eq);
        const auto it = key.empty() ? values.end() : values.find(std::string(key));
        if (it == values.end()) {
            out += line;
        } else {
            out += line.substr(0, eq + 1);
            out += ' ';
            out += it->second;
            if (!line.empty() && line.back() == '\r') {
                out += '\r';
            }
        }
        if (newline) {
            out += '\n';
        }
    });
    return out;
}

CoopValues read_coop_settings(const fs::path& game_dir)
{
    return parse_coop_settings(file_text(coop_settings_path(game_dir)));
}

bool write_coop_settings(const fs::path& game_dir, const CoopValues& values)
{
    const fs::path file = coop_settings_path(game_dir);
    const std::string old = file_text(file);
    if (old.empty()) {
        return false;
    }
    const std::string text = apply_coop_settings(old, values);
    fs::path tmp = file;
    tmp += L".tmp";
    {
        std::ofstream f(tmp, std::ios::binary | std::ios::trunc);
        f << text;
        if (!f.flush()) {
            return false;
        }
    }
    std::error_code ec;
    fs::rename(tmp, file, ec); // replaces the old file in one step
    if (ec) {
        fs::remove(tmp, ec);
        return false;
    }
    return true;
}

bool coop_save_extension_ok(std::string_view ext)
{
    if (ext.empty() || ext.size() > 120 || !std::all_of(ext.begin(), ext.end(), [](unsigned char c) { return std::isalnum(c); })) {
        return false;
    }
    return !(ext.size() == 3 && std::tolower((unsigned char)ext[0]) == 's' && std::tolower((unsigned char)ext[1]) == 'l' && ext[2] == '2');
}

bool launch_coop(const fs::path& game_dir)
{
    SetEnvironmentVariableW(L"SteamAppId", L"1245620");
    SetEnvironmentVariableW(L"EMM_COOP", L"1"); // the loader reads the co-op mod list; inherited by the game
    const std::wstring exe = (game_dir / L"ersc_launcher.exe").native();
    STARTUPINFOW si { sizeof(si) };
    PROCESS_INFORMATION pi {};
    if (!CreateProcessW(exe.c_str(), nullptr, nullptr, nullptr, FALSE, 0, nullptr, game_dir.c_str(), &si, &pi)) {
        return false;
    }
    CloseHandle(pi.hThread);
    CloseHandle(pi.hProcess);
    return true;
}

} // namespace mgr
