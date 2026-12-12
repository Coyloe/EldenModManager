// The "Co-op" tab: Seamless Co-op's ersc_settings.ini as controls, and starting the game with its launcher.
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
        return "Kayıt uzantısı yalnız harf ve rakam olabilir ve sl2 olamaz (normal kaydının üstüne yazar).";
    }
    if (!mgr::write_coop_settings(*g.game_dir, g_edit)) {
        return "Co-op ayarları yazılamadı. Dosya salt okunur ya da klasör izni yok.";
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
    draw_empty_state(height - ImGui::GetFrameHeight() * 1.6f, "Seamless Co-op kurulu değil",
        "Nexus'tan zip dosyasını indir, sonra \"Zip'ten kur\" ile seç ya da pencereye sürükle.",
        { "Arkadaşlarınla kesintisiz çevrimiçi oyun", "Şifre ve zorluk ayarları bu sayfada" });
    if (ui::button("Nexus sayfasını aç")) {
        ShellExecuteW(g.hwnd, L"open", L"https://www.nexusmods.com/eldenring/mods/510", nullptr, nullptr, SW_SHOWNORMAL);
    }
    ImGui::SameLine();
    if (ui::primary_button("Zip'ten kur", !g.running)) {
        install_paths(pick_paths(false, L"Seamless Co-op zip dosyası"));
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
    ImGui::BeginChild("coop", ImVec2(0, height));

    const bool no_password = g_edit.count("cooppassword") && g_edit["cooppassword"].empty();
    if (ui::primary_button(launch_waiting() ? "Steam bekleniyor…" : "Co-op ile başlat", !g.running && !launch_waiting() && !coop_updating())) {
        const std::string error = store();
        if (!error.empty()) {
            g.message = error;
        } else if (no_password) {
            g.message = "Önce bir co-op şifresi yaz; arkadaşlarınla aynı olmalı.";
        } else {
            launch_coop_clicked();
        }
    }
    ImGui::SameLine();
    if (ui::button("Kaydet", dirty())) {
        const std::string error = store();
        g.message = error.empty() ? "Co-op ayarları kaydedildi." : error;
    }
    ImGui::SameLine();
    if (ui::button("Geri al", dirty())) {
        g_edit = g_saved;
    }
    if (dirty()) {
        ImGui::SameLine();
        ui::text2("Kaydedilmemiş değişiklik var.");
    }
    ImGui::Spacing();

    draw_coop_update_card();

    begin_setting("coop_pass", "Oturum şifresi", "Birlikte oynayacağın herkes aynı şifreyi yazmalı. Şifresiz co-op başlamaz.");
    if (text_value("cooppassword", "##pass", g_show_password ? 0 : ImGuiInputTextFlags_Password)) {
        ImGui::SameLine();
        if (ui::button(g_show_password ? "Gizle" : "Göster")) {
            g_show_password = !g_show_password;
        }
    }
    ui::end_card();

    begin_setting("coop_rules", "Oyun kuralları", "Oturumu kuran kişinin ayarları geçerli olur.");
    switch_row("allow_invaders", "İstilacılar dünyana girebilsin");
    switch_row("death_debuffs", "Ölünce ceza alınsın (dinlenene kadar)");
    switch_row("allow_summons", "Ruh çağırma açık");
    switch_row("always_spectate_on_death", "Ölünce her zaman diğerlerini izle");
    switch_row("skip_splash_screens", "Açılış logolarını geç");
    switch_row("append_steam_id_to_players", "Oyuncu adının yanında Steam kimliği");
    if (const auto it = g_edit.find("overhead_player_display"); it != g_edit.end()) {
        static const char* const shows[] = { "Normal", "Hiçbir şey", "Ping", "Seviye", "Ölüm sayısı", "Seviye ve ping" };
        int v = std::clamp(std::atoi(it->second.c_str()), 0, 5);
        ImGui::SetNextItemWidth(ImGui::GetFontSize() * 18);
        if (ui::begin_combo("Oyuncu başı göstergesi", shows[v])) {
            for (int i = 0; i < 6; ++i) {
                if (ImGui::Selectable(shows[i], i == v)) {
                    it->second = std::to_string(i);
                }
            }
            ui::end_combo();
        }
    }
    slider_row("default_boot_master_volume", "Açılış ses düzeyi", 10);
    ui::end_card();

    begin_setting("coop_scale", "Zorluk (her ek oyuncu için %)", "Oyuncu başına düşman ve boss güçlenmesi. Ctrl+tık ile sayı yazabilirsin.");
    slider_row("enemy_health_scaling", "Düşman canı", 300);
    slider_row("enemy_damage_scaling", "Düşman hasarı", 300);
    slider_row("enemy_posture_scaling", "Düşman duruşu", 300);
    slider_row("boss_health_scaling", "Boss canı", 300);
    slider_row("boss_damage_scaling", "Boss hasarı", 300);
    slider_row("boss_posture_scaling", "Boss duruşu", 300);
    ui::end_card();

    begin_setting("coop_save", "Kayıt uzantısı ve modlar",
        "Co-op ayrı bir kayıt dosyası kullanır (varsayılan co2). Loader kuruluysa açık modların co-op'ta da yüklenir; arkadaşlarında da aynı modlar olmalı.");
    text_value("save_file_extension", "##ext", ImGuiInputTextFlags_CharsNoBlank);
    ui::end_card();

    ImGui::EndChild();
}
