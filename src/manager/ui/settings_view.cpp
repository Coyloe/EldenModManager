// "Ayarlar": game folder and text size here, the other sections in settings_*.cpp. Each is a card; changes are saved at once (manager.ini).
#include "app_state.h"
#include "host.h"
#include "settings.h"
#include "theme.h"

#include <imgui.h>

void begin_setting(const char* id, const char* name, const char* explanation)
{
    ui::begin_card(id, ImVec2(0, 0), true);
    ImGui::TextUnformatted(name);
    ui::text2(explanation);
}

void settings_heading(const char* text)
{
    ImGui::Spacing();
    ImGui::PushFont(ui::value_font());
    ImGui::TextUnformatted(text);
    ImGui::PopFont();
}

void draw_settings(float height)
{
    ImGui::BeginChild("settings", ImVec2(0, height)); // scrolls when the window is short

    begin_setting("set_game", "Oyun klasörü", "Modların kurulacağı, eldenring.exe dosyasının bulunduğu klasör.");
    ui::text2_clipped(u8(g.game_dir->native()), ImGui::GetContentRegionAvail().x);
    if (ui::button("Oyun klasörünü değiştir")) {
        choose_game_dir();
    }
    ui::end_card();

    begin_setting("set_text", "Yazı boyutu", "Yazıları ve düğmeleri küçültür ya da büyütür; hemen uygulanır.");
    static const int sizes[] = { 90, 100, 115 };
    const char* labels[] = { "%90", "%100", "%115" };
    int current = g.text_size == 90 ? 0 : g.text_size == 115 ? 2 : 1;
    if (ui::segmented("text_size", &current, labels, 3)) {
        g.text_size = sizes[current];
        set_text_scale(g.text_size / 100.0f);
        save_settings();
    }
    ui::end_card();

    settings_heading("Davranış");
    draw_settings_behavior();
    draw_settings_self_update();
    settings_heading("Yedekler ve klasörler");
    draw_settings_backups();
    draw_settings_mod_backup();
    settings_heading("Profiller");
    draw_settings_profiles();

    ImGui::EndChild();
}
