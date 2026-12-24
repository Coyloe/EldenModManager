#define IMGUI_DEFINE_MATH_OPERATORS
#include "manager/lang.h"
#include "shell.h"

#include "app_state.h"
#include "theme.h"

#include <algorithm>
#include <cfloat>
#include <cmath>
#include <string>

namespace {

constexpr ImU32 kGroundTop = IM_COL32(0x0B, 0x0B, 0x0A, 255);
constexpr ImU32 kGroundBottom = IM_COL32(0x04, 0x04, 0x04, 255);

ImU32 ground_at(float t)
{
    return ui::mix(kGroundTop, kGroundBottom, std::clamp(t, 0.0f, 1.0f));
}

float window_top() { return ImGui::GetMainViewport()->Pos.y; }

} // namespace

void open_tab(int tab)
{
    g.tab = tab;
    if (tab == TabOther) {
        rescan_external();
    } else if (tab == TabSaves) {
        rescan_saves();
    }
}

// Ground gradient, a gold haze above the middle (stacked ellipses, each a faint step), and a few embers rising
// slowly. Everything is a pure function of time, so it costs nothing to keep and stands still with animations off.
void draw_backdrop()
{
    ImDrawList* dl = ImGui::GetBackgroundDrawList();
    const ImVec2 p0 = ImVec2(0, window_top()), p1 = ImGui::GetIO().DisplaySize;
    ui::gradient_rect(dl, p0, p1, kGroundTop, kGroundBottom, 0);
    const float w = p1.x - p0.x, h = p1.y - p0.y;
    const ImVec2 c(p0.x + w * 0.5f, p0.y + h * 0.18f);
    const float breathe = ui::animations ? 0.5f + 0.5f * std::sin((float)ImGui::GetTime() * 0.35f) : 0.5f;
    for (int i = 0; i < 7; ++i) {
        const float k = 1.0f - i / 7.0f;
        const float a = (0.007f + 0.004f * breathe) * (i + 1) / 7.0f;
        dl->AddEllipseFilled(c, ImVec2(w * (0.12f + 0.46f * k), h * (0.06f + 0.34f * k)), ui::with_alpha(0xFF5AB6D9u, a));
    }
    const float t = ui::animations ? (float)ImGui::GetTime() : 0.0f;
    for (int i = 0; ui::animations && i < 7; ++i) { // embers: part of the animations switch
        const float seed = i * 12.9898f;
        const float speed = 0.011f + 0.007f * std::fmod(seed * 7.13f, 1.0f);
        const float ph = std::fmod(t * speed + std::fmod(seed * 0.618f, 1.0f), 1.0f); // 0 bottom .. 1 top
        const float x = w * std::fmod(std::fabs(std::sin(seed)) * 3.7f, 1.0f) + std::sin(t * 0.4f + seed) * 14.0f;
        const float y = p1.y - ph * h * 0.9f;
        const float a = std::sin(ph * 3.14159f) * 0.34f;
        const float r = 0.9f + std::fmod(seed, 1.7f) * 0.5f;
        dl->AddCircleFilled(ImVec2(p0.x + x, y), r * 3.0f, ui::with_alpha(ui::col::accent, a * 0.10f));
        dl->AddCircleFilled(ImVec2(p0.x + x, y), r, ui::with_alpha(ui::col::accent_hot, a));
    }
}

void draw_page_veil(ImVec2 p0, ImVec2 p1, float strength)
{
    const float top = window_top(), h = std::max(1.0f, ImGui::GetIO().DisplaySize.y - top);
    const int a = (int)(255 * std::clamp(strength, 0.0f, 1.0f));
    const ImU32 c0 = ground_at((p0.y - top) / h), c1 = ground_at((p1.y - top) / h);
    ui::gradient_rect(ImGui::GetForegroundDrawList(), p0, p1, (c0 & 0x00FFFFFF) | ((ImU32)a << 24), (c1 & 0x00FFFFFF) | ((ImU32)a << 24), 0);
}

