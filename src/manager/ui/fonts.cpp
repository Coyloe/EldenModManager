#include "theme.h"
#include "manager/lang.h"

#include <cmath>
#include <cstring>
#include <fstream>
#include <map>
#include <set>
#include <string>
#include <vector>
#include <windows.h>

// Fonts: Segoe UI from the system for work text, the embedded display serif for titles and pane values.
namespace ui {

static constexpr float k_chinese_size = 1.02f; // of the Latin size: the line height of this face is larger

static ImFont* g_title;
static ImFont* g_small;
static ImFont* g_value;
static ImFont* g_page;
static ImFont* g_brand;

static constexpr int kDisplayFontResource = 201; // assets/fonts/Cinzel-SemiBold.ttf, RCDATA in manager.rc and setup.rc

static ImFont* add_font(const char* file, float px, const ImWchar* ranges, bool merge = false)
{
    wchar_t windir[MAX_PATH];
    GetWindowsDirectoryW(windir, MAX_PATH);
    char path[MAX_PATH * 3];
    WideCharToMultiByte(CP_UTF8, 0, windir, -1, path, sizeof(path), nullptr, nullptr);
    strcat_s(path, "\\Fonts\\");
    strcat_s(path, file);
    if (GetFileAttributesA(path) == INVALID_FILE_ATTRIBUTES) {
        return nullptr;
    }
    ImFontConfig cfg;
    cfg.MergeMode = merge;
    return ImGui::GetIO().Fonts->AddFontFromFileTTF(path, px, &cfg, ranges);
}

static ImFont* add_body(float px, const ImWchar* ranges, bool merge = false)
{
    // Windows 11 ships Segoe UI Variable; older systems get Segoe UI.
    ImFont* f = add_font("SegUIVar.ttf", px, ranges, merge);
    return f ? f : add_font("segoeui.ttf", px, ranges, merge);
}

static std::set<ImWchar> g_extra; // letters asked for with need_glyphs
static ImVector<ImWchar> g_extra_ranges;
static bool g_outdated = false;

static bool in_ranges(const ImWchar* r, unsigned c)
{
    for (; *r; r += 2) {
        if (c >= r[0] && c <= r[1]) {
            return true;
        }
    }
    return false;
}

// Latin-1, Turkish ğ Ğ ı İ ş Ş, bullet/ellipsis, arrows.
static const ImWchar k_ranges[] = { 0x0020, 0x00FF, 0x011E, 0x011F, 0x0130, 0x0131, 0x015E, 0x015F,
    0x2013, 0x2014, 0x2022, 0x2022, 0x2026, 0x2026, 0x2190, 0x2193, 0 };

void need_glyphs(const std::string& utf8)
{
    std::wstring w(utf8.size(), L'\0');
    w.resize(MultiByteToWideChar(CP_UTF8, 0, utf8.data(), (int)utf8.size(), w.data(), (int)w.size()));
    for (const wchar_t c : w) {
        // Surrogates: ImGui's letters are 16 bits wide here, an emoji cannot be shown.
        if (c > 0xFF && !in_ranges(k_ranges, c) && (c < 0xD800 || c > 0xF8FF) && g_extra.insert((ImWchar)c).second) {
            g_outdated = true;
        }
    }
}

static bool g_with_chinese = false; // the fonts hold every letter of the Chinese texts
bool fonts_outdated() { return g_outdated || g_with_chinese != lang::chinese; }

// A Windows font file, mapped: Chinese ones are 10 to 20 MB, and only the parts looked at are read.
struct FontFile {
    void* data = nullptr;
    DWORD size = 0;
};
static FontFile map_font(const wchar_t* name)
{
    FontFile out;
    wchar_t windir[MAX_PATH];
    GetWindowsDirectoryW(windir, MAX_PATH);
    const HANDLE file = CreateFileW((std::wstring(windir) + L"\\Fonts\\" + name).c_str(), GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_DELETE, nullptr, OPEN_EXISTING, 0, nullptr);
    if (file == INVALID_HANDLE_VALUE) {
        return out;
    }
    if (const HANDLE map = CreateFileMappingW(file, nullptr, PAGE_READONLY, 0, 0, nullptr)) {
        out.data = MapViewOfFile(map, FILE_MAP_READ, 0, 0, 0); // stays for as long as the program runs
        out.size = out.data ? GetFileSize(file, nullptr) : 0;
        CloseHandle(map);
    }
    CloseHandle(file);
    return out;
}

// Microsoft YaHei UI comes with every Windows 10 and 11 (the second font in its file); SimSun is the older one.
static const FontFile& chinese_font(bool bold)
{
    static const FontFile normal = [] {
        const FontFile f = map_font(L"msyh.ttc");
        return f.data ? f : map_font(L"simsun.ttc");
    }();
    static const FontFile heavy = [] {
        const FontFile f = map_font(L"msyhbd.ttc");
        return f.data ? f : normal;
    }();
    return bold ? heavy : normal;
}

bool has_chinese() { return chinese_font(false).data; }

static ImVector<ImWchar> g_chinese_ranges;

static void pick_chinese_letters()
{
    std::set<ImWchar> letters;
    const auto add = [&](const std::string& utf8) {
        std::wstring w(utf8.size(), L'\0');
        w.resize(MultiByteToWideChar(CP_UTF8, 0, utf8.data(), (int)utf8.size(), w.data(), (int)w.size()));
        for (const wchar_t c : w) {
            if (c > 0xFF && !in_ranges(k_ranges, c)) {
                letters.insert((ImWchar)c);
            }
        }
    };
    add("简体中文语言"); // the language switch shows them in every language
    g_with_chinese = lang::chinese;
    if (lang::chinese) {
        add(lang::zh_letters());
        letters.insert(g_extra.begin(), g_extra.end()); // names in the same face as the texts
    }
    g_chinese_ranges.clear();
    for (const ImWchar c : letters) {
        g_chinese_ranges.push_back(c);
        g_chinese_ranges.push_back(c);
    }
    g_chinese_ranges.push_back(0);
}

static void add_chinese(float px, bool bold = false)
{
    const FontFile& f = chinese_font(bold);
    if (!f.data) {
        return;
    }
    ImFontConfig cfg;
    cfg.MergeMode = true;
    cfg.FontNo = 1;
    // Added as "owned" and taken back at once: ImGui would copy the 20 MB for each size, and it must not free the mapped file.
    ImFontAtlas* atlas = ImGui::GetIO().Fonts;
    atlas->AddFontFromMemoryTTF(f.data, (int)f.size, px, &cfg, g_chinese_ranges.Data);
    atlas->Sources.back().FontDataOwnedByAtlas = false;
}

// The extra letters, from the first Windows font that has them. The files are read once and kept: they are large.
static void add_extra(float px)
{
    if (g_extra.empty()) {
        return;
    }
    static std::map<std::string, std::string> files;
    wchar_t windir[MAX_PATH];
    GetWindowsDirectoryW(windir, MAX_PATH);
    const auto any = [](unsigned a, unsigned b) {
        const auto it = g_extra.lower_bound((ImWchar)a);
        return it != g_extra.end() && *it <= b;
    };
    const bool han = any(0x2E80, 0x9FFF) || any(0xF900, 0xFFEF);
    std::vector<const char*> names { "pala.ttf", "segoeui.ttf", "seguisym.ttf" };
    if (han) {
        names.insert(names.end(), { "YuGothR.ttc", "msgothic.ttc", "msyh.ttc" });
    }
    if (any(0x1100, 0x11FF) || any(0xAC00, 0xD7FF)) {
        names.push_back("malgun.ttf");
    }
    for (const char* name : names) {
        auto& bytes = files[name];
        if (bytes.empty()) {
            std::ifstream in(std::wstring(windir) + L"\\Fonts\\" + std::wstring(name, name + strlen(name)), std::ios::binary);
            bytes.assign((std::istreambuf_iterator<char>(in)), {});
        }
        if (bytes.empty()) {
            continue;
        }
        ImFontConfig cfg;
        cfg.MergeMode = true;
        cfg.FontDataOwnedByAtlas = false;
        ImGui::GetIO().Fonts->AddFontFromMemoryTTF(bytes.data(), (int)bytes.size(), px, &cfg, g_extra_ranges.Data);
    }
}

// Palatino Linotype (ships with Windows) is the readable serif for lists, tables and body text, close in spirit to the
// game's own text face; Segoe fills any glyph it lacks (arrows). Falls back to Segoe when Palatino is missing.
static ImFont* add_serif(float px, const ImWchar* ranges, bool bold = false)
{
    ImFont* f = add_font(bold ? "palab.ttf" : "pala.ttf", px, ranges);
    if (!f) {
        return bold ? add_font("seguisb.ttf", px, ranges) : add_body(px, ranges);
    }
    add_body(px * 0.95f, ranges, true);
    add_chinese(px * k_chinese_size, bold);
    add_extra(px * 0.95f);
    return f;
}

// The display serif lives in the exe; Segoe is merged in for any glyph it lacks.
static ImFont* add_display(float px, const ImWchar* ranges)
{
    HRSRC res = FindResourceW(nullptr, MAKEINTRESOURCEW(kDisplayFontResource), MAKEINTRESOURCEW(10)); // RT_RCDATA
    HGLOBAL data = res ? LoadResource(nullptr, res) : nullptr;
    void* bytes = data ? LockResource(data) : nullptr;
    if (!bytes) {
        return add_font("seguisb.ttf", px, ranges);
    }
    ImFontConfig cfg;
    cfg.FontDataOwnedByAtlas = false; // resource memory, not the heap
    ImFont* f = ImGui::GetIO().Fonts->AddFontFromMemoryTTF(bytes, (int)SizeofResource(nullptr, res), px, &cfg, ranges);
    add_body(px * 0.9f, ranges, true);
    add_chinese(px * k_chinese_size);
    return f;
}

void load_fonts(float scale)
{
    const ImWchar* ranges = k_ranges;
    g_outdated = false;
    g_extra_ranges.clear();
    for (const ImWchar c : g_extra) {
        g_extra_ranges.push_back(c);
        g_extra_ranges.push_back(c);
    }
    g_extra_ranges.push_back(0);
    pick_chinese_letters();
    if (!add_serif(19.0f * scale, ranges)) {
        ImGui::GetIO().Fonts->AddFontDefault();
    }
    g_title = add_serif(21.0f * scale, ranges, true);
    g_value = add_display(20.0f * scale, ranges);
    g_small = add_serif(16.5f * scale, ranges);
    g_page = add_display(34.0f * scale, ranges);
    g_brand = add_display(24.0f * scale, ranges);
}

ImFont* title_font()
{
    return g_title ? g_title : ImGui::GetFont();
}

ImFont* value_font()
{
    return g_value ? g_value : ImGui::GetFont();
}

ImFont* page_font()
{
    return g_page ? g_page : title_font();
}

ImFont* brand_font()
{
    return g_brand ? g_brand : title_font();
}

ImFont* small_font()
{
    return g_small ? g_small : ImGui::GetFont();
}

float small_drop()
{
    const ImFont *const big = ImGui::GetFont(), *const sf = small_font();
    return std::round(big->Ascent * ImGui::GetFontSize() / big->FontSize) - std::round(sf->Ascent);
}

} // namespace ui
