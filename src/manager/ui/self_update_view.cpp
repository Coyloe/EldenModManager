// Manager update check: the newest release of the manager's own GitHub repository is compared with this build.
// Only the release page is opened: replacing a running program by itself is not attempted.
#include "manager/lang.h"
#include "app_state.h"
#include "manager/core/updates.h"
#include "rs_bridge.h"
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
std::string g_latest, g_error, g_asked; // written by the worker, under g_mutex
std::string g_seen;             // the newest tag as the window thread has taken it in
std::string g_status;
bool g_status_bad = false;

void start_check()
{
    if (g_busy || g.update_repo.empty()) {
        return;
    }
    g_busy = true;
    g_status = tx("Kontrol ediliyor…", "Checking…");
    g_status_bad = false;
    g_job = std::async(std::launch::async, [repo = g.update_repo] {
        std::string err;
        const std::string tag = mgr::fetch_latest_tag(repo, err);
        std::lock_guard<std::mutex> lock(g_mutex);
        g_latest = tag;
        g_asked = repo;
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
    std::unique_lock<std::mutex> lock(g_mutex);
    if (!g_new_reply) {
        return;
    }
    g_new_reply = false;
    g_busy = false;
    if (g_asked != g.update_repo) { // another repository was typed while it ran: ask about that one
        lock.unlock();
        g_status.clear();
        start_check();
        return;
    }
    g_seen = g_latest;
    if (g_latest.empty()) {
        g_status = g_error;
        g_status_bad = true;
    } else if (mgr::tag_is_newer(g_seen, mgr::k_manager_version)) {
        g_status = tx("Yeni sürüm var: ", "New version available: ") + g_seen + tx(" (sende ", " (you have ") + mgr::k_manager_version + ").";
        g_status_bad = false;
        g.message = tx("Elden Mod Manager'ın yeni sürümü var: ", "New version of Elden Mod Manager: ") + g_seen + tx(". Ayarlar'dan indirme sayfasını açabilirsin.", ". You can open the download page from Settings.");
    } else {
        g_status = tx("Güncel (", "Up to date (") + std::string(mgr::k_manager_version) + ").";
        g_status_bad = false;
    }
}

void draw_settings_self_update()
{
    emm_draw_settings_self_update();
}

extern "C" {

void emm_self_update_state(EmmSelfUpdate* out)
{
    *out = { g.update_repo.c_str(), g_status.c_str(), g_busy, !g_seen.empty() && mgr::tag_is_newer(g_seen, mgr::k_manager_version), g_status_bad };
}

void emm_self_update_set_repo(const char* typed)
{
    const std::string repo = mgr::parse_github_repo(typed);
    if (repo.empty() && std::string_view(typed).find_first_not_of(" \t") != std::string_view::npos) { // a typing mistake does not clear the setting
        g_status = tx("GitHub bağlantısı gibi görünmüyor; değişmedi.", "This does not look like a GitHub link; nothing changed.");
        g_status_bad = true;
        return;
    }
    if (repo != g.update_repo) {
        g_seen.clear(); // the old repository's answer
    }
    g.update_repo = repo;
    g_status.clear();
    save_settings();
}

void emm_self_update_check(void) { start_check(); }

void emm_self_update_open_page(void)
{
    const std::wstring url = L"https://github.com/" + std::wstring(g.update_repo.begin(), g.update_repo.end()) + L"/releases/latest";
    ShellExecuteW(g.hwnd, L"open", url.c_str(), nullptr, nullptr, SW_SHOWNORMAL);
}

} // extern "C"

void self_update_forget_status()
{
    g_status.clear();
}