float draw_header()
{
    const float u = ImGui::GetFontSize() / 17.0f;
    const float H = 72 * u;
    ImDrawList* dl = ImGui::GetWindowDrawList();
    const ImVec2 o = ImGui::GetWindowPos();
    const float W = ImGui::GetWindowWidth();
    const ImGuiID id = ImGui::GetID("shell_header");

    // Brand: emblem (plays the little scene when clicked) and the wordmark, when there is room for it.
    const float mark = 38 * u;
    const ImVec2 mark_at(o.x + 36 * u, o.y + (H - mark) * 0.5f);
    ImGui::SetCursorScreenPos(mark_at);
    ui::app_mark(mark);
    ImGui::SetCursorScreenPos(mark_at);
    if (ImGui::InvisibleButton("brand_mark", ImVec2(mark, mark))) {
        start_easter_egg();
    }
    if (ImGui::IsItemHovered()) {
        ImGui::SetMouseCursor(ImGuiMouseCursor_Hand);
    }

    const char* names[] = { tx("Modlarım", "My Mods"), tx("Harici Modlar", "External Mods"), tx("Kayıtlar", "Saves"), tx("Eşya Ver", "Give Items"), tx("Co-op"), tx("Günlük", "Log"), tx("Ayarlar", "Settings") };
    ImFont* tf = ui::value_font();
    const float ts = tf->FontSize, sp = 1.6f * u, gap = 34 * u;
    std::string up[7];
    float tw[7], total = -gap;
    for (int i = 0; i < 7; ++i) {
        up[i] = upper_tr(names[i]);
        tw[i] = ui::tracked_width(tf, ts, up[i].c_str(), sp);
        total += tw[i] + gap;
    }

    ImFont* bf = ui::brand_font();
    const float bs = bf->FontSize * 0.78f;
    const char* brand = "ELDEN MOD";
    const float bw = ui::tracked_width(bf, bs, brand, 2.2f * u);
    const float word_x = mark_at.x + mark + 14 * u;
    const float tabs_x = o.x + (W - total) * 0.5f;
    if (word_x + bw + 24 * u < tabs_x) {
        ui::tracked_text(dl, bf, bs, ImVec2(word_x, o.y + H * 0.5f - bs * 0.95f), ui::col::gold, brand, 2.2f * u);
        ImFont* sf = ui::small_font();
        ui::tracked_text(dl, sf, sf->FontSize * 0.92f, ImVec2(word_x, o.y + H * 0.5f + 1 * u), ui::col::text2, "Manager", 1.2f * u);
    }

    float ul_x = 0, ul_w = 0;
    const float y = o.y + H - 15 * u; // the lit bar sits on this line
    if (g.game_dir) {
        float x = tabs_x;
        const float ty0 = o.y + (H - ts) * 0.5f - 2 * u;
        for (int i = 0; i < 7; ++i) {
            const bool active = g.tab == i;
            ImGui::SetCursorScreenPos(ImVec2(x - 10 * u, o.y + 8 * u));
            ImGui::PushID(i);
            const bool clicked = ImGui::InvisibleButton("tab", ImVec2(tw[i] + 20 * u, H - 16 * u));
            const bool hot = ImGui::IsItemHovered();
            const ImGuiID hid = ImGui::GetItemID();
            ImGui::PopID();
            if (hot) {
                ImGui::SetMouseCursor(ImGuiMouseCursor_Hand);
            }
            const float lit = std::max(ui::ease(hid + 1, active ? 1.0f : 0.0f, 14.0f), ui::ease(hid + 2, hot ? 1.0f : 0.0f, 22.0f, false));
            const ImU32 col = ui::mix(ui::col::text2, active ? ui::col::gold : ui::col::text, lit);
            const float ty = ty0 - 1.5f * u * lit; // the open page's title lifts a hair
            if (!active) { // under a hovered title a hairline grows out from its middle
                const float hv = ui::ease(hid + 3, hot ? 1.0f : 0.0f, 20.0f, false);
                if (hv > 0.01f) {
                    const float half = tw[i] * 0.5f * hv;
                    dl->AddRectFilledMultiColor(ImVec2(x + tw[i] * 0.5f - half, y), ImVec2(x + tw[i] * 0.5f, y + 1), 0, ui::with_alpha(ui::col::accent, 0.45f * hv), ui::with_alpha(ui::col::accent, 0.45f * hv), 0);
                    dl->AddRectFilledMultiColor(ImVec2(x + tw[i] * 0.5f, y), ImVec2(x + tw[i] * 0.5f + half, y + 1), ui::with_alpha(ui::col::accent, 0.45f * hv), 0, 0, ui::with_alpha(ui::col::accent, 0.45f * hv));
                }
            }
            if (active) {
                ul_x = x;
                ul_w = tw[i];
            }
            ui::tracked_text(dl, tf, ts, ImVec2(x, ty), col, up[i].c_str(), sp);
            float count_w = 0; // a count hangs off its title; the divider then moves out of its way
            const int count = i == TabMods ? (int)g.mods.size() : i == TabCoop && coop_has_update() ? 1 : 0; // co-op: an update waits
            if (count > 0) {
                char n[16];
                snprintf(n, sizeof(n), "%d", count);
                ImFont* sf = ui::small_font();
                count_w = sf->CalcTextSizeA(sf->FontSize * 0.8f, FLT_MAX, 0, n).x + 3 * u;
                dl->AddText(sf, sf->FontSize * 0.8f, ImVec2(x + tw[i] + 3 * u, ty - 4 * u), ui::with_alpha(ui::col::accent, 0.55f + 0.3f * lit), n);
            }
            if (clicked && !active) {
                open_tab(i);
            }
            if (i < 6) {
                ui::diamond(dl, ImVec2(x + tw[i] + count_w + (gap - count_w) * 0.5f, ty0 + ts * 0.55f), 2.2f * u, ui::with_alpha(ui::col::frame, 0.55f));
            }
            x += tw[i] + gap;
        }
    }

    // The rail along the foot of the header, and on it the lit bar of the open page. The bar's two ends are springs of
    // different stiffness: the end it travels toward runs ahead, the other trails, so it stretches while it crosses and
    // draws back in when it lands. A little light pours up from it onto the title, and a bright tip leads the way.
    const float line_a = o.y + H - 0.5f;
    dl->AddRectFilledMultiColor(ImVec2(o.x, line_a), ImVec2(o.x + W * 0.5f, line_a + 1), 0, ui::with_alpha(ui::col::frame, 0.7f), ui::with_alpha(ui::col::frame, 0.7f), 0);
    dl->AddRectFilledMultiColor(ImVec2(o.x + W * 0.5f, line_a), ImVec2(o.x + W, line_a + 1), ui::with_alpha(ui::col::frame, 0.7f), 0, 0, ui::with_alpha(ui::col::frame, 0.7f));
    if (g.game_dir && ul_w > 0) {
        ui::stretch_bar(id, ul_x, ul_x + ul_w, y);
    }
    ImGui::SetCursorScreenPos(ImVec2(o.x, o.y + H));
    return H;
}

