// EldenModManager-Setup.exe: installs, updates and (as uninstall.exe /uninstall) removes the manager. The manager files
// ride along as RCDATA resources (setup.rc); the window uses the manager's own host and theme.
#include "manager/lang.h"
#include "manager_version.h"
#include "manager/ui/host.h"
#include "manager/ui/theme.h"
#include "setup/setup_core.h"
#include "manager/core/nexus.h"

#include <fstream>
#include <imgui.h>
#include <shellapi.h>

namespace {

enum class Step { Ask, Done };
HWND g_hwnd;
bool g_uninstall;
Step g_step = Step::Ask;
fs::path g_dir;
fs::path g_self;
bool g_desktop = true, g_start_menu = true;
std::string g_error;

std::string u8(const std::wstring& w)
{
    std::string s(WideCharToMultiByte(CP_UTF8, 0, w.c_str(), (int)w.size(), nullptr, 0, nullptr, nullptr), '\0');
    WideCharToMultiByte(CP_UTF8, 0, w.c_str(), (int)w.size(), s.data(), (int)s.size(), nullptr, nullptr);
    return s;
}

// Resource ids 101.. follow setup::k_files (setup.rc); uninstall.exe is this exe itself.
setup::File resource_file(int id, const wchar_t* name)
{
    HRSRC r = FindResourceW(nullptr, MAKEINTRESOURCEW(id), RT_RCDATA);
    HGLOBAL h = r ? LoadResource(nullptr, r) : nullptr;
    return { name, h ? LockResource(h) : nullptr, r ? SizeofResource(nullptr, r) : 0 };
}

bool installed()
{
    return GetFileAttributesW((g_dir / L"EldenModManager.exe").c_str()) != INVALID_FILE_ATTRIBUTES;
}

void install()
{
    std::ifstream f(g_self, std::ios::binary | std::ios::ate);
    std::vector<char> self((size_t)f.tellg());
    f.seekg(0).read(self.data(), (std::streamsize)self.size());

    std::vector<setup::File> files;
    uint64_t total = self.size();
    for (int i = 0; i < 4; ++i) {
        files.push_back(resource_file(101 + i, setup::k_files[i]));
        total += files.back().size;
        if (!files.back().data) {
            g_error = tx("Kurulum dosyası eksik ya da bozuk; yeniden indir.", "The setup file is incomplete or damaged; download it again.");
            return;
        }
    }
    files.push_back({ setup::k_files[4], self.data(), self.size() });
    if (g_error = setup::install_files(g_dir, files); !g_error.empty()) {
        return;
    }
    const fs::path exe = g_dir / L"EldenModManager.exe";
    if ((g_desktop && !setup::create_shortcut(setup::desktop_shortcut(), exe))
        || (g_start_menu && !setup::create_shortcut(setup::start_menu_shortcut(), exe))) {
        g_error = tx("Dosyalar kuruldu ama kısayol oluşturulamadı.", "The files were installed but the shortcut could not be created.");
    }
    if (!setup::register_uninstall(g_dir, MANAGER_VERSION_STR, total)) {
        g_error = tx("Dosyalar kuruldu ama Uygulamalar listesine eklenemedi.", "The files were installed but could not be added to the Apps list.");
    }
    g_step = Step::Done;
}

void uninstall()
{
    // A running exe cannot be deleted but can be moved: uninstall.exe steps out to %TEMP%, which Windows cleans up.
    const bool self_inside = g_self.parent_path() == g_dir;
    std::vector<std::wstring> names;
    for (const wchar_t* n : setup::k_files) {
        if (!(self_inside && std::wstring(n) == L"uninstall.exe")) {
            names.push_back(n);
        }
    }
    if (g_error = setup::remove_files(g_dir, names); !g_error.empty()) {
        return;
    }
    std::error_code ec;
    if (self_inside) {
        const fs::path away = fs::temp_directory_path(ec) / L"EldenModManager-uninstall.exe";
        DeleteFileW(away.c_str());
        MoveFileExW(g_self.c_str(), away.c_str(), MOVEFILE_REPLACE_EXISTING | MOVEFILE_COPY_ALLOWED);
        if (fs::is_empty(g_dir, ec) && !ec) {
            fs::remove(g_dir, ec);
        }
    }
    DeleteFileW(setup::desktop_shortcut().c_str());
    DeleteFileW(setup::start_menu_shortcut().c_str());
    setup::unregister_uninstall();
    mgr::nxm_give_back(); // Nexus links go back to the program that opened them before
    g_step = Step::Done;
}

void switch_row(const char* id, bool& on, const char* label)
{
    const float y = ImGui::GetCursorPosY();
    if (ui::toggle(id, on)) {
        on = !on;
    }
    ImGui::SameLine();
    ImGui::SetCursorPosY(y + (ImGui::GetFrameHeight() * 0.82f - ImGui::GetTextLineHeight()) * 0.5f);
    ImGui::TextUnformatted(label);
}

void draw_header(const char* subtitle)
{
    ui::app_mark(ImGui::GetFrameHeight() * 1.55f);
    ImGui::SameLine(0, ImGui::GetStyle().ItemSpacing.x * 1.4f);
    ImGui::BeginGroup();
    ImGui::PushFont(ui::title_font());
    ImGui::TextUnformatted("Elden Mod Manager");
    ImGui::PopFont();
    ui::text2(subtitle);
    ImGui::EndGroup();
    ImGui::Dummy(ImVec2(0, ImGui::GetStyle().ItemSpacing.y));
}

// Windows dialogs put their commit buttons bottom-right: start the button row so that `last` ends at the right edge.
void align_right(const char* first, const char* last)
{
    const ImGuiStyle& s = ImGui::GetStyle();
    float w = ImGui::CalcTextSize(last).x + s.FramePadding.x * 2;
    if (first) {
        w += ImGui::CalcTextSize(first).x + s.FramePadding.x * 2 + s.ItemSpacing.x;
    }
    ImGui::SetCursorPosX(ImGui::GetWindowContentRegionMax().x - w);
}

void draw_ask()
{
    const bool update = installed();
    const std::string subtitle = g_uninstall ? std::string(tx("Kaldırma", "Uninstall"))
        : std::string(update ? tx("Güncelleme  ·  sürüm ", "Update  ·  version ") : tx("Kurulum  ·  sürüm ", "Setup  ·  version ")) + MANAGER_VERSION_STR;
    draw_header(subtitle.c_str());
    ui::begin_card("body", ImVec2(0, 0), true);
    ImGui::PushTextWrapPos(0); // the serif runs wider than the old face: sentences wrap inside the card
    if (g_uninstall) {
        ImGui::TextUnformatted(tx("Elden Mod Manager bu bilgisayardan kaldırılsın mı?", "Remove Elden Mod Manager from this computer?"));
        ImGui::Spacing();
        ui::field(tx("Klasör", "Folder"), u8(g_dir.native()));
        ui::text2(tx("Kayıt yedeklerin (%APPDATA%\\EldenModManager) silinmez.", "Your save backups (%APPDATA%\\EldenModManager) are not deleted."));
        ui::text2(tx("Oyun klasörüne kurulan loader ve modlar yerinde kalır.", "The loader and mods installed in the game folder stay where they are."));
    } else {
        ui::field(tx("Kurulacağı yer", "Install location"), u8(g_dir.native()));
        ui::text2(update ? tx("Ayarların ve modların korunur; yalnızca program dosyaları yenilenir.", "Your settings and mods are kept; only the program files are replaced.")
                         : tx("Yalnızca senin hesabın için kurulur, yönetici izni gerekmez.", "Installs for your account only, no administrator rights needed."));
        ImGui::Spacing();
        switch_row("desktop", g_desktop, tx("Masaüstüne kısayol", "Desktop shortcut"));
        switch_row("start", g_start_menu, tx("Başlat menüsüne ekle", "Add to Start menu"));
    }
    ImGui::PopTextWrapPos();
    ui::end_card();

    if (!g_error.empty()) {
        ImGui::PushStyleColor(ImGuiCol_Text, ImGui::ColorConvertU32ToFloat4(ui::col::red));
        ImGui::TextWrapped("%s", g_error.c_str());
        ImGui::PopStyleColor();
    }
    ImGui::Spacing();
    const char* commit = g_uninstall ? tx("Kaldır", "Remove") : update ? tx("Güncelle", "Update") : tx("Kur", "Install");
    align_right(commit, tx("Vazgeç", "Cancel"));
    if (g_uninstall ? ui::danger_button(commit) : ui::primary_button(commit)) {
        g_error.clear();
        g_uninstall ? uninstall() : install();
    }
    ImGui::SameLine();
    if (ui::button(tx("Vazgeç", "Cancel"))) {
        PostMessageW(g_hwnd, WM_CLOSE, 0, 0);
    }
}

void draw_done()
{
    draw_header(g_uninstall ? tx("Kaldırma", "Uninstall") : tx("Kurulum", "Setup"));
    ui::begin_card("done", ImVec2(0, 0), true);
    ui::dot(ui::Tone::Green);
    ImGui::SameLine();
    ImGui::PushFont(ui::value_font());
    ImGui::TextUnformatted(g_uninstall ? tx("Kaldırıldı", "Removed") : tx("Kuruldu", "Installed"));
    ImGui::PopFont();
    ImGui::PushTextWrapPos(0);
    ui::text2(g_uninstall ? tx("Elden Mod Manager kaldırıldı. Kayıt yedeklerin yerinde duruyor.", "Elden Mod Manager was removed. Your save backups are still there.")
              : g_desktop ? tx("Masaüstündeki Elden Mod Manager kısayolundan açabilirsin.", "Open it from the Elden Mod Manager shortcut on your desktop.")
                          : tx("Başlat menüsünden ya da kurulum klasöründen açabilirsin.", "Open it from the Start menu or the install folder."));
    ImGui::PopTextWrapPos();
    if (!g_error.empty()) {
        ImGui::PushStyleColor(ImGuiCol_Text, ImGui::ColorConvertU32ToFloat4(ui::col::orange));
        ImGui::TextWrapped("%s", g_error.c_str());
        ImGui::PopStyleColor();
    }
    ui::end_card();
    ImGui::Spacing();
    align_right(g_uninstall ? nullptr : tx("Elden Mod Manager'ı aç", "Open Elden Mod Manager"), tx("Kapat", "Close"));
    if (!g_uninstall && ui::primary_button(tx("Elden Mod Manager'ı aç", "Open Elden Mod Manager"))) {
        ShellExecuteW(nullptr, L"open", (g_dir / L"EldenModManager.exe").c_str(), nullptr, g_dir.c_str(), SW_SHOWNORMAL);
        PostMessageW(g_hwnd, WM_CLOSE, 0, 0);
    }
    if (!g_uninstall) {
        ImGui::SameLine();
    }
    if (ui::button(tx("Kapat", "Close"))) {
        PostMessageW(g_hwnd, WM_CLOSE, 0, 0);
    }
}

void init(HWND hwnd)
{
    g_hwnd = hwnd;
}

void frame()
{
    ImGui::SetNextWindowPos(ImVec2(0, 0));
    ImGui::SetNextWindowSize(ImGui::GetIO().DisplaySize);
    ImGui::Begin("setup", nullptr, ImGuiWindowFlags_NoDecoration | ImGuiWindowFlags_NoMove | ImGuiWindowFlags_NoSavedSettings
        | ImGuiWindowFlags_NoBringToFrontOnFocus);
    g_step == Step::Ask ? draw_ask() : draw_done();
    ImGui::End();
}

} // namespace

int WINAPI wWinMain(HINSTANCE inst, HINSTANCE, PWSTR, int)
{
    lang::use(lang::system_code());
    int argc = 0;
    wchar_t** argv = CommandLineToArgvW(GetCommandLineW(), &argc);
    for (int i = 1; i < argc; ++i) {
        g_uninstall |= _wcsicmp(argv[i], L"/uninstall") == 0;
    }
    LocalFree(argv);
    wchar_t buf[MAX_PATH * 2];
    GetModuleFileNameW(nullptr, buf, (DWORD)std::size(buf));
    g_self = buf;
    g_dir = setup::default_dir();
    return run_host(inst, { g_uninstall ? tx(L"Elden Mod Manager'ı Kaldır", L"Uninstall Elden Mod Manager") : tx(L"Elden Mod Manager Kurulumu", L"Elden Mod Manager Setup"), 620, 500, false, init, frame });
}
