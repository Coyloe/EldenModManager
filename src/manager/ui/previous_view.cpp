// "Önceki sürüm": the version an update replaced can come back; the one it takes the place of is kept in turn.
#include "manager/lang.h"
#include "app_state.h"
#include "manager/core/previous.h"
#include "theme.h"

#include <imgui.h>

namespace {

// Reading the store measures the kept files: once per mod and rescan, not every frame.
std::map<std::string, std::optional<mgr::PreviousVersion>> g_seen;
struct Dialog {
    bool open = false;
    mgr::ModEntry mod;
    mgr::PreviousVersion kept;
    std::string error;
} g_dialog;

const std::optional<mgr::PreviousVersion>& kept_of(const mgr::ModEntry& m)
{
    const std::string key = std::to_string((int)m.kind) + m.name;
    auto it = g_seen.find(key);
    if (it == g_seen.end()) {
        it = g_seen.emplace(key, g.game_dir ? mgr::previous_version(*g.game_dir, m.kind, m.name) : std::nullopt).first;
    }
    return it->second;
}

std::string size_text(uint64_t bytes)
{
    char buf[32];
    if (bytes < 1024 * 1024) {
        snprintf(buf, sizeof(buf), "%.0f KB", std::max(1.0, bytes / 1024.0));
    } else {
        snprintf(buf, sizeof(buf), bytes < 10 * 1024 * 1024 ? "%.1f MB" : "%.0f MB", bytes / 1048576.0);
    }
    return buf;
}

} // namespace

void previous_forget() { g_seen.clear(); }

bool draw_previous_button(const mgr::ModEntry& m)
{
    const auto& kept = kept_of(m);
    if (!kept) {
        return false;
    }
    ImGui::SameLine();
    if (ui::button(tx("Önceki sürüm", "Previous version"), !g.running)) {
        g_dialog = { true, m, *kept, {} };
    }
    return true;
}

void draw_previous_dialog()
{
    Dialog& d = g_dialog;
    if (d.open) {
        d.open = false;
        ImGui::OpenPopup("previous_version");
    }
    ImGui::SetNextWindowPos(ImGui::GetMainViewport()->GetCenter(), ImGuiCond_Appearing, ImVec2(0.5f, 0.5f));
    ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ui::dialog_padding());
    if (ImGui::BeginPopupModal("previous_version", nullptr, ImGuiWindowFlags_AlwaysAutoResize | ImGuiWindowFlags_NoTitleBar)) {
        const float w = ImGui::GetFontSize() * 30;
        ui::title(tx("Önceki sürüme dönülsün mü?", "Go back to the previous version?"), ImGui::GetCursorPosX() + w);
        ImGui::PushTextWrapPos(ImGui::GetCursorPosX() + w);
        ImGui::TextUnformatted(shown_name(d.mod).c_str());
        const std::string now = mod_version(d.mod);
        std::string line = d.kept.version.empty() ? std::string(tx("Saklanan sürüm: ", "Kept version: ")) : tx("Saklanan sürüm: ", "Kept version: ") + d.kept.version + "  ·  ";
        line += d.kept.when + "  ·  " + size_text(d.kept.bytes);
        ui::text2(line.c_str());
        if (!now.empty()) {
            ui::text2((tx("Şimdi kurulu: ", "Installed now: ") + now).c_str());
        }
        ui::text2(tx("Şimdiki sürüm silinmez, onun yerine saklanır; istersen geri dönersin.", "The version you have now is not deleted: it is kept in its place, so you can switch back."));
        if (!d.error.empty()) {
            ImGui::PushStyleColor(ImGuiCol_Text, ImGui::ColorConvertU32ToFloat4(ui::col::red));
            ImGui::TextUnformatted(d.error.c_str());
            ImGui::PopStyleColor();
        }
        ImGui::PopTextWrapPos();
        ImGui::Dummy(ImVec2(0, 4));
        const bool can = !g.running && g.game_dir;
        if (ui::primary_button(tx("Geri dön", "Go back"), can)) {
            release_preview();
            d.error = mgr::swap_previous(*g.game_dir, d.mod.kind, d.mod.name, now);
            if (d.error.empty()) {
                updates_swap_version(d.mod, d.kept.version);
                rescan_mods();
                g.message = shown_name(d.mod) + (d.kept.version.empty() ? std::string(tx(": önceki sürüme dönüldü.", ": back to the previous version.")) : tx(": şu sürüme dönüldü: ", ": back to version ") + d.kept.version + ".");
                ImGui::CloseCurrentPopup();
            }
        }
        ImGui::SameLine();
        if (ui::danger_button(tx("Saklananı sil", "Delete the kept one"), can)) {
            if (mgr::drop_previous(*g.game_dir, d.mod.kind, d.mod.name, true)) {
                previous_forget();
                g.message = tx("Saklanan sürüm Geri Dönüşüm Kutusu'na taşındı.", "The kept version was moved to the Recycle Bin.");
                ImGui::CloseCurrentPopup();
            } else {
                d.error = tx("Silinemedi: bir dosya kullanımda.", "Could not delete it: a file is in use.");
            }
        }
        ImGui::SameLine();
        if (ui::cancel_button(tx("Vazgeç", "Cancel"))) {
            ImGui::CloseCurrentPopup();
        }
        ImGui::EndPopup();
    }
    ImGui::PopStyleVar();
}
