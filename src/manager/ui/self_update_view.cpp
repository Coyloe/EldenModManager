// Manager update check: the newest release of the manager's own GitHub repository is compared with this build.
// Only the release page is opened: replacing a running program by itself is not attempted.
#include "app_state.h"
#include "manager/core/updates.h"
#include "settings.h"
#include "theme.h"

#include <future>
#include <imgui.h>
#include <mutex>
#include <shellapi.h>

namespace {

std::mutex g_mutex;
std::future<void> g_job;
bool g_busy = false, g_started = false, g_new_reply = false;
std::string g_latest, g_error; // written by the worker, under g_mutex
std::string g_seen;             // the newest tag as the window thread has taken it in
std::string g_status;
bool g_status_bad = false;
char g_input[160] = "";
bool g_input_loaded = false;

void start_check()
{
    if (g_busy || g.update_repo.empty()) {
        return;
    }
    g_busy = true;
    g_status = "Kontrol ediliyor…";
    g_status_bad = false;
    g_job = std::async(std::launch::async, [repo = g.update_repo] {
        std::string err;
        const std::string tag = mgr::fetch_latest_tag(repo, err);
        std::lock_guard<std::mutex> lock(g_mutex);
        g_latest = tag;
        g_error = err;
        g_new_reply = true;
    });
}

} // namespace

void self_update_poll()
{
    if (!g_started && !g.update_repo.empty() && g.game_dir) { // once per start, quietly
        g_started = true;
        start_check();
    }
    std::lock_guard<std::mutex> lock(g_mutex);
    if (!g_new_reply) {
        return;
    }
    g_new_reply = false;
    g_busy = false;
    g_seen = g_latest;
    if (g_latest.empty()) {
        g_status = g_error;
        g_status_bad = true;
    } else if (mgr::tag_is_newer(g_seen, mgr::k_manager_version)) {
        g_status = "Yeni sürüm var: " + g_seen + " (sende " + mgr::k_manager_version + ").";
        g_status_bad = false;
        g.message = "Yeni yönetici sürümü var: " + g_seen + ". Ayarlar'dan indirme sayfasını açabilirsin.";
    } else {
        g_status = "Güncel (" + std::string(mgr::k_manager_version) + ").";
        g_status_bad = false;
    }
}

void draw_settings_self_update()
{
    if (!g_input_loaded) {
        snprintf(g_input, sizeof g_input, "%s", g.update_repo.c_str());
        g_input_loaded = true;
    }
    begin_setting("set_self_update", "Yönetici güncellemesi",
        "Bu programın yayınlandığı GitHub deposunu yaz (sahip/depo ya da bağlantı). Başlangıçta yeni sürüm varsa haber verilir; "
        "kurulum otomatik yapılmaz, indirme sayfası açılır.");
    ImGui::SetNextItemWidth(-FLT_MIN);
    ImGui::InputTextWithHint("##update_repo", "ör. kullanici/EldenModManager", g_input, sizeof g_input);
    if (ImGui::IsItemDeactivatedAfterEdit()) {
        g.update_repo = mgr::parse_github_repo(g_input);
        snprintf(g_input, sizeof g_input, "%s", g.update_repo.c_str());
        g_status.clear();
        save_settings();
    }
    if (ui::button("Şimdi kontrol et", !g_busy && !g.update_repo.empty())) {
        start_check();
    }
    const bool newer = !g_seen.empty() && mgr::tag_is_newer(g_seen, mgr::k_manager_version);
    if (newer) {
        ImGui::SameLine();
        if (ui::primary_button("İndirme sayfasını aç")) {
            const std::wstring url = L"https://github.com/" + std::wstring(g.update_repo.begin(), g.update_repo.end()) + L"/releases/latest";
            ShellExecuteW(g.hwnd, L"open", url.c_str(), nullptr, nullptr, SW_SHOWNORMAL);
        }
    }
    if (!g_status.empty()) {
        ImGui::PushStyleColor(ImGuiCol_Text, g_status_bad ? ui::col::red : ui::col::text2);
        ImGui::TextWrapped("%s", g_status.c_str());
        ImGui::PopStyleColor();
    }
    ui::end_card();
}
