#include "lang.h"
#include "app_state.h"
#include "host.h"
#include "settings.h"
#include "theme.h"

#include <imgui.h>

namespace {

// A switch with "Açık" / "Kapalı" beside it; true when clicked.
bool on_off(const char* id, bool on)
{
    const float toggle_h = ImGui::GetFrameHeight() * 0.82f; // sized as ui::toggle
    const float y = ImGui::GetCursorPosY();
    const bool clicked = ui::toggle(id, on);
    ImGui::SameLine();
    ImGui::SetCursorPosY(y + (toggle_h - ImGui::GetTextLineHeight()) * 0.5f);
    ImGui::TextUnformatted(on ? tx("Açık", "On") : tx("Kapalı", "Off"));
    return clicked;
}

// The settings of this page only: the game folder, mods, favorites, folders and profiles stay.
void reset_settings()
{
    g.text_size = 100;
    set_text_scale(1.0f);
    g.after_launch = 0;
    g.confirm_delete = true;
    ui::animations = true;
    g.backup_keep = 5;
    g.auto_backup = false;
    g.detail_width = 0;
    save_settings();
}

void draw_reset_popup()
{
    ImGui::SetNextWindowPos(ImGui::GetMainViewport()->GetCenter(), ImGuiCond_Appearing, ImVec2(0.5f, 0.5f));
    ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(24, 20));
    if (ImGui::BeginPopupModal("beh_reset_dialog", nullptr, ImGuiWindowFlags_AlwaysAutoResize | ImGuiWindowFlags_NoTitleBar)) {
        ui::title(std::string(tx("Ayarlar sıfırlansın mı?", "Reset the settings?")), ImGui::GetFontSize() * 30);
        ui::text2(tx("Oyun klasörü, modlar, favoriler, klasörler ve profiller değişmez.", "The game folder, mods, favorites, folders and profiles do not change."));
        ImGui::Dummy(ImVec2(0, 4));
        const bool ok = ui::danger_button(tx("Sıfırla", "Reset"));
        if (ok) {
            reset_settings();
        }
        ImGui::SameLine();
        if (ui::button(tx("Vazgeç", "Cancel")) || ImGui::IsKeyPressed(ImGuiKey_Escape) || ok) {
            ImGui::CloseCurrentPopup();
        }
        ImGui::EndPopup();
    }
    ImGui::PopStyleVar();
}

} // namespace

void draw_settings_behavior()
{
    begin_setting("beh_launch", tx("Oyun açılınca", "When the game starts"), tx("Oyun açıldıktan yaklaşık 15 saniye sonra bu pencereye ne olacağı. Tepsiye indirilen pencere, oyun kapanınca geri gelir.", "What happens to this window about 15 seconds after the game starts. A window sent to the tray comes back when the game closes."));
    const char* after[] = { tx("Açık kalsın", "Keep open"), tx("Simge durumuna küçült", "Minimize"), tx("Kapat", "Close"), tx("Tepsiye indir", "Send to tray") };
    if (ui::segmented("beh_after_launch", &g.after_launch, after, 4)) {
        save_settings();
    }
    ui::end_card();

    begin_setting("beh_confirm", tx("Silmeden önce sor", "Ask before deleting"),
        tx("Bir modu kaldırmadan önce onay ister. Dosyalar her durumda Geri Dönüşüm Kutusu'na taşınır.", "Asks for confirmation before removing a mod. Files always go to the Recycle Bin."));
    if (on_off("beh_confirm_delete", g.confirm_delete)) {
        g.confirm_delete = !g.confirm_delete;
        save_settings();
    }
    ui::end_card();

    begin_setting("beh_motion", tx("Animasyonlar", "Animations"),
        tx("Geçiş ve kayma hareketleri. Windows'ta animasyonlar kapalıysa burada açık olsa da oynamaz.", "Fades and slides. If animations are off in Windows, they do not play even when on here."));
    if (on_off("beh_animations", ui::animations)) {
        ui::animations = !ui::animations;
        save_settings();
    }
    ui::end_card();

    begin_setting("beh_guide", tx("Başlangıç rehberi", "Setup guide"), tx("Oyun klasörü, loader ve ilk mod için üç adımlık rehberi yeniden açar.", "Reopens the three-step guide for the game folder, loader and first mod."));
    if (ui::button(tx("Rehberi göster", "Show guide"))) {
        guide_show();
    }
    ui::end_card();

    begin_setting("beh_reset", tx("Ayarları sıfırla", "Reset settings"), tx("Bu sayfadaki seçenekleri ve panel genişliğini ilk hâline döndürür.", "Restores the options on this page and the panel width to their defaults."));
    if (ui::button(tx("Ayarları sıfırla", "Reset settings"))) {
        ImGui::OpenPopup("beh_reset_dialog");
    }
    draw_reset_popup();
    ui::end_card();
}
