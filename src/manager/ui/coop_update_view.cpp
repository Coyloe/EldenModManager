// Seamless Co-op updates on the "Co-op" tab: the check at start, the card and the install, both off the window thread.
#include "lang.h"
#include "app_state.h"
#include "manager/core/coop_update.h"
#include "settings.h"
#include "theme.h"

#include <algorithm>
#include <chrono>
#include <future>
#include <imgui.h>

namespace {

struct Reply {
    std::optional<mgr::CoopRelease> release; // a check's answer
    std::string error;
    bool installed = false; // an install's answer
};
mgr::CoopProgress g_progress; // before g_job: the job still uses it while g_job's destructor waits
std::future<Reply> g_job;
double g_speed = 0, g_sample_at = 0; // bytes per second, measured once a second
uint64_t g_sample_bytes = 0;
bool g_installing = false, g_start_after = false, g_checked_once = false;
std::optional<mgr::CoopRelease> g_latest;
mgr::CoopInstalled g_have;
std::string g_status;
bool g_status_bad = false;

void say(const std::string& status, bool bad = false)
{
    g_status = status;
    g_status_bad = bad;
}

void start_check()
{
    if (g_job.valid()) {
        return;
    }
    say(tx("Kontrol ediliyor…", "Checking…"));
    g_job = std::async(std::launch::async, [] {
        Reply r;
        r.release = mgr::fetch_coop_release(r.error);
        return r;
    });
}

void start_install(bool start_after)
{
    if (g_job.valid() || !g_latest) {
        return;
    }
    const std::string unsaved = coop_store(); // what is on screen is what the new version gets
    if (!unsaved.empty()) {
        say(unsaved, true);
        return;
    }
    g_installing = true;
    g_start_after = start_after;
    say("");
    g_progress.stage = mgr::CoopProgress::Download;
    g_progress.bytes = 0;
    g_speed = 0;
    g_sample_bytes = 0;
    g_sample_at = ImGui::GetTime();
    g_job = std::async(std::launch::async, [release = *g_latest, game = *g.game_dir, data = g.library_file.parent_path()] {
        Reply r;
        r.installed = true;
        std::error_code ec;
        const fs::path zip = fs::temp_directory_path(ec) / L"elden_coop_update.zip";
        r.error = mgr::download_coop_release(release, zip, &g_progress);
        if (r.error.empty() && mgr::is_game_running()) {
            r.error = tx("Oyun açıkken güncellenemez. Oyunu kapatıp tekrar dene.", "Cannot update while the game is running. Close the game and try again.");
        }
        if (r.error.empty()) {
            r.error = mgr::install_coop_zip(game, zip, release.tag, data / L"coop_backup", &g_progress);
        }
        fs::remove(zip, ec);
        return r;
    });
}

std::string date_text(long long unix)
{
    const unsigned long long v = (unsigned long long)(unix + 11644473600LL) * 10000000ULL;
    const FILETIME ft { (DWORD)v, (DWORD)(v >> 32) };
    SYSTEMTIME t {};
    FileTimeToSystemTime(&ft, &t);
    char text[16];
    snprintf(text, sizeof text, "%02u.%02u.%04u", t.wDay, t.wMonth, t.wYear);
    return text;
}

// "İndiriliyor  %42 · 3,3 / 7,8 MB · 26 KB/sn" over a bar; after the download, the install's steps.
void draw_progress()
{
    const double now = ImGui::GetTime();
    const uint64_t bytes = g_progress.bytes;
    if (now - g_sample_at >= 1.0) {
        g_speed = (double)(bytes - g_sample_bytes) / (now - g_sample_at);
        g_sample_bytes = bytes;
        g_sample_at = now;
    }
    float done = 0;
    char text[160];
    const int stage = g_progress.stage;
    if (stage == mgr::CoopProgress::Download) {
        const double total = g_latest ? (double)g_latest->size : 0;
        done = total > 0 ? (float)(bytes / total) : 0;
        if (!bytes) {
            snprintf(text, sizeof text, tx("GitHub'a bağlanılıyor…", "Connecting to GitHub…"));
        } else {
            snprintf(text, sizeof text, tx("İndiriliyor  %%%d  ·  %.1f / %.1f MB  ·  %.0f KB/sn", "Downloading  %d%%  ·  %.1f / %.1f MB  ·  %.0f KB/s"), (int)(done * 100), bytes / 1048576.0,
                total / 1048576.0, g_speed / 1024.0);
        }
    } else {
        const char* const steps[] = { tx("dosyalar çıkarılıyor", "extracting files"), tx("eski sürüm yedekleniyor", "backing up the old version"), tx("yeni sürüm kopyalanıyor", "copying the new version") };
        const int step = std::clamp(stage - mgr::CoopProgress::Unpack, 0, 2);
        done = (step + 0.5f) / 3.0f; // the steps have no inner measure: each counts as a third
        snprintf(text, sizeof text, tx("Mod kuruluyor: %s  %%%d", "Installing the mod: %s  %d%%"), steps[step], (int)(done * 100));
    }
    ImGui::TextUnformatted(text);
    ImGui::PushStyleColor(ImGuiCol_PlotHistogram, ui::col::accent);
    ImGui::ProgressBar(done, ImVec2(-FLT_MIN, ImGui::GetFontSize() * 0.6f), "");
    ImGui::PopStyleColor();
}

} // namespace

