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
    ImGui::TextUnformatted(on ? "Açık" : "Kapalı");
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
        ui::title(std::string("Ayarlar sıfırlansın mı?"), ImGui::GetFontSize() * 30);
        ui::text2("Oyun klasörü, modlar, favoriler, klasörler ve profiller değişmez.");
        ImGui::Dummy(ImVec2(0, 4));
        const bool ok = ui::danger_button("Sıfırla");
        if (ok) {
            reset_settings();
        }
        ImGui::SameLine();
        if (ui::button("Vazgeç") || ImGui::IsKeyPressed(ImGuiKey_Escape) || ok) {
            ImGui::CloseCurrentPopup();
        }
        ImGui::EndPopup();
    }
    ImGui::PopStyleVar();
}

} // namespace

void draw_settings_behavior()
{
    begin_setting("beh_launch", "Oyun açılınca", "Oyun açıldıktan yaklaşık 15 saniye sonra bu pencereye ne olacağı. Tepsiye indirilen pencere, oyun kapanınca geri gelir.");
    const char* after[] = { "Açık kalsın", "Simge durumuna küçült", "Kapat", "Tepsiye indir" };
    if (ui::segmented("beh_after_launch", &g.after_launch, after, 4)) {
        save_settings();
    }
    ui::end_card();

    begin_setting("beh_confirm", "Silmeden önce sor",
        "Bir modu kaldırmadan önce onay ister. Dosyalar her durumda Geri Dönüşüm Kutusu'na taşınır.");
    if (on_off("beh_confirm_delete", g.confirm_delete)) {
        g.confirm_delete = !g.confirm_delete;
        save_settings();
    }
    ui::end_card();

    begin_setting("beh_motion", "Animasyonlar",
        "Geçiş ve kayma hareketleri. Windows'ta animasyonlar kapalıysa burada açık olsa da oynamaz.");
    if (on_off("beh_animations", ui::animations)) {
        ui::animations = !ui::animations;
        save_settings();
    }
    ui::end_card();

    begin_setting("beh_guide", "Başlangıç rehberi", "Oyun klasörü, loader ve ilk mod için üç adımlık rehberi yeniden açar.");
    if (ui::button("Rehberi göster")) {
        guide_show();
    }
    ui::end_card();

    begin_setting("beh_reset", "Ayarları sıfırla", "Bu sayfadaki seçenekleri ve panel genişliğini ilk hâline döndürür.");
    if (ui::button("Ayarları sıfırla")) {
        ImGui::OpenPopup("beh_reset_dialog");
    }
    draw_reset_popup();
    ui::end_card();
}
