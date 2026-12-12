#include "lang.h"
#include "app_state.h"
#include "settings.h"
#include "theme.h"

#include <imgui.h>
#include <shellapi.h>

namespace {

void open_path(const fs::path& p) // a folder opens itself, a file opens in its program
{
    if ((INT_PTR)ShellExecuteW(g.hwnd, L"open", p.c_str(), nullptr, nullptr, SW_SHOWNORMAL) <= 32) {
        g.message = tx("Açılamadı: ", "Could not open: ") + u8(p.native()) + tx(" (yolu Dosya Gezgini'nden elle açmayı dene).", " (try opening the path by hand in File Explorer).");
    }
}

// A button that stays on the current row while it fits, else starts the next one.
bool wrapped_button(const char* label, bool enabled = true)
{
    const ImGuiStyle& s = ImGui::GetStyle();
    const float right = ImGui::GetCursorScreenPos().x + ImGui::GetContentRegionAvail().x; // read at the start of a row
    const float w = ImGui::CalcTextSize(label).x + s.FramePadding.x * 2;
    const float last = ImGui::GetItemRectMax().x;
    if (last + s.ItemSpacing.x + w <= right) {
        ImGui::SameLine();
    }
    return ui::button(label, enabled);
}

void draw_keep_count()
{
    begin_setting("set_backup_keep", tx("Tutulacak otomatik yedek sayısı", "Automatic backups to keep"),
        tx("Fazlası, bir sonraki otomatik yedekte en eskiden başlayarak Geri Dönüşüm Kutusu'na taşınır. "
        "Elle aldığın yedeklere dokunulmaz.", "Extra ones move to the Recycle Bin, oldest first, at the next automatic backup. Backups you make by hand are not touched."));
    static const int counts[] = { 3, 5, 10, 20 };
    const char* labels[] = { "3", "5", "10", "20" };
    int current = 0; // a hand-edited number in between shows as the choice below it
    for (int i = 1; i < 4; ++i) {
        if (g.backup_keep >= counts[i]) {
            current = i;
        }
    }
    if (ui::segmented("backup_keep", &current, labels, 4)) {
        g.backup_keep = counts[current];
        save_settings();
    }
    ui::end_card();
}

void draw_open_folders()
{
    begin_setting("set_folders", tx("Klasörleri aç", "Open folders"), tx("Oyunun, modların ve yedeklerin durduğu yerler Dosya Gezgini'nde açılır.", "Opens the places where the game, mods and backups are kept in File Explorer."));
    const fs::path log = *g.game_dir / L"mod_loader_log.txt";
    std::error_code ec;
    if (ui::button(tx("Oyun klasörü", "Game folder"))) {
        open_path(*g.game_dir);
    }
    if (wrapped_button(tx("Mod klasörü", "Mod folder"))) {
        open_mods_folder();
    }
    if (wrapped_button(tx("Kayıt yedekleri", "Save backups"), !g.backups_root.empty())) {
        fs::create_directories(g.backups_root, ec);
        open_path(g.backups_root);
    }
    if (wrapped_button(tx("Oyun kayıtları", "Game saves"), fs::is_directory(g.save_root, ec))) {
        open_path(g.save_root);
    }
    if (wrapped_button(tx("Yükleyici günlüğü", "Loader log"), fs::is_regular_file(log, ec))) {
        open_path(log);
    }
    ui::end_card();
}

} // namespace

void draw_settings_backups()
{
    const std::string explanation = tx("Oyunu başlattığında kaydının yedeği alınır; son ", "Your save is backed up when you start the game; the last ")
        + std::to_string(g.backup_keep) + tx(" otomatik yedek saklanır.", " automatic backups are kept.");
    begin_setting("set_backup", tx("Kayıtları otomatik yedekle", "Back up saves automatically"), explanation.c_str());
    const float toggle_h = ImGui::GetFrameHeight() * 0.82f; // sized as ui::toggle
    const float y = ImGui::GetCursorPosY();
    if (ui::toggle("auto_backup", g.auto_backup)) { // the same setting as the switch on "Kayıtlar"
        g.auto_backup = !g.auto_backup;
        save_settings();
    }
    ImGui::SameLine();
    ImGui::SetCursorPosY(y + (toggle_h - ImGui::GetTextLineHeight()) * 0.5f);
    ImGui::TextUnformatted(g.auto_backup ? tx("Açık", "On") : tx("Kapalı", "Off"));
    ui::end_card();

    draw_keep_count();
    draw_open_folders();
}
