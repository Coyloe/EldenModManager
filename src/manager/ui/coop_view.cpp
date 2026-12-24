// The "Co-op" tab: Seamless Co-op's ersc_settings.ini as controls, and starting the game with its launcher.
#include "manager/lang.h"
#include "app_state.h"
#include "manager/core/coop.h"
#include "settings.h"
#include "theme.h"
#include "unroll.h"

#include <imgui.h>
#include <shellapi.h>

#include <algorithm>
#include <cstdio>
#include <cstdlib>

namespace {

mgr::CoopValues g_saved, g_edit; // as in the file / as on screen
bool g_loaded = false;
bool g_show_password = false;
int g_sub = 0; // sub-tab: 0 mods, 1 friends, 2 settings

bool dirty() { return g_edit != g_saved; }

void load()
{
    g_saved = mgr::read_coop_settings(*g.game_dir);
    g_edit = g_saved;
    g_loaded = true;
}

// "" when saved (or nothing to save), else why not.
std::string store()
{
    if (!dirty()) {
        return "";
    }
    const auto ext = g_edit.find("save_file_extension");
    if (ext != g_edit.end() && !mgr::coop_save_extension_ok(ext->second)) {
        return tx("Kayıt uzantısı yalnız harf ve rakam olabilir ve sl2 olamaz (normal kaydının üstüne yazar).", "The save extension may only contain letters and digits, and cannot be sl2 (that would overwrite your normal save).");
    }
    if (!mgr::write_coop_settings(*g.game_dir, g_edit)) {
        return tx("Co-op ayarları yazılamadı. Dosya salt okunur ya da klasör izni yok.", "Could not write the co-op settings. The file is read-only or the folder is not writable.");
    }
    g_saved = g_edit;
    return "";
}

bool text_value(const char* key, const char* label_id, ImGuiInputTextFlags flags)
{
    const auto it = g_edit.find(key);
    if (it == g_edit.end()) {
        return false;
    }
    char buf[256];
    snprintf(buf, sizeof buf, "%s", it->second.c_str());
    ImGui::SetNextItemWidth(ImGui::GetFontSize() * 18);
    if (ImGui::InputText(label_id, buf, sizeof buf, flags)) {
        it->second = buf;
    }
    return true;
}

// One row "[switch] name" for a 0 / 1 key; keys the file does not have are left out.
void switch_row(const char* key, const char* name)
{
    const auto it = g_edit.find(key);
    if (it == g_edit.end()) {
        return;
    }
    const bool on = it->second != "0";
    const float y = ImGui::GetCursorPosY();
    if (ui::toggle(key, on)) {
        it->second = on ? "0" : "1";
    }
    ImGui::SameLine();
    ImGui::SetCursorPosY(y + (ImGui::GetFrameHeight() * 0.82f - ImGui::GetTextLineHeight()) * 0.5f); // sized as ui::toggle
    ImGui::TextUnformatted(name);
}

void slider_row(const char* key, const char* name, int max, float column)
{
    const auto it = g_edit.find(key);
    if (it == g_edit.end()) {
        return;
    }
    int v = std::atoi(it->second.c_str());
    ImGui::PushID(key);
    ui::row_label(name, column);
    if (ui::slider_int("##v", &v, 0, max, ImGui::GetFontSize() * 18)) {
        it->second = std::to_string(std::max(0, v));
    }
    ImGui::PopID();
}

void draw_missing()
{
    const float gap = ImGui::GetTextLineHeightWithSpacing() * 0.6f; // the same step as between the sentence and the rows
    draw_empty_state(tx("Seamless Co-op kurulu değil", "Seamless Co-op is not installed"),
        tx("Nexus'tan zip dosyasını indir, sonra \"Zip'ten kur\" ile seç ya da pencereye sürükle.", "Download the zip from Nexus, then pick it with \"Install from zip\" or drag it onto the window."),
        { tx("Arkadaşlarınla kesintisiz çevrimiçi oyun", "Seamless online play with your friends"), tx("Şifre ve zorluk ayarları bu sayfada", "Password and difficulty settings are on this page") },
        true, ImGui::GetFrameHeightWithSpacing() + gap);
    ImGui::Dummy(ImVec2(0, gap));
    // Both as wide as the longer label, so the space between them sits on the centre line of the text.
    const char* const open = tx("Nexus sayfasını aç", "Open Nexus page");
    const char* const install = tx("Zip'ten kur", "Install from zip");
    const float button_w = std::ceil(std::max(ImGui::CalcTextSize(open).x, ImGui::CalcTextSize(install).x) + ImGui::GetStyle().FramePadding.x * 2);
    const float pair_w = button_w * 2 + ImGui::GetStyle().ItemSpacing.x;
    ImGui::SetCursorPosX(ImGui::GetCursorPosX() + std::max(0.f, (ImGui::GetContentRegionAvail().x - pair_w) * 0.5f));
    ui::set_next_button_width(button_w);
    if (ui::button(open)) {
        ShellExecuteW(g.hwnd, L"open", L"https://www.nexusmods.com/eldenring/mods/510", nullptr, nullptr, SW_SHOWNORMAL);
    }
    ImGui::SameLine();
    ui::set_next_button_width(button_w);
    if (ui::button(install, !g.running)) {
        install_paths(pick_paths(false, tx(L"Seamless Co-op zip dosyası", L"Seamless Co-op zip file")));
    }
}

} // namespace

