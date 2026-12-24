// "Ayarlar": game folder and text size here, the other sections in settings_*.cpp. Each is a card; changes are saved at once (manager.ini).
#include "manager/lang.h"
#include "app_state.h"
#include "host.h"
#include "manager/core/updates.h"
#include "rs_bridge.h"
#include "settings.h"
#include "theme.h"

#include <imgui.h>

void begin_setting(const char* id, const char* name, const char* explanation)
{
    ui::begin_card(id, ImVec2(0, 0), true);
    ImGui::TextUnformatted(name);
    ImGui::PushTextWrapPos(0); // long explanations wrap at the card's edge
    ui::text2(explanation);
    ImGui::PopTextWrapPos();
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
    ImGui::BeginChild("settings", ImVec2(0, height), ImGuiChildFlags_None, ImGuiWindowFlags_AlwaysVerticalScrollbar); // scrolls when the window is short

    begin_setting("set_language", ui::has_chinese() ? "Dil / Language / 语言" : "Dil / Language", tx("Programın dili; hemen uygulanır.", "The language of the program; applies at once."));
    static const char* const languages[] = { "Türkçe", "English", "简体中文" };
    static const char* const codes[] = { "tr", "en", "zh" };
    int language = lang::chinese ? 2 : lang::english ? 1 : 0;
    if (ui::segmented("language", &language, languages, ui::has_chinese() ? 3 : 2)) {
        set_language(codes[language]);
    }
    ui::end_card();

    begin_setting("set_game", tx("Oyun klasörü", "Game folder"), tx("Modların kurulacağı, eldenring.exe dosyasının bulunduğu klasör.", "The folder with eldenring.exe, where mods are installed."));
    ui::text2_clipped(u8(g.game_dir->native()), ImGui::GetContentRegionAvail().x);
    if (ui::button(tx("Oyun klasörünü değiştir", "Change game folder"))) {
        choose_game_dir();
    }
    ui::end_card();

    begin_setting("set_text", tx("Yazı boyutu", "Text size"), tx("Yazıları ve düğmeleri küçültür ya da büyütür; hemen uygulanır.", "Makes text and buttons smaller or larger; applies at once."));
    static const int sizes[] = { 90, 100, 115 };
    const char* labels[] = { tx("%90", "90%"), tx("%100", "100%"), tx("%115", "115%") };
    int current = g.text_size == 90 ? 0 : g.text_size == 115 ? 2 : 1;
    if (ui::segmented("text_size", &current, labels, 3)) {
        g.text_size = sizes[current];
        set_text_scale(g.text_size / 100.0f);
        save_settings();
    }
    ui::end_card();

    settings_heading(tx("Davranış", "Behavior"));
    emm_draw_settings_behavior();
    draw_settings_self_update();
    draw_settings_nexus();
    settings_heading(tx("Yedekler ve klasörler", "Backups and folders"));
    emm_draw_settings_backups();
    emm_draw_settings_mod_backup();
    draw_settings_restore();
    settings_heading(tx("Loader"));
    draw_settings_loader();
    settings_heading(tx("Profiller", "Profiles"));
    draw_settings_profiles();
    ImGui::Spacing();
    ui::text2((std::string("Elden Mod Manager ") + mgr::k_manager_version + (g.bundled_version ? tx("  ·  loader ") + mgr::version_string(g.bundled_version) : "")).c_str());
    ImGui::Spacing();

    ImGui::EndChild();
}
