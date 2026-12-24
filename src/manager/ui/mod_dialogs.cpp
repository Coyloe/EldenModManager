// "Modlarım" popups: rename a mod, new / rename / delete a folder, delete a mod. Also the saves they share with the list.
#include "manager/lang.h"
#include "mod_dialogs.h"
#include "manager/core/previous.h"
#include "settings.h"
#include "manager/core/profiles.h"
#include "theme.h"

#include <algorithm>
#include <imgui.h>

std::set<std::string> closed_folders;

namespace {

struct Dialog {
    Ask ask = Ask::RenameMod;
    mgr::ModEntry mod {}; // a copy: a rescan replaces g.mods while the popup is open. NewFolder: the mod to put in it
    std::string folder;
    char text[256] {};
    std::string error;
    bool open = false;      // show it this frame
    bool confirmed = false; // carried out next frame, before the 3D view draws (it holds the mod's files and textures)
    bool done = false;      // close it
} g_dialog;

// Carries out the confirmed popup. A name the logic refuses keeps the popup open with the reason.
std::string carry_out()
{
    Dialog& d = g_dialog;
    switch (d.ask) {
    case Ask::RenameMod: {
        if (g.running) {
            return tx("Oyun açıkken değişiklik yapılamaz.", "Changes are not possible while the game is running.");
        }
        release_preview();
        const std::string name = d.text;
        if (std::string error = mgr::rename_mod(*g.game_dir, d.mod, name, g.previews_dir); !error.empty()) {
            return error;
        }
        const bool was_selected = is_selected(d.mod);
        mgr::library_rename_mod(g.library, d.mod, name);
        updates_rename_mod(d.mod, name);
        mgr::rename_previous(*g.game_dir, d.mod.kind, d.mod.name, name);
        save_library();
        const fs::path store = g.library_file.parent_path() / L"profiles.ini";
        if (auto profiles = mgr::load_profiles(store); profiles && !profiles->empty()) { // unreadable: left alone
            mgr::profiles_rename_mod(*profiles, d.mod.kind, d.mod.name, name);
            const bool saved = mgr::save_profiles(*profiles, store);
            reload_profiles();
            if (!saved) {
                g.message = tx("Profiller güncellenemedi: yeniden adlandırılan mod için profilde \"Güncelle\"ye bas.", "Could not update the profiles: press \"Update\" on the profile for the renamed mod.");
            }
        }
        if (was_selected) {
            g.selected = name;
        }
        rescan_mods();
        break;
    }
    case Ask::NewFolder:
        if (std::string error = mgr::create_folder(g.library, d.text); !error.empty()) {
            return error;
        }
        mgr::move_to_folder(g.library, d.mod, g.library.folders.back());
        closed_folders.erase(g.library.folders.back());
        save_library();
        break;
    case Ask::RenameFolder: {
        auto& folders = g.library.folders;
        const size_t i = std::find(folders.begin(), folders.end(), d.folder) - folders.begin();
        if (std::string error = mgr::rename_folder(g.library, d.folder, d.text); !error.empty()) {
            return error;
        }
        if (closed_folders.erase(d.folder)) {
            closed_folders.insert(folders[i]);
        }
        save_library();
        break;
    }
    case Ask::DeleteMod: {
        if (g.running) {
            return tx("Oyun açıkken değişiklik yapılamaz.", "Changes are not possible while the game is running.");
        }
        release_preview();
        const bool was_selected = is_selected(d.mod);
        const bool ok = mgr::remove_mod(*g.game_dir, d.mod, true);
        after_change(ok, tx("Kaldırma", "Removal"));
        if (ok) {
            mgr::remove_preview(g.previews_dir, d.mod.name, true);
            mgr::library_remove_mod(g.library, d.mod);
            updates_remove_mod(d.mod);
            mgr::drop_previous(*g.game_dir, d.mod.kind, d.mod.name, true);
            g.message = d.mod.name + tx(" kaldırıldı.", " removed.");
            save_library();
            if (was_selected) {
                g.selected.clear();
            }
        }
        break;
    }
    case Ask::DeleteFolder:
        mgr::delete_folder(g.library, d.folder);
        closed_folders.erase(d.folder);
        save_library();
        break;
    }
    return {};
}

} // namespace

void ask(Ask what, const mgr::ModEntry& mod, const std::string& folder)
{
    g_dialog = {};
    g_dialog.ask = what;
    g_dialog.mod = mod;
    g_dialog.folder = folder;
    const std::string& start = what == Ask::RenameMod ? g_dialog.mod.name : g_dialog.folder;
    strncpy_s(g_dialog.text, start.c_str(), _TRUNCATE);
    // "Silmeden önce sor" off: deleting a mod counts as confirmed, without the popup.
    g_dialog.confirmed = what == Ask::DeleteMod && !g.confirm_delete;
    g_dialog.open = !g_dialog.confirmed;
}

