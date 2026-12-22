// The Nexus edition (EMM_OFFLINE): the program never goes online. Built instead of coop_update_view.cpp,
// self_update_view.cpp and updates_view.cpp; download pages open in the user's browser.
#include "lang.h"
#include "app_state.h"
#include "manager/core/coop_update.h"
#include "manager/core/updates.h"
#include "rs_bridge.h"
#include "settings.h"
#include "theme.h"

#include <imgui.h>
#include <shellapi.h>

namespace {

mgr::Sources g_src;
bool g_loaded = false;

fs::path sources_file()
{
    return g.library_file.empty() ? fs::path() : g.library_file.parent_path() / L"sources.txt";
}

void save_links()
{
    if (const fs::path f = sources_file(); !f.empty()) {
        mgr::save_sources(f, g_src);
    }
}

void open_page(const std::wstring& url)
{
    ShellExecuteW(g.hwnd, L"open", url.c_str(), nullptr, nullptr, SW_SHOWNORMAL);
}

} // namespace

// Seamless Co-op: nothing is checked or downloaded, only its page is offered.
void coop_update_shutdown() { }
bool coop_updating() { return false; }
bool coop_has_update() { return false; }
void coop_update_poll() { }
void coop_update_forget_status() { }

void draw_coop_update_card()
{
    begin_setting("coop_update", tx("Co-op güncellemesi", "Co-op update"),
        tx("Yeni sürümü Nexus sayfasından indirip oyun klasörüne çıkar. Ayar dosyasının üzerine yazılırsa şifreni buraya yeniden yaz.",
            "Download the newest version from its Nexus page and extract it into the game folder. If that overwrites the settings file, type your password here again."));
    if (g.game_dir) {
        const std::string tag = mgr::coop_installed_version(*g.game_dir).tag;
        if (!tag.empty()) {
            ImGui::TextUnformatted((tx("Kurulu: ", "Installed: ") + tag).c_str());
        }
    }
    if (ui::button(tx("İndirme sayfasını aç", "Open download page"))) {
        open_page(L"https://www.nexusmods.com/eldenring/mods/510");
    }
    ui::end_card();
}

// The manager itself is updated through the Nexus page it came from.
void self_update_poll() { }
void self_update_forget_status() { }
void draw_settings_self_update() { }
// The Rust page is linked in but never drawn here; these only satisfy the linker.
extern "C" {
void emm_self_update_state(EmmSelfUpdate* out) { *out = { "", "", false, false, false }; }
void emm_self_update_set_repo(const char*) { }
void emm_self_update_check(void) { }
void emm_self_update_open_page(void) { }
}

// Mod links: kept and opened, never checked.
void updates_poll()
{
    if (!g_loaded) {
        g_loaded = true;
        if (const fs::path f = sources_file(); !f.empty()) {
            g_src = mgr::load_sources(f);
        }
    }
}

bool mod_has_update(const mgr::ModEntry&) { return false; }

void updates_rename_mod(const mgr::ModEntry& m, const std::string& new_name)
{
    mgr::rename_source(g_src, m.kind, m.name, new_name);
    save_links();
}

void updates_remove_mod(const mgr::ModEntry& m)
{
    g_src.erase(mgr::source_key(m.kind, m.name));
    save_links();
}

void updates_forget_status() { }

void draw_update_section(const mgr::ModEntry& m)
{
    const std::string key = mgr::source_key(m.kind, m.name);
    const float u = ImGui::GetFontSize() / 17.0f;
    ImGui::PushID("updates");
    ImGui::PushFont(ui::small_font());
    ui::text2(tx("Güncelleme", "Updates"));
    ImGui::PopFont();
    const auto it = g_src.find(key);
    if (it == g_src.end()) {
        static std::string link_key;
        static char link[200] = "";
        if (link_key != key) { // another mod: its own empty box
            link_key = key;
            link[0] = 0;
        }
        ImGui::SetNextItemWidth(-1);
        ImGui::InputTextWithHint("##link", tx("GitHub bağlantısı (github.com/kullanıcı/mod)", "GitHub link (github.com/user/mod)"), link, sizeof(link));
        const std::string repo = mgr::parse_github_repo(link);
        ImGui::AlignTextToFramePadding(); // the warning beside the button sits on its centre line
        if (ui::button(tx("Bağla", "Link"), !repo.empty())) {
            g_src[key].repo = repo;
            save_links();
            link[0] = 0;
        }
        if (link[0] && repo.empty()) {
            ImGui::SameLine();
            ImGui::PushStyleColor(ImGuiCol_Text, ImGui::ColorConvertU32ToFloat4(ui::col::orange));
            ImGui::TextUnformatted(tx("GitHub bağlantısı gibi görünmüyor", "This does not look like a GitHub link"));
            ImGui::PopStyleColor();
        }
    } else {
        const std::string repo = it->second.repo;
        ImGui::TextUnformatted(repo.c_str());
        if (ui::button(tx("Sayfayı aç", "Open page"))) {
            open_page(L"https://github.com/" + std::wstring(repo.begin(), repo.end()) + L"/releases/latest");
        }
        ImGui::SameLine();
        if (ui::button(tx("Bağlantıyı kaldır", "Remove link"))) {
            g_src.erase(key);
            save_links();
        }
    }
    ImGui::Dummy(ImVec2(0, 2 * u));
    ImGui::PopID();
}
