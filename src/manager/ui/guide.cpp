// First-run guide: three steps (game folder, loader, first mod) with a button for each. It opens by itself only while a
// step is still open and the user has not dismissed it; Ayarlar can bring it back.
#include "manager/lang.h"
#include "app_state.h"
#include "theme.h"

#include <imgui.h>

#include <algorithm>

namespace {

bool g_decided = false, g_open = false;

struct Step {
    const char* title;
    const char* text;
    const char* button;
    bool done;
    bool can; // its button works: the earlier steps it needs are done
};

void marker(ImDrawList* dl, ImVec2 c, float r, bool done, bool active)
{
    const ImU32 line = done ? ui::col::accent : active ? ui::col::text : ui::col::frame;
    if (done) {
        dl->AddCircleFilled(c, r, ui::with_alpha(ui::col::accent, 0.16f), 28);
    }
    dl->AddCircle(c, r, line, 28, 1.6f);
    if (done) {
        const ImVec2 p[] = { ImVec2(c.x - r * 0.42f, c.y + r * 0.02f), ImVec2(c.x - r * 0.1f, c.y + r * 0.34f), ImVec2(c.x + r * 0.46f, c.y - r * 0.3f) };
        dl->AddPolyline(p, 3, ui::col::accent_hot, 0, 2.0f);
    } else if (active) {
        dl->AddCircleFilled(c, r * 0.28f, ui::col::text, 16);
    }
}

} // namespace

void guide_show()
{
    g_decided = true;
    g_open = true;
}

void draw_guide()
{
    const bool game = g.game_dir.has_value();
    const bool loader = game && g.loader == mgr::LoaderState::Installed;
    const bool mods = game && !g.mods.empty();
    if (!g_decided && ImGui::GetTime() > 0.9) { // after the window has faded in
        g_decided = true;
        if (!g.guide_done && game && loader && mods) { // an existing setup needs no welcome
            g.guide_done = true;
            save_settings();
        } else {
            g_open = !g.guide_done;
        }
    }
    if (!g_open) {
        return;
    }
    if (!ImGui::IsPopupOpen("guide")) {
        ImGui::OpenPopup("guide");
    }
    const float u = ImGui::GetFontSize() / 17.0f;
    ImGui::SetNextWindowPos(ImGui::GetMainViewport()->GetCenter(), ImGuiCond_Always, ImVec2(0.5f, 0.5f));
    ImGui::SetNextWindowSize(ImVec2(620 * u, 0));
    ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ui::dialog_padding());
    if (ImGui::BeginPopupModal("guide", nullptr, ImGuiWindowFlags_AlwaysAutoResize | ImGuiWindowFlags_NoTitleBar)) {
        const Step steps[] = {
            { tx("Oyun klasörünü seç", "Choose the game folder"), tx("Elden Ring'in eldenring.exe dosyasının bulunduğu Game klasörü.", "The Game folder that contains Elden Ring's eldenring.exe."), tx("Klasör seç", "Choose folder"), game, true },
            { tx("Loader'ı kur", "Install the loader"), tx("Modları oyuna yükleyen küçük dosya. Tek tıkla kurulur, istediğin zaman kaldırılır.", "A small file that loads mods into the game. Installs in one click and can be removed any time."), tx("Loader'ı kur", "Install loader"), loader,
                game && !loader && g.bundled_version && g.eac.state != mgr::EacState::On && !g.running },
            { tx("İlk modunu ekle", "Add your first mod"), tx(".dll, .zip, .7z, .rar ya da bir mod klasörü. Dosyayı pencereye sürükleyip de bırakabilirsin.", "A .dll, .zip, .7z, .rar or a mod folder. You can also drag the file onto the window."), tx("Mod ekle", "Add mod"), mods,
                game && !g.running },
        };
        ImGui::PushFont(ui::title_font());
        ImGui::TextUnformatted(tx("Elden Mod Manager'a hoş geldin", "Welcome to Elden Mod Manager"));
        ImGui::PopFont();
        ui::text2(tx("Başlamak için üç adım var.", "Three steps to get started."));
        ImGui::Dummy(ImVec2(0, 14 * u));
        int active = -1;
        for (int i = 0; i < 3; ++i) {
            if (!steps[i].done && active < 0) {
                active = i;
            }
        }
        ImDrawList* dl = ImGui::GetWindowDrawList();
        const float row_h = 68 * u, btn_w = 150 * u;
        for (int i = 0; i < 3; ++i) {
            const Step& s = steps[i];
            const ImVec2 p = ImGui::GetCursorScreenPos();
            const float cx = ImGui::GetCursorPosX();
            const float right = p.x + ImGui::GetContentRegionAvail().x;
            marker(dl, ImVec2(p.x + 14 * u, p.y + 16 * u), 12 * u, s.done, i == active);
            ImGui::SetCursorPosX(cx + 40 * u);
            ImGui::PushStyleColor(ImGuiCol_Text, ImGui::ColorConvertU32ToFloat4(s.done ? ui::col::text2 : ui::col::text));
            ImGui::TextUnformatted(s.title);
            ImGui::PopStyleColor();
            ImGui::SetCursorPosX(cx + 40 * u);
            ImGui::PushFont(ui::small_font());
            ImGui::PushTextWrapPos(cx + 40 * u + 330 * u);
            ui::text2(s.text);
            ImGui::PopTextWrapPos();
            ImGui::PopFont();
            const float below = ImGui::GetCursorScreenPos().y; // a three-line description pushes the next step down
            if (!s.done) {
                ImGui::SetCursorScreenPos(ImVec2(right - btn_w, p.y));
                ui::set_next_button_width(btn_w);
                const bool clicked = i == active ? ui::primary_button(s.button, s.can) : ui::button(s.button, s.can);
                if (clicked) {
                    if (i == 0) {
                        choose_game_dir();
                    } else if (i == 1) {
                        loader_action_clicked();
                    } else {
                        install_paths(pick_paths(false, tx(L"Kurulacak modu seç", L"Choose the mod to install")));
                    }
                }
            }
            ImGui::SetCursorScreenPos(ImVec2(p.x, std::max(p.y + row_h, below)));
        }
        ImGui::Dummy(ImVec2(0, 6 * u));
        if (active < 0) {
            ImGui::PushStyleColor(ImGuiCol_Text, ImGui::ColorConvertU32ToFloat4(ui::col::green));
            ImGui::TextWrapped("%s", tx("Hazırsın. Modu açıp kapatmak için listedeki anahtarı kullan, sonra Oyunu Başlat'a bas.", "You are ready. Use the switch in the list to turn a mod on or off, then press Start Game."));
            ImGui::PopStyleColor();
            ImGui::Dummy(ImVec2(0, 4));
            if (ui::primary_button(tx("Başla", "Begin"))) {
                g.guide_done = true;
                save_settings();
                g_open = false;
                ImGui::CloseCurrentPopup();
            }
        } else {
            if (ui::cancel_button(tx("Sonra göster", "Show later"))) {
                g_open = false;
                ImGui::CloseCurrentPopup();
            }
            ImGui::SameLine();
            if (ui::button(tx("Bir daha gösterme", "Do not show again"))) {
                g.guide_done = true;
                save_settings();
                g_open = false;
                ImGui::CloseCurrentPopup();
            }
        }
        ImGui::EndPopup();
    }
    ImGui::PopStyleVar();
}
