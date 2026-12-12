#include "lang.h"
#include "app_state.h"
#include "settings.h"
#include "theme.h"
#include "manager/core/mod_backup.h"

#include <imgui.h>
#include <shellapi.h>

#include <atomic>
#include <thread>

namespace {

// One background job at a time (backup or restore): zipping a big mods folder takes seconds and must not freeze the window.
std::atomic<bool> g_busy { false };
std::atomic<bool> g_done { false };
std::string g_result; // written by the worker before g_done is set
bool g_was_restore = false;
std::vector<mgr::ModBackup> g_list;
bool g_list_dirty = true;
std::string g_confirm; // name of the backup whose "Geri yükle" waits for a second click

fs::path backup_dir()
{
    return g.backups_root.parent_path() / L"mod_backups";
}

void start_job(bool restore, fs::path zip)
{
    g_busy = true;
    g_done = false;
    g_was_restore = restore;
    const fs::path game = *g.game_dir, dir = backup_dir();
    std::thread([restore, zip, game, dir] {
        g_result = restore ? mgr::restore_mod_backup(game, zip) : mgr::make_mod_backup(game, dir);
        g_done = true;
    }).detach();
}

std::string size_text(uintmax_t bytes)
{
    char buf[32];
    if (bytes >= 1024ull * 1024 * 1024) {
        snprintf(buf, sizeof buf, "%.1f GB", bytes / 1073741824.0);
    } else {
        snprintf(buf, sizeof buf, "%.1f MB", bytes / 1048576.0);
    }
    return buf;
}

} // namespace

void draw_settings_mod_backup()
{
    if (g_done.exchange(false)) {
        g.message = g_result.empty() ? (g_was_restore ? tx("Modlar yedekten geri yüklendi.", "Mods restored from the backup.") : tx("Mod yedeği alındı.", "Mod backup created.")) : g_result;
        g_busy = false;
        g_list_dirty = true;
        if (g_was_restore && g_result.empty()) {
            rescan_mods();
        }
    }
    if (g_list_dirty) {
        g_list = mgr::list_mod_backups(backup_dir());
        g_list_dirty = false;
    }
    begin_setting("set_mod_backup", tx("Mod yedeği", "Mod backup"),
        tx("Mod klasörünü ve yükleyici ayarını tek bir zip dosyasına toplar. Oyun dosyaları ve kayıtlar dahil değildir. "
        "Geri yüklerken aynı adlı dosyaların üstüne yazılır, yedekte olmayan modlar silinmez.", "Packs the mod folder and loader settings into one zip file. Game files and saves are not included. Restoring overwrites files with the same name; mods that are not in the backup are not deleted."));
    const bool can = !g_busy && !g.running;
    if (ui::button(g_busy ? tx("Çalışıyor…", "Working…") : tx("Modları yedekle", "Back up mods"), can)) {
        start_job(false, {});
    }
    if (g.running) {
        ImGui::SameLine();
        ImGui::TextDisabled(tx("Oyun açıkken kullanılamaz.", "Not available while the game is running."));
    }
    const int shown = (int)std::min<size_t>(g_list.size(), 3);
    for (int i = 0; i < shown; ++i) {
        const mgr::ModBackup& b = g_list[i];
        ImGui::PushID(i);
        ImGui::AlignTextToFramePadding();
        ImGui::Text("%s  ·  %s", b.when.c_str(), size_text(b.size).c_str());
        ImGui::SameLine();
        const bool asking = g_confirm == b.name;
        if (ui::button(asking ? tx("Emin misin? Evet", "Are you sure? Yes") : tx("Geri yükle", "Restore"), can)) {
            if (asking) {
                g_confirm.clear();
                start_job(true, b.file);
            } else {
                g_confirm = b.name;
            }
        }
        ImGui::SameLine();
        if (ui::button(tx("Klasörde göster", "Show in folder"))) {
            const std::wstring arg = L"/select,\"" + b.file.native() + L"\"";
            ShellExecuteW(g.hwnd, L"open", L"explorer.exe", arg.c_str(), nullptr, SW_SHOWNORMAL);
        }
        ImGui::PopID();
    }
    ui::end_card();
}
