// The Nexus edition (EMM_OFFLINE): the program never goes online. Built instead of coop_update_view.cpp,
// self_update_view.cpp, nexus_view.cpp and page_view.cpp; download pages open in the user's browser.
#include "manager/lang.h"
#include "app_state.h"
#include "manager/core/coop_update.h"
#include "manager/core/updates.h"
#include "rs_bridge.h"
#include "settings.h"
#include "theme.h"

#include <imgui.h>
#include <shellapi.h>

namespace {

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

// A mod's picture and description come from its page.
void draw_page_card(const mgr::ModEntry&) { }
void release_page_picture() { }
void page_shutdown() { }

// "Mod Manager Download" links need the Nexus API.
bool nexus_link(const std::wstring&) { return true; }
void nexus_poll() { }
void draw_nexus_dialog() { }
bool draw_unfinished_downloads(float) { return false; }
void draw_settings_nexus() { }
void nexus_shutdown() { }
