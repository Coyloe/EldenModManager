#include "loader.h"

#include <algorithm>
#include <cstdarg>
#include <cstdio>
#include <cstring>
#include <cwctype>
#include <fstream>
#include <mutex>

void log_keep_history(const fs::path& log, const fs::path& history)
{
    constexpr size_t k_cap = 256 * 1024;
    const auto read = [](const fs::path& f) {
        std::ifstream in(f, std::ios::binary);
        return std::string(std::istreambuf_iterator<char>(in), std::istreambuf_iterator<char>());
    };
    const std::string last = read(log);
    if (last.empty()) {
        return;
    }
    std::string all = read(history) + last;
    if (all.back() != '\n') {
        all += '\n';
    }
    if (all.size() > k_cap) { // keep the newer half, from a session line on
        const size_t at = all.find("\nSESSION\t", all.size() - k_cap / 2);
        all = at == std::string::npos ? last : all.substr(at + 1);
    }
    std::ofstream(history, std::ios::binary | std::ios::trunc) << all;
}

static FILE* g_log;
static std::mutex g_log_mutex;

void log_open(const fs::path& file)
{
    g_log = _wfopen(file.c_str(), L"w");
}

void log_line(const char* fmt, ...)
{
    if (!g_log) {
        return;
    }
    std::lock_guard lock(g_log_mutex);
    va_list args;
    va_start(args, fmt);
    vfprintf(g_log, fmt, args);
    va_end(args);
    fputc('\n', g_log);
    fflush(g_log);
}

std::string u8(std::wstring_view w)
{
    int n = WideCharToMultiByte(CP_UTF8, 0, w.data(), (int)w.size(), nullptr, 0, nullptr, nullptr);
    std::string s(n, '\0');
    WideCharToMultiByte(CP_UTF8, 0, w.data(), (int)w.size(), s.data(), n, nullptr, nullptr);
    return s;
}

std::wstring wide(std::string_view s)
{
    int n = MultiByteToWideChar(CP_UTF8, 0, s.data(), (int)s.size(), nullptr, 0);
    std::wstring w(n, L'\0');
    MultiByteToWideChar(CP_UTF8, 0, s.data(), (int)s.size(), w.data(), n);
    return w;
}

static std::string trim(const std::string& s)
{
    auto b = s.find_first_not_of(" \t\r\n");
    if (b == std::string::npos) {
        return {};
    }
    auto e = s.find_last_not_of(" \t\r\n");
    return s.substr(b, e - b + 1);
}

Ini read_ini(const fs::path& file)
{
    Ini ini;
    std::ifstream in(file);
    std::string line, section;
    bool first = true;
    while (std::getline(in, line)) {
        if (first && line.starts_with("\xEF\xBB\xBF")) { // saved as "UTF-8 with BOM": else the first section is lost
            line.erase(0, 3);
        }
        first = false;
        line = trim(line);
        if (line.empty() || line[0] == ';' || line[0] == '#') {
            continue;
        }
        if (line.front() == '[' && line.back() == ']') {
            section = trim(line.substr(1, line.size() - 2));
            ini[section];
            continue;
        }
        if (const size_t end = line.front() == '"' ? line.find('"', 1) : std::string::npos; end != std::string::npos) {
            const size_t eq = line.find('=', end); // a file name cannot hold a quote, so this one ends the name
            ini[section].emplace_back(line.substr(1, end - 1), eq == std::string::npos ? std::string() : trim(line.substr(eq + 1)));
            continue;
        }
        auto eq = line.find('=');
        if (eq == std::string::npos) {
            ini[section].emplace_back(line, std::string());
        } else {
            ini[section].emplace_back(trim(line.substr(0, eq)), trim(line.substr(eq + 1)));
        }
    }
    return ini;
}

std::string ini_key(const std::string& name)
{
    const bool plain = name.empty() || (!strchr(";#[", name.front()) && name.find('=') == std::string::npos);
    return plain ? name : '"' + name + '"';
}

bool is_install_leftover(const fs::path& p)
{
    const std::wstring ext = p.extension().native();
    return _wcsicmp(ext.c_str(), L".emm-new") == 0 || _wcsicmp(ext.c_str(), L".emm-old") == 0;
}

bool is_disabled(const Ini& ini, const std::string& name)
{
    return ini_get(ini, "disabled", name) != nullptr;
}

bool is_dll_disabled(const Ini& ini, const std::string& name)
{
    return is_disabled(ini, name) || is_disabled(ini, name + ".dll");
}

