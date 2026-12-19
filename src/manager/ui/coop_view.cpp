// The "Co-op" tab: Seamless Co-op's ersc_settings.ini as controls, and starting the game with its launcher.
#include "lang.h"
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

void slider_row(const char* key, const char* name, int max)
{
    const auto it = g_edit.find(key);
    if (it == g_edit.end()) {
        return;
    }
    int v = std::atoi(it->second.c_str());
    ImGui::PushID(key);
    ImGui::SetNextItemWidth(ImGui::GetFontSize() * 18);
    if (ImGui::SliderInt("##v", &v, 0, max)) { // Ctrl+click types any value
        it->second = std::to_string(std::max(0, v));
    }
    ImGui::SameLine();
    ImGui::TextUnformatted(name);
    ImGui::PopID();
}

void draw_missing(float height)
{
    draw_empty_state(height - ImGui::GetFrameHeight() * 1.6f, tx("Seamless Co-op kurulu değil", "Seamless Co-op is not installed"),
        tx("Nexus'tan zip dosyasını indir, sonra \"Zip'ten kur\" ile seç ya da pencereye sürükle.", "Download the zip from Nexus, then pick it with \"Install from zip\" or drag it onto the window."),
        { tx("Arkadaşlarınla kesintisiz çevrimiçi oyun", "Seamless online play with your friends"), tx("Şifre ve zorluk ayarları bu sayfada", "Password and difficulty settings are on this page") });
    if (ui::button(tx("Nexus sayfasını aç", "Open Nexus page"))) {
        ShellExecuteW(g.hwnd, L"open", L"https://www.nexusmods.com/eldenring/mods/510", nullptr, nullptr, SW_SHOWNORMAL);
    }
    ImGui::SameLine();
    if (ui::primary_button(tx("Zip'ten kur", "Install from zip"), !g.running)) {
        install_paths(pick_paths(false, tx(L"Seamless Co-op zip dosyası", L"Seamless Co-op zip file")));
    }
}

} // namespace

void coop_reload() { g_loaded = false; }

std::string coop_store() { return g_loaded ? store() : std::string(); }

void draw_coop(float height)
{
    if (!mgr::coop_installed(*g.game_dir)) {
        g_loaded = false;
        draw_missing(height);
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
    if (ui::primary_button(launch_waiting() ? tx("Steam bekleniyor…", "Waiting for Steam…") : tx("Co-op ile başlat", "Start with co-op"), !g.running && !launch_waiting() && !coop_updating())) {
        const std::string error = store();
        if (!error.empty()) {
            g.message = error;
        } else if (no_password) {
            g.message = tx("Önce bir co-op şifresi yaz; arkadaşlarınla aynı olmalı.", "Type a co-op password first; it must match your friends'.");
        } else {
            launch_coop_clicked();
        }
    }
    ImGui::SameLine();
    const char* const subs[] = { tx("Modlar", "Mods"), tx("Arkadaşlar", "Friends"), tx("Ayarlar", "Settings") };
    ui::segmented("coop_sub", &g_sub, subs, 3);
    if (g_sub == 0) {
        ImGui::SameLine();
        if (ui::button(tx("Çökmeyi bul", "Find crash"), !g.running)) {
            crash_hunt_start(true);
        }
        ImGui::Spacing();
        draw_coop_mods(height - (ImGui::GetCursorPosY() - top));
        return;
    }
    ImGui::Spacing();
    if (g_sub == 1) {
        draw_coop_friends(height - (ImGui::GetCursorPosY() - top));
        return;
    }
    ImGui::BeginChild("coop", ImVec2(0, height - (ImGui::GetCursorPosY() - top)));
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
    ImGui::Spacing();

    draw_coop_update_card();

    begin_setting("coop_pass", tx("Oturum şifresi", "Session password"), tx("Birlikte oynayacağın herkes aynı şifreyi yazmalı. Şifresiz co-op başlamaz.", "Everyone you play with must type the same password. Co-op does not start without one."));
    if (text_value("cooppassword", "##pass", g_show_password ? 0 : ImGuiInputTextFlags_Password)) {
        ImGui::SameLine();
        if (ui::button(g_show_password ? tx("Gizle", "Hide") : tx("Göster", "Show"))) {
            g_show_password = !g_show_password;
        }
    }
    ui::end_card();

    begin_setting("coop_rules", tx("Oyun kuralları", "Game rules"), tx("Oturumu kuran kişinin ayarları geçerli olur.", "The host's settings apply."));
    switch_row("allow_invaders", tx("İstilacılar dünyana girebilsin", "Invaders can enter your world"));
    switch_row("death_debuffs", tx("Ölünce ceza alınsın (dinlenene kadar)", "Penalty on death (until you rest)"));
    switch_row("allow_summons", tx("Ruh çağırma açık", "Spirit summons allowed"));
    switch_row("always_spectate_on_death", tx("Ölünce her zaman diğerlerini izle", "Always spectate others when you die"));
    switch_row("skip_splash_screens", tx("Açılış logolarını geç", "Skip the intro logos"));
    switch_row("append_steam_id_to_players", tx("Oyuncu adının yanında Steam kimliği", "Show Steam ID next to player names"));
    if (const auto it = g_edit.find("overhead_player_display"); it != g_edit.end()) {
        const char* const shows[] = { "Normal", tx("Hiçbir şey", "Nothing"), "Ping", tx("Seviye", "Level"), tx("Ölüm sayısı", "Death count"), tx("Seviye ve ping", "Level and ping") };
        int v = std::clamp(std::atoi(it->second.c_str()), 0, 5);
        ImGui::SetNextItemWidth(ImGui::GetFontSize() * 18);
        if (ui::begin_combo(tx("Oyuncu başı göstergesi", "Overhead player display"), shows[v])) {
            for (int i = 0; i < 6; ++i) {
                if (ImGui::Selectable(shows[i], i == v)) {
                    it->second = std::to_string(i);
                }
            }
            ui::end_combo();
        }
    }
    slider_row("default_boot_master_volume", tx("Açılış ses düzeyi", "Intro volume"), 10);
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
    slider_row("enemy_health_scaling", tx("Düşman canı", "Enemy health"), 300);
    slider_row("enemy_damage_scaling", tx("Düşman hasarı", "Enemy damage"), 300);
    slider_row("enemy_posture_scaling", tx("Düşman duruşu", "Enemy posture"), 300);
    slider_row("boss_health_scaling", tx("Boss canı", "Boss health"), 300);
    slider_row("boss_damage_scaling", tx("Boss hasarı", "Boss damage"), 300);
    slider_row("boss_posture_scaling", tx("Boss duruşu", "Boss posture"), 300);
    ui::end_card();

    begin_setting("coop_save", tx("Kayıt uzantısı ve modlar", "Save extension and mods"),
        tx("Co-op ayrı bir kayıt dosyası kullanır (varsayılan co2). Loader kuruluysa Modlar sekmesinde açık olanlar co-op'ta yüklenir; arkadaşlarında da aynı modlar olmalı.", "Co-op uses its own save file (co2 by default). If the loader is installed, the mods switched on in the Mods tab load in co-op; your friends need the same mods."));
    text_value("save_file_extension", "##ext", ImGuiInputTextFlags_CharsNoBlank);
    ui::end_card();

    ImGui::EndChild();
}