void coop_reload() { g_loaded = false; }

bool coop_wide_page() { return g_sub != 0 && g.game_dir && mgr::coop_installed(*g.game_dir); }

float page_scroll_width(bool scrolls) { return ImGui::GetContentRegionAvail().x - (scrolls ? 0.0f : ImGui::GetStyle().ScrollbarSize); }

std::string coop_store() { return g_loaded ? store() : std::string(); }

void draw_coop(float height)
{
    if (!mgr::coop_installed(*g.game_dir)) {
        g_loaded = false;
        draw_missing();
        return;
    }
    if (!g_loaded || !dirty()) {
        static double next = 0; // picks up changes made outside, without reading the file every frame
        if (!g_loaded || ImGui::GetTime() >= next) {
            load();
            next = ImGui::GetTime() + 1.0;
        }
    }
    const float top = ImGui::GetCursorPosY();

    const bool no_password = g_edit.count("cooppassword") && g_edit["cooppassword"].empty();
    // The tabs on the left as on the other pages; what the page does on the right, its text level with theirs.
    const ImVec2 row = ImGui::GetCursorPos();
    const float right = row.x + (g_sub == 0 ? ImGui::GetContentRegionAvail().x : page_scroll_width(false));
    const char* const subs[] = { tx("Modlar", "Mods"), tx("Arkadaşlar", "Friends"), tx("Ayarlar", "Settings") };
    ui::segmented("coop_sub", &g_sub, subs, 3);
    const ImVec2 below = ImGui::GetCursorPos();
    const char* const idle = tx("Co-op ile başlat", "Start with co-op");
    const char* const start = launch_waiting() ? launch_label(idle) : idle;
    const char* const hunt = tx("Çökmeyi bul", "Find crash");
    const float pad2 = ImGui::GetStyle().FramePadding.x * 2, button_y = row.y + ui::beside_tabs_y();
    float x = right - ImGui::CalcTextSize(start).x - pad2;
    ImGui::SetCursorPos(ImVec2(x, button_y));
    if (ui::button(start, !g.running && !launch_waiting() && !coop_updating())) {
        const std::string error = store();
        if (!error.empty()) {
            g.message = error;
        } else if (no_password) {
            g.message = tx("Önce bir co-op şifresi yaz; arkadaşlarınla aynı olmalı.", "Type a co-op password first; it must match your friends'.");
        } else {
            launch_coop_clicked();
        }
    }
    if (g_sub == 0) {
        x -= ImGui::GetStyle().ItemSpacing.x + ImGui::CalcTextSize(hunt).x + pad2;
        ImGui::SetCursorPos(ImVec2(x, button_y));
        if (ui::button(hunt, !g.running)) {
            crash_hunt_start(true);
        }
    }
    ImGui::SetCursorPos(below);
    if (g_sub == 0) {
        draw_coop_mods(height - (ImGui::GetCursorPosY() - top));
        return;
    }
    if (g_sub == 1) {
        draw_coop_friends(height - (ImGui::GetCursorPosY() - top));
        return;
    }
    static bool scrolls = false;
    ImGui::BeginChild("coop", ImVec2(page_scroll_width(scrolls), height - (ImGui::GetCursorPosY() - top)));
    scrolls = ImGui::GetScrollMaxY() > 0;
    if (ui::button(tx("Kaydet", "Save"), dirty())) {
        const std::string error = store();
        g.message = error.empty() ? tx("Co-op ayarları kaydedildi.", "Co-op settings saved.") : error;
    }
    ImGui::SameLine();
    if (ui::button(tx("Geri al", "Undo"), dirty())) {
        g_edit = g_saved;
    }
    if (dirty()) {
        ImGui::SameLine();
        ui::text2(tx("Kaydedilmemiş değişiklik var.", "There are unsaved changes."));
    }

    draw_coop_update_card();

    begin_setting("coop_pass", tx("Oturum şifresi", "Session password"), tx("Birlikte oynayacağın herkes aynı şifreyi yazmalı. Şifresiz co-op başlamaz.", "Everyone you play with must type the same password. Co-op does not start without one."));
    if (text_value("cooppassword", "##pass", g_show_password ? 0 : ImGuiInputTextFlags_Password)) {
        ImGui::SameLine();
        if (ui::button(g_show_password ? tx("Gizle", "Hide") : tx("Göster", "Show"))) {
            g_show_password = !g_show_password;
        }
    }
    ui::end_card();

    const char* const names[] = { tx("Düşman canı", "Enemy health"), tx("Düşman hasarı", "Enemy damage"), tx("Düşman duruşu", "Enemy posture"),
        tx("Boss canı", "Boss health"), tx("Boss hasarı", "Boss damage"), tx("Boss duruşu", "Boss posture") };
    const char* const volume = tx("Açılış ses düzeyi", "Intro volume");
    const float column = ui::label_column({ tx("Baş üstü göstergesi", "Overhead player display"), volume, names[0], names[1], names[2], names[3], names[4], names[5] }); // one for both cards

    begin_setting("coop_rules", tx("Oyun kuralları", "Game rules"), tx("Oturumu kuran kişinin ayarları geçerli olur.", "The host's settings apply."));
    switch_row("allow_invaders", tx("İstilacılar dünyana girebilsin", "Invaders can enter your world"));
    switch_row("death_debuffs", tx("Ölünce ceza alınsın (dinlenene kadar)", "Penalty on death (until you rest)"));
    switch_row("allow_summons", tx("Ruh çağırma açık", "Spirit summons allowed"));
    switch_row("always_spectate_on_death", tx("Ölünce her zaman diğerlerini izle", "Always spectate others when you die"));
    switch_row("skip_splash_screens", tx("Açılış logolarını geç", "Skip the intro logos"));
    switch_row("append_steam_id_to_players", tx("Oyuncu adının yanında Steam kimliği", "Show Steam ID next to player names"));
    if (const auto it = g_edit.find("overhead_player_display"); it != g_edit.end()) {
        const char* const shows[] = { tx("Normal"), tx("Hiçbir şey", "Nothing"), tx("Ping"), tx("Seviye", "Level"), tx("Ölüm sayısı", "Death count"), tx("Seviye ve ping", "Level and ping") };
        int v = std::clamp(std::atoi(it->second.c_str()), 0, 5);
        ui::row_label(tx("Baş üstü göstergesi", "Overhead player display"), column);
        ImGui::SetNextItemWidth(ImGui::GetFontSize() * 18);
        if (ui::begin_combo("##overhead", shows[v])) {
            for (int i = 0; i < 6; ++i) {
                if (ImGui::Selectable(shows[i], i == v)) {
                    it->second = std::to_string(i);
                }
            }
            ui::end_combo();
        }
    }
    slider_row("default_boot_master_volume", volume, 10, column);
    ui::end_card();

    begin_setting("coop_scale", tx("Zorluk (her ek oyuncu için %)", "Difficulty (% per extra player)"), tx("Oyuncu başına düşman ve boss güçlenmesi. Ctrl+tık ile sayı yazabilirsin.", "How much enemies and bosses grow per player. Ctrl+click to type a number."));
    struct Preset {
        const char* name;
        int values[6]; // enemy health, damage, posture, boss health, damage, posture
    };
    const Preset presets[] = { { tx("Kolay", "Easy"), { 15, 0, 15, 50, 0, 20 } }, { tx("Varsayılan", "Default"), { 35, 0, 15, 100, 0, 20 } },
        { tx("Zor", "Hard"), { 70, 0, 15, 150, 0, 20 } } };
    const char* const scaling[] = { "enemy_health_scaling", "enemy_damage_scaling", "enemy_posture_scaling", "boss_health_scaling", "boss_damage_scaling", "boss_posture_scaling" };
    for (const Preset& p : presets) {
        if (&p != presets) {
            ImGui::SameLine();
        }
        if (ui::button(p.name)) {
            for (int i = 0; i < 6; ++i) {
                if (const auto it = g_edit.find(scaling[i]); it != g_edit.end()) {
                    it->second = std::to_string(p.values[i]);
                }
            }
        }
    }
    for (int i = 0; i < 6; ++i) {
        slider_row(scaling[i], names[i], 300, column);
    }
    ui::end_card();

    begin_setting("coop_save", tx("Kayıt uzantısı ve modlar", "Save extension and mods"),
        tx("Co-op ayrı bir kayıt dosyası kullanır (varsayılan co2). Loader kuruluysa Modlar sekmesinde açık olanlar co-op'ta yüklenir; arkadaşlarında da aynı modlar olmalı.", "Co-op uses its own save file (co2 by default). If the loader is installed, the mods switched on in the Mods tab load in co-op; your friends need the same mods."));
    text_value("save_file_extension", "##ext", ImGuiInputTextFlags_CharsNoBlank);
    ui::end_card();

    ImGui::EndChild();
}