bool is_folder_disabled(const Ini& ini, const std::string& name)
{
    return is_disabled(ini, name) || is_disabled(ini, name + "/");
}

Ini coop_ini(Ini ini)
{
    if (const auto it = ini.find("disabled_coop"); it != ini.end()) {
        IniSection off = it->second;
        std::erase_if(off, [](const auto& line) { return line.first == "*"; }); // only keeps the section there
        ini["disabled"] = std::move(off);
    }
    return ini;
}

bool is_mod_folder(const fs::path& game_dir, const fs::path& folder)
{
    const std::wstring f = normalize_rel(folder.lexically_normal().native()), game = normalize_rel(game_dir.lexically_normal().native());
    return f != game && f != game + L"\\mods" && !(game + L"\\").starts_with(f + L"\\");
}

std::vector<FileRoot> select_file_roots(const fs::path& game_dir, const fs::path& mods_dir, const Ini& ini)
{
    std::vector<FileRoot> roots;
    if (auto it = ini.find("files"); it != ini.end() && !it->second.empty()) {
        for (const auto& [name, value] : it->second) {
            fs::path p = wide(value);
            p = p.is_absolute() ? p : game_dir / p;
            if (is_mod_folder(game_dir, p)) {
                roots.push_back({ name, p });
            }
        }
    } else {
        std::error_code ec;
        for (const auto& e : fs::directory_iterator(mods_dir, ec)) {
            if (e.is_directory() && !is_install_leftover(e.path())) {
                roots.push_back({ u8(e.path().filename().native()), e.path() });
            }
        }
        std::sort(roots.begin(), roots.end(), [](const FileRoot& a, const FileRoot& b) { return a.path < b.path; });
    }
    std::erase_if(roots, [&](const FileRoot& r) { return is_folder_disabled(ini, r.name); });
    return roots;
}

bool is_save_name(std::string_view name)
{
    // Comes from a downloaded mod's profile: never a path, and starts like a file name, not "." or "..".
    return !name.empty() && name.size() <= 32 && isalnum((unsigned char)name[0]) && name.find("..") == std::string_view::npos
        && std::all_of(name.begin(), name.end(), [](char c) { return isalnum((unsigned char)c) || c == '_' || c == '-' || c == '.'; });
}

std::wstring mod_save_name(const std::vector<FileRoot>& roots, const Ini& ini)
{
    for (const auto& r : roots) {
        if (const std::string* v = ini_get(ini, "savefile", r.name); v && is_save_name(*v)) {
            return wide(*v);
        }
        // Convergence plays on its own ER0000.cnv even when its package shipped no .me3 profile to say so.
        if (_stricmp(r.name.c_str(), "ConvergenceER") == 0) {
            return L"ER0000.cnv";
        }
    }
    return {};
}

std::wstring redirect_save(std::wstring_view path, std::wstring_view save_name)
{
    if (save_name.empty()) {
        return {};
    }
    const fs::path p(path);
    const std::wstring file = p.filename().native();
    const bool bak = _wcsicmp(file.c_str(), L"ER0000.sl2.bak") == 0;
    if ((!bak && _wcsicmp(file.c_str(), L"ER0000.sl2") != 0) || _wcsicmp(p.parent_path().parent_path().filename().c_str(), L"EldenRing") != 0) {
        return {};
    }
    return (p.parent_path() / (std::wstring(save_name) + (bak ? L".bak" : L""))).native();
}

bool retire_blank_save(const fs::path& file)
{
    constexpr size_t k_size = 0x1BA03D0, k_regulation = 0x19603B0 + 16; // USER_DATA011 body, after its MD5
    std::error_code ec;
    if (!fs::is_regular_file(file, ec) || fs::file_size(file, ec) != k_size) {
        return false;
    }
    std::vector<uint8_t> b(k_size);
    if (std::ifstream in(file, std::ios::binary); !in.read((char*)b.data(), k_size)) {
        return false;
    }
    if (memcmp(b.data(), "BND4", 4) != 0 || std::any_of(b.begin() + k_regulation, b.end(), [](uint8_t x) { return x != 0; })) {
        return false;
    }
    const fs::path kept = fs::path(file).concat(L".blank");
    return fs::exists(kept, ec) ? fs::remove(file, ec) : (fs::rename(file, kept, ec), !ec);
}