float footer_height()
{
    const float u = ImGui::GetFontSize() / 17.0f;
    return ImGui::GetFrameHeight() + 30 * u;
}

void draw_footer(float height)
{
    const float u = ImGui::GetFontSize() / 17.0f;
    ImDrawList* dl = ImGui::GetWindowDrawList();
    const ImVec2 o = ImGui::GetWindowPos();
    const float W = ImGui::GetWindowWidth();
    const float top = o.y + ImGui::GetWindowHeight() - height;
    const float fh = ImGui::GetFrameHeight();
    const float y0 = top + (height - fh) * 0.5f;
    ui::gradient_rect(dl, ImVec2(o.x, top), ImVec2(o.x + W, top + height), IM_COL32(0, 0, 0, 0), IM_COL32(0, 0, 0, 120), 0);
    dl->AddRectFilledMultiColor(ImVec2(o.x, top), ImVec2(o.x + W * 0.5f, top + 1), 0, ui::with_alpha(ui::col::frame, 0.7f), ui::with_alpha(ui::col::frame, 0.7f), 0);
    dl->AddRectFilledMultiColor(ImVec2(o.x + W * 0.5f, top), ImVec2(o.x + W, top + 1), ui::with_alpha(ui::col::frame, 0.7f), 0, 0, ui::with_alpha(ui::col::frame, 0.7f));

    // Right: the two actions, the lit one last. Widths are fixed so the bar does not jump when the label changes.
    const float pad = 36 * u, bw_add = 130 * u, bw_launch = 210 * u, bgap = 12 * u;
    float right = o.x + W - pad;
    if (g.game_dir) {
        right -= bw_launch;
        ImGui::SetCursorScreenPos(ImVec2(right, y0));
        ui::set_next_button_width(bw_launch);
        draw_launch_button();
        right -= bgap + bw_add;
        ImGui::SetCursorScreenPos(ImVec2(right, y0));
        ui::set_next_button_width(bw_add);
        draw_add_button();
        right -= bgap;
    }

    // Left: whether the game runs, where it lives, and the way to change that.
    float x = o.x + pad;
    ImFont* sf = ui::small_font();
    ImGui::PushFont(sf);
    const float line = ImGui::GetTextLineHeight();
    ImGui::SetCursorScreenPos(ImVec2(x, top + (height - line) * 0.5f));
    ui::dot(g.running ? ui::Tone::Green : ui::Tone::Grey);
    ImGui::SameLine();
    ui::text2(g.running ? tx("Oyun çalışıyor", "Game running") : tx("Oyun kapalı", "Game closed"));
    ImGui::PopFont();
    if (g.game_dir) {
        const float state_w = 120 * u;
        x += state_w;
        const char* change = tx("Klasörü değiştir", "Change folder");
        const float cw = ImGui::CalcTextSize(change).x + ImGui::GetStyle().FramePadding.x * 2 + 8 * u;
        const float path_w = std::max(60 * u, right - x - cw - bgap);
        ImGui::PushFont(sf);
        ImGui::SetCursorScreenPos(ImVec2(x, top + (height - line) * 0.5f));
        ui::text2_clipped(u8(g.game_dir->native()), path_w);
        ImGui::PopFont();
        if (right - x > cw + 70 * u) {
            ImGui::SetCursorScreenPos(ImVec2(x + path_w + bgap, y0));
            ui::set_next_button_width(cw);
            if (ui::button(change)) {
                choose_game_dir();
            }
        }
    } else {
        ImGui::SetCursorScreenPos(ImVec2(x + 120 * u, y0));
        if (ui::button(tx("Oyun klasörünü seç", "Choose the game folder"))) {
            choose_game_dir();
        }
    }
    ImGui::SetCursorScreenPos(ImVec2(o.x, top));
}
