#include "manager/lang.h"
#include "app_state.h"
#include "rs_bridge.h"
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

bool mod_restore_running()
{
    return g_busy && !g_done && g_was_restore; // g_done: finished, only not yet shown
}

extern "C" {

void emm_mod_backup_poll(void)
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
}

void emm_mod_backup_state(EmmModBackupState* out)
{
    *out = { g_busy, !g_busy && !g.running, g.running, (int32_t)std::min<size_t>(g_list.size(), 3) };
}

bool emm_mod_backup_row(int32_t index, EmmModBackupRow* out)
{
    static std::string when, size;
    if (index < 0 || (size_t)index >= g_list.size()) {
        return false;
    }
    const mgr::ModBackup& b = g_list[index];
    when = b.when;
    size = size_text(b.size);
    *out = { when.c_str(), size.c_str(), g_confirm == b.name };
    return true;
}

void emm_mod_backup_start(void)
{
    start_job(false, {});
}

// The first click asks, the second one restores.
void emm_mod_backup_restore_click(int32_t index)
{
    if (index < 0 || (size_t)index >= g_list.size()) {
        return;
    }
    const mgr::ModBackup& b = g_list[index];
    if (g_confirm == b.name) {
        g_confirm.clear();
        start_job(true, b.file);
    } else {
        g_confirm = b.name;
    }
}

void emm_mod_backup_show(int32_t index)
{
    if (index >= 0 && (size_t)index < g_list.size()) {
        const std::wstring arg = L"/select,\"" + g_list[index].file.native() + L"\"";
        ShellExecuteW(g.hwnd, L"open", L"explorer.exe", arg.c_str(), nullptr, SW_SHOWNORMAL);
    }
}

} // extern "C"