std::vector<DllModInfo> list_dll_mods(const fs::path& mods_dir, const Ini& ini)
{
    std::vector<DllModInfo> mods;
    long long max_order = 0;
    std::error_code ec;

    for (const auto& e : fs::directory_iterator(mods_dir, ec)) {
        if (!e.is_regular_file() || _wcsicmp(e.path().extension().c_str(), L".dll") != 0) {
            continue;
        }
        DllModInfo mod { u8(e.path().stem().native()), e.path(), -1, false };
        mod.disabled = is_dll_disabled(ini, mod.name);
        mod.required = ini_get(ini, "required", mod.name) || ini_get(ini, "required", mod.name + ".dll");

        long long from_file;
        if (std::ifstream f(mods_dir / e.path().stem() / L"load.txt"); f >> from_file) {
            mod.order = from_file;
        }
        const std::string* from_ini = ini_get(ini, "loadorder", mod.name);
        if (!from_ini) {
            from_ini = ini_get(ini, "loadorder", mod.name + ".dll");
        }
        if (from_ini) {
            mod.order = atoll(from_ini->c_str());
        }
        if (!mod.disabled) {
            max_order = std::max(max_order, mod.order);
        }
        mods.push_back(std::move(mod));
    }

    for (auto& m : mods) {
        if (m.order < 0) {
            m.order = std::max(max_order + 1, 1LL);
        }
    }
    std::sort(mods.begin(), mods.end(), [](const DllModInfo& a, const DllModInfo& b) {
        return a.order != b.order ? a.order < b.order : _stricmp(a.name.c_str(), b.name.c_str()) < 0;
    });
    return mods;
}

// "Foo.dll" and "foo" name the same mod.
static std::string mod_key(std::string_view name)
{
    std::string k(name);
    std::transform(k.begin(), k.end(), k.begin(), [](unsigned char c) { return (char)tolower(c); });
    if (k.size() > 4 && k.compare(k.size() - 4, 4, ".dll") == 0) {
        k.resize(k.size() - 4);
    }
    return k;
}

bool order_by_dependencies(std::vector<DllModInfo>& mods, const Ini& ini)
{
    const size_t n = mods.size();
    std::map<std::string, size_t> index;
    for (size_t i = 0; i < n; ++i) {
        index.emplace(mod_key(mods[i].name), i);
    }

    // after[i] = the mods that must load before mods[i]
    std::vector<std::vector<size_t>> after(n);
    auto add_rules = [&](const char* section, bool listed_goes_first) {
        auto it = ini.find(section);
        if (it == ini.end()) {
            return;
        }
        for (const auto& [key, value] : it->second) {
            auto self = index.find(mod_key(key));
            if (self == index.end()) {
                continue;
            }
            for (size_t from = 0; from <= value.size();) {
                size_t to = value.find(',', from);
                to = to == std::string::npos ? value.size() : to;
                const size_t b = value.find_first_not_of(" \t", from);
                const size_t e = value.find_last_not_of(" \t", to ? to - 1 : 0);
                if (b != std::string::npos && b < to) {
                    auto other = index.find(mod_key(std::string_view(value).substr(b, e - b + 1)));
                    if (other != index.end() && other->second != self->second) {
                        const size_t first = listed_goes_first ? self->second : other->second;
                        const size_t second = listed_goes_first ? other->second : self->second;
                        after[second].push_back(first);
                    }
                }
                from = to + 1;
            }
        }
    };
    add_rules("load_after", false);
    add_rules("load_before", true);

    // Always place the earliest mod (in the incoming order) whose rules are met.
    std::vector<size_t> sequence;
    std::vector<bool> placed(n, false);
    bool loop = false;
    while (sequence.size() < n) {
        size_t pick = n;
        for (size_t i = 0; i < n && pick == n; ++i) {
            if (!placed[i] && std::all_of(after[i].begin(), after[i].end(), [&](size_t p) { return placed[p]; })) {
                pick = i;
            }
        }
        if (pick == n) { // a loop: take the earliest one left and let its rules go
            loop = true;
            pick = (size_t)(std::find(placed.begin(), placed.end(), false) - placed.begin());
        }
        placed[pick] = true;
        sequence.push_back(pick);
    }

    // Order 0 loads at once and the rest after the delay, so a mod can never be earlier than one it must follow.
    std::vector<long long> order(n);
    for (size_t i = 0; i < n; ++i) {
        order[i] = mods[i].order;
    }
    std::vector<bool> done(n, false);
    for (size_t i : sequence) {
        for (size_t p : after[i]) {
            if (done[p]) {
                order[i] = std::max(order[i], order[p]);
            }
        }
        done[i] = true;
    }
    std::stable_sort(sequence.begin(), sequence.end(), [&](size_t a, size_t b) { return order[a] < order[b]; });

    std::vector<DllModInfo> result;
    result.reserve(n);
    for (size_t i : sequence) {
        result.push_back(std::move(mods[i]));
        result.back().order = order[i];
    }
    mods = std::move(result);
    return !loop;
}

