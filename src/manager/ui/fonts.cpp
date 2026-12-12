#include "theme.h"

#include <cstring>
#include <windows.h>

// Fonts: Segoe UI from the system for work text, the embedded display serif for titles and pane values.
namespace ui {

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

// Palatino Linotype (ships with Windows) is the readable serif for lists, tables and body text, close in spirit to the
// game's own text face; Segoe fills any glyph it lacks (arrows). Falls back to Segoe when Palatino is missing.
static ImFont* add_serif(float px, const ImWchar* ranges, bool bold = false)
{
    ImFont* f = add_font(bold ? "palab.ttf" : "pala.ttf", px, ranges);
    if (!f) {
        return bold ? add_font("seguisb.ttf", px, ranges) : add_body(px, ranges);
    }
    add_body(px * 0.95f, ranges, true);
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
    return f;
}

void load_fonts(float scale)
{
    // Latin-1, Turkish ğ Ğ ı İ ş Ş, bullet/ellipsis, arrows.
    static const ImWchar ranges[] = { 0x0020, 0x00FF, 0x011E, 0x011F, 0x0130, 0x0131, 0x015E, 0x015F,
        0x2013, 0x2014, 0x2022, 0x2022, 0x2026, 0x2026, 0x2190, 0x2193, 0 };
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

} // namespace ui