void coop_update_shutdown() { g_progress.cancel = true; } // closing must not wait for a slow download

bool coop_updating() { return g_job.valid() && g_installing; }

bool coop_has_update() { return g_latest && mgr::coop_update_available(g_have, *g_latest); }

void coop_update_poll()
{
    if (!g.game_dir) {
        return;
    }
    static double next = 0;
    if (ImGui::GetTime() >= next) {
        g_have = mgr::coop_installed_version(*g.game_dir);
        next = ImGui::GetTime() + 2.0;
    }
    if (!g_checked_once) {
        g_checked_once = true; // once per start, quietly
        if (g.coop_check && mgr::coop_installed(*g.game_dir)) {
            start_check();
        }
    }
    if (!g_job.valid() || g_job.wait_for(std::chrono::seconds(0)) != std::future_status::ready) {
        return;
    }
    const Reply r = g_job.get();
    g_installing = false;
    g_have = mgr::coop_installed_version(*g.game_dir);
    if (r.installed) {
        coop_reload();
        if (r.error.empty()) {
            say(tx("Güncellendi: ", "Updated: ") + g_have.tag + tx(". Şifren ve ayarların korundu.", ". Your password and settings were kept."));
            g.message = tx("Seamless Co-op güncellendi: ", "Seamless Co-op updated: ") + g_have.tag + ".";
            if (g_start_after) {
                launch_coop_clicked();
            }
        } else {
            say(r.error, true);
            g.message = r.error;
        }
    } else if (!r.release) {
        say(r.error, true);
    } else {
        g_latest = r.release;
        if (coop_has_update()) {
            say(tx("Yeni sürüm var: ", "New version available: ") + g_latest->tag + tx(". Arkadaşlarınla aynı sürümde olmalısınız.", ". You and your friends need the same version."));
            g.message = tx("Seamless Co-op güncellemesi var: ", "Seamless Co-op update available: ") + g_latest->tag + tx(". Co-op sekmesinden kurabilirsin.", ". You can install it from the Co-op tab.");
        } else {
            say(tx("Güncel.", "Up to date."));
        }
    }
}

void draw_coop_update_card()
{
    begin_setting("coop_update", tx("Co-op güncellemesi", "Co-op update"),
        tx("Yapımcının GitHub sayfasından kontrol edilir. Şifren ve ayarların korunur, eski sürümün bir kopyası saklanır.", "Checked on the author's GitHub page. Your password and settings are kept, and a copy of the old version is saved."));
    const std::string have = !g_have.tag.empty() ? g_have.tag : tx("", "version from ") + date_text(g_have.dll_time) + tx(" tarihli sürüm", "");
    ImGui::TextUnformatted((tx("Kurulu: ", "Installed: ") + have + (g_latest ? tx("     Son sürüm: ", "     Latest: ") + g_latest->tag : "")).c_str());
    if (!g_status.empty()) {
        ImGui::PushStyleColor(ImGuiCol_Text, g_status_bad ? ui::col::red : coop_has_update() ? ui::col::accent : ui::col::text2);
        ImGui::TextWrapped("%s", g_status.c_str());
        ImGui::PopStyleColor();
    }
    if (g_job.valid() && g_installing) {
        draw_progress();
    }
    const bool idle = !g_job.valid();
    const bool can_install = idle && !g.running && !launch_waiting();
    if (coop_has_update()) {
        if (ui::primary_button(tx("Güncelle ve co-op ile başlat", "Update and start with co-op"), can_install)) {
            start_install(true);
        }
        ImGui::SameLine();
        if (ui::button(tx("Sadece güncelle", "Update only"), can_install)) {
            start_install(false);
        }
        ImGui::SameLine();
    } else if (g_latest) {
        if (ui::button(tx("Yeniden indir ve kur", "Download and reinstall"), can_install)) {
            start_install(false);
        }
        ImGui::SameLine();
    }
    if (ui::button(tx("Şimdi kontrol et", "Check now"), idle)) {
        start_check();
    }
    if (g.running) {
        ui::text2(tx("Güncellemek için önce oyunu kapat.", "Close the game first to update."));
    }
    const float y = ImGui::GetCursorPosY();
    if (ui::toggle("coop_check", g.coop_check)) {
        g.coop_check = !g.coop_check;
        save_settings();
    }
    ImGui::SameLine();
    ImGui::SetCursorPosY(y + (ImGui::GetFrameHeight() * 0.82f - ImGui::GetTextLineHeight()) * 0.5f);
    ImGui::TextUnformatted(tx("Program açılınca güncelleme ara", "Check for updates when the program opens"));
    ui::end_card();
}

void coop_update_forget_status()
{
    g_status.clear();
}