void save_library()
{
    if (!mgr::save_library(g.library, g.library_file)) {
        g.message = tx("Favoriler ve klasörler kaydedilemedi.", "Could not save favorites and folders.");
    }
}

void after_change(bool ok, const char* what)
{
    g.message = ok ? "" : std::string(what) + tx(" yapılamadı (dosya kilitli veya yazma izni yok).", " failed (file locked or no write permission).");
    rescan_mods();
}

void ask_delete_mod(const mgr::ModEntry& m)
{
    ask(Ask::DeleteMod, m);
}

void apply_mod_dialog()
{
    if (g_dialog.confirmed) {
        g_dialog.confirmed = false;
        g_dialog.error = carry_out();
        g_dialog.done = g_dialog.error.empty();
    }
}

void draw_mod_dialogs()
{
    Dialog& d = g_dialog;
    if (d.open) {
        d.open = false;
        ImGui::OpenPopup("mod_dialog");
    }
    ImGui::SetNextWindowPos(ImGui::GetMainViewport()->GetCenter(), ImGuiCond_Appearing, ImVec2(0.5f, 0.5f));
    ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ui::dialog_padding());
    if (ImGui::BeginPopupModal("mod_dialog", nullptr, ImGuiWindowFlags_AlwaysAutoResize | ImGuiWindowFlags_NoTitleBar)) {
        const float w = ImGui::GetFontSize() * 30;
        bool ok = false;
        if (d.ask == Ask::DeleteMod || d.ask == Ask::DeleteFolder) {
            const bool mod = d.ask == Ask::DeleteMod;
            ui::title(mod ? tx("\"", "Remove \"") + std::string(d.mod.name) + tx("\" kaldırılsın mı?", "\"?") : tx("\"", "Delete the folder \"") + std::string(d.folder) + tx("\" klasörü silinsin mi?", "\"?"), ImGui::GetCursorPosX() + w);
            ImGui::PushTextWrapPos(ImGui::GetCursorPosX() + w);
            ui::text2(mod ? tx("Dosyalar Geri Dönüşüm Kutusu'na taşınır.", "The files will move to the Recycle Bin.") : tx("İçindeki modlar silinmez, yalnızca klasörden çıkar.", "The mods inside are not deleted, they only leave the folder."));
            ImGui::PopTextWrapPos();
            ImGui::Dummy(ImVec2(0, 4));
            ok = ui::danger_button(mod ? tx("Kaldır", "Remove") : tx("Klasörü sil", "Delete folder"), !mod || !g.running);
        } else {
            ui::title(std::string(d.ask == Ask::RenameMod ? tx("Modu yeniden adlandır", "Rename mod")
                          : d.ask == Ask::NewFolder     ? tx("Yeni klasör", "New folder")
                                                        : tx("Klasörü yeniden adlandır", "Rename folder")),
                ImGui::GetCursorPosX() + w);
            if (ImGui::IsWindowAppearing()) {
                ImGui::SetKeyboardFocusHere();
            }
            ImGui::SetNextItemWidth(w);
            ok = ImGui::InputTextWithHint("##name", d.ask == Ask::RenameMod ? tx("Mod adı", "Mod name") : tx("Klasör adı", "Folder name"), d.text, sizeof(d.text),
                ImGuiInputTextFlags_EnterReturnsTrue);
            if (!d.error.empty()) {
                ImGui::PushStyleColor(ImGuiCol_Text, ImGui::ColorConvertU32ToFloat4(ui::col::red));
                ImGui::PushTextWrapPos(ImGui::GetCursorPosX() + w);
                ImGui::TextUnformatted(d.error.c_str());
                ImGui::PopTextWrapPos();
                ImGui::PopStyleColor();
            }
            ImGui::Dummy(ImVec2(0, 4));
            const bool can = d.ask != Ask::RenameMod || !g.running;
            ok = (ui::primary_button(d.ask == Ask::NewFolder ? tx("Oluştur", "Create") : tx("Kaydet", "Save"), can) || ok) && can;
        }
        if (ok) {
            d.confirmed = true;
        }
        ImGui::SameLine();
        if (ui::button(tx("Vazgeç", "Cancel")) || ImGui::IsKeyPressed(ImGuiKey_Escape) || d.done) {
            d.done = false;
            ImGui::CloseCurrentPopup();
        }
        ImGui::EndPopup();
    }
    ImGui::PopStyleVar();
}