uintptr_t* find_pointer_slot(uintptr_t* begin, size_t count, uintptr_t target)
{
    for (size_t i = 0; i < count; ++i) {
        if (begin[i] == target) {
            return begin + i;
        }
    }
    return nullptr;
}

const std::string* ini_get(const Ini& ini, const std::string& section, const std::string& key)
{
    auto it = ini.find(section);
    if (it == ini.end()) {
        return nullptr;
    }
    for (const auto& [k, v] : it->second) {
        if (_stricmp(k.c_str(), key.c_str()) == 0) {
            return &v;
        }
    }
    return nullptr;
}

uint8_t* find_pattern(uint8_t* begin, size_t size, const char* pattern)
{
    std::vector<int> pat; // -1 = wildcard
    for (const char* p = pattern; *p;) {
        if (*p == ' ') {
            ++p;
        } else if (*p == '?') {
            pat.push_back(-1);
            while (*p == '?') {
                ++p;
            }
        } else {
            char* end;
            pat.push_back((int)strtol(p, &end, 16));
            p = end;
        }
    }

    const size_t n = pat.size();
    if (n == 0 || size < n) {
        return nullptr;
    }
    uint8_t* last = begin + (size - n);
    for (uint8_t* p = begin; p <= last; ++p) {
        if (pat[0] >= 0) {
            p = (uint8_t*)memchr(p, pat[0], last - p + 1);
            if (!p) {
                return nullptr;
            }
        }
        size_t j = 1;
        while (j < n && (pat[j] < 0 || p[j] == pat[j])) {
            ++j;
        }
        if (j == n) {
            return p;
        }
    }
    return nullptr;
}

uint8_t* scan_game(const char* pattern)
{
    auto* base = (uint8_t*)GetModuleHandleW(nullptr);
    auto* nt = (IMAGE_NT_HEADERS*)(base + ((IMAGE_DOS_HEADER*)base)->e_lfanew);
    uint8_t* end = base + nt->OptionalHeader.SizeOfImage;

    constexpr DWORD readable = PAGE_READONLY | PAGE_READWRITE | PAGE_WRITECOPY | PAGE_EXECUTE_READ
        | PAGE_EXECUTE_READWRITE | PAGE_EXECUTE_WRITECOPY;
    MEMORY_BASIC_INFORMATION mbi;
    for (uint8_t* p = base; p < end && VirtualQuery(p, &mbi, sizeof(mbi)); p = (uint8_t*)mbi.BaseAddress + mbi.RegionSize) {
        if (mbi.State != MEM_COMMIT || !(mbi.Protect & readable) || (mbi.Protect & PAGE_GUARD)) {
            continue;
        }
        size_t size = std::min<size_t>(mbi.RegionSize, end - (uint8_t*)mbi.BaseAddress);
        if (auto* hit = find_pattern((uint8_t*)mbi.BaseAddress, size, pattern)) {
            return hit;
        }
    }
    return nullptr;
}

uint8_t* follow_call(uint8_t* call)
{
    uint8_t* target = call + 5 + *(int32_t*)(call + 1);
    if (*target == 0xE9) {
        target = target + 5 + *(int32_t*)(target + 1);
    }
    return target;
}

std::wstring normalize_rel(std::wstring_view s)
{
    std::wstring out;
    out.reserve(s.size());
    size_t i = 0;
    while (i < s.size()) {
        while (i < s.size() && (s[i] == L'/' || s[i] == L'\\')) {
            ++i;
        }
        size_t j = i;
        while (j < s.size() && s[j] != L'/' && s[j] != L'\\') {
            ++j;
        }
        auto seg = s.substr(i, j - i);
        if (!seg.empty() && seg != L".") {
            if (!out.empty()) {
                out += L'\\';
            }
            for (wchar_t c : seg) {
                out += (wchar_t)towlower(c);
            }
        }
        i = j;
    }
    return out;
}

size_t archive_prefix_len(std::wstring_view s)
{
    auto colon = s.find(L":/");
    if (colon == std::wstring_view::npos || colon > 16) {
        return 0;
    }
    bool data = colon >= 5 && _wcsnicmp(s.data(), L"data", 4) == 0;
    bool dlc = colon >= 4 && _wcsnicmp(s.data(), L"dlc", 3) == 0;
    return data || dlc ? colon + 2 : 0;
}
