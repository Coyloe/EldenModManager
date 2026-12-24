// "Modlarım", left side: search box, the list (favorites, folders, the rest) and its right-click menus.
#define IMGUI_DEFINE_MATH_OPERATORS
#include "manager/lang.h"
#include "app_state.h"
#include "mod_dialogs.h"
#include "theme.h"
#include "unroll.h"

#include <algorithm>
#include <cmath>
#include <functional>
#include <imgui.h>
#include <imgui_internal.h> // TablePushBackgroundChannel: a folder header spans every column

namespace {

char g_query[128];
bool g_coop = false; // drawing the co-op page: its own switches
bool g_typing = false; // the search box has the keyboard
std::vector<std::pair<std::string, mgr::ModKind>> g_order, g_order_next; // the rows as drawn, for the arrow keys; last frame's, this frame's
bool g_show_picked = false; // the arrow keys chose a row: scroll it into view

// Dragging a row: it goes to the gold line shown between two others of its kind.
struct RowDrag {
    std::string name;
    mgr::ModKind kind;
};
RowDrag g_drag;
constexpr char k_drag[] = "emm_mod_row";

// Its place among the mods of its kind: priority of a file mod, load order of a DLL mod.
int place_of(const std::string& name, mgr::ModKind kind)
{
    int at = 0;
    for (const auto& o : g.mods) {
        if (o.kind == kind) {
            if (o.name == name) {
                return at;
            }
            ++at;
        }
    }
    return -1;
}

std::function<void()> g_after;  // a click in the list, applied after the table: it replaces what the rows still read

void star(ImDrawList* dl, ImVec2 c, float r, bool on)
{
    ImVec2 p[10];
    for (int i = 0; i < 10; ++i) {
        const float a = -IM_PI * 0.5f + IM_PI * 0.2f * (float)i, d = i % 2 ? r * 0.45f : r;
        p[i] = ImVec2(c.x + std::cos(a) * d, c.y + std::sin(a) * d);
    }
    const float fade = ImGui::GetStyle().Alpha;
    if (on) {
        dl->AddConcavePolyFilled(p, 10, ui::with_alpha(ui::col::accent, fade));
    } else {
        dl->AddPolyline(p, 10, ui::with_alpha(ui::col::text2, fade), ImDrawFlags_Closed, std::max(1.0f, r * 0.14f));
    }
}

// Favoriting: the star pops (small, overshoots, settles), a ring of gold spreads out and eight sparks fly off it.
// It is keyed by the mod, not the row: the mod jumps into "Favoriler" the moment it is starred, and the burst follows it.
std::string g_burst_key;
bool g_burst_off = false; // the burst is an un-starring: only a quick dip, no sparks
double g_burst_at = -10;
constexpr float k_burst_len = 0.62f;

std::string burst_key(const mgr::ModEntry& m)
{
    return std::to_string((int)m.kind) + ":" + m.name;
}

float burst_age(const mgr::ModEntry& m) // seconds since this mod was starred, or -1
{
    if (!ui::animations || g_burst_key != burst_key(m)) {
        return -1;
    }
    const float age = (float)(ImGui::GetTime() - g_burst_at);
    return age >= 0 && age < k_burst_len ? age : -1;
}

float burst_scale(float age) // 0.45 -> 1.4 (overshoot) -> 1
{
    if (age < 0) {
        return 1.0f;
    }
    if (g_burst_off) { // 1 -> 0.7 -> 1
        return 1.0f - 0.3f * std::sin(std::min(age / 0.22f, 1.0f) * IM_PI);
    }
    const float t = std::min(age / 0.34f, 1.0f);
    const float c1 = 2.2f, c3 = c1 + 1;
    const float back = 1 + c3 * std::pow(t - 1, 3.0f) + c1 * std::pow(t - 1, 2.0f); // ease-out-back
    return 0.45f + 0.55f * back;
}

void draw_burst(ImVec2 c, float r, float age)
{
    ImDrawList* dl = ImGui::GetForegroundDrawList();
    const float t = age / k_burst_len, out = 1 - std::pow(1 - t, 3.0f);
    dl->AddCircleFilled(c, r * (1.2f + 1.6f * out), ui::with_alpha(ui::col::accent_hot, 0.20f * (1 - t) * (1 - t)), 24);
    dl->AddCircle(c, r * (0.9f + 2.4f * out), ui::with_alpha(ui::col::accent_hot, 0.85f * (1 - t)), 32, std::max(1.0f, r * 0.16f * (1 - t)));
    for (int i = 0; i < 8; ++i) {
        const float a = IM_PI * 0.25f * i + 0.2f;
        const float d = r * (0.8f + (i % 2 ? 2.0f : 2.8f) * out);
        const float fade = 1 - std::pow(t, 1.6f);
        dl->AddCircleFilled(ImVec2(c.x + std::cos(a) * d, c.y + std::sin(a) * d), r * (i % 2 ? 0.14f : 0.19f) * (1 - 0.6f * t),
            ui::with_alpha(i % 2 ? ui::col::accent : ui::col::accent_hot, fade), 10);
    }
}

// The row that changes place when starred or un-starred: a copy of it glides from the old place to the new one on the
// foreground layer while the real row waits (invisible) and then fades in as the copy lands (0.36 s).
// Un-starring also lets a few dim sparks fall from the old star.
struct Ghost {
    bool active = false, off = false;
    std::string key, name;
    double t0 = 0;
    int frame = 0, taken = -1;
    ImVec2 from_min, from_max, star_from;
    float from_text_x = 0, to_text_x = 0, text_dy = 0; // where the name is drawn: at the start, at the end, below the row top
};
Ghost g_ghost;
constexpr float k_glide = 0.36f, k_ghost_len = 0.7f;

void draw_ghost(const Ghost& gh, float to_y, float age, float u, ImVec2 clip0, ImVec2 clip1)
{
    ImDrawList* dl = ImGui::GetForegroundDrawList();
    dl->PushClipRect(clip0, clip1, true);
    const float h = gh.from_max.y - gh.from_min.y;
    const float t = std::clamp(age / k_glide, 0.0f, 1.0f), e = 1.0f - std::pow(1.0f - t, 3.0f);
    const float land = std::clamp((age - k_glide) / 0.10f, 0.0f, 1.0f); // the copy fades as the real row appears
    if (land < 1.0f) {
        const float y = gh.from_min.y + (to_y - gh.from_min.y) * e;
        const float a = 1.0f - land;
        const ImVec2 p0(gh.from_min.x, y), p1(gh.from_max.x, y + h);
        dl->AddRectFilled(p0, p1, ui::with_alpha(ui::col::card_top, 0.98f * a));
        dl->AddRectFilled(p0, p1, ui::with_alpha(ui::col::accent, 0.10f * a));
        dl->AddRectFilled(p0, ImVec2(p0.x + 3 * u, p1.y), ui::with_alpha(ui::col::accent, a));
        dl->AddRect(p0, p1, ui::with_alpha(ui::col::accent, 0.55f * a));
        dl->AddText(ImVec2(gh.from_text_x + (gh.to_text_x - gh.from_text_x) * e, y + gh.text_dy), ui::with_alpha(ui::col::text, a), gh.name.c_str());
        const float sx = gh.star_from.x, sy = y + (gh.star_from.y - gh.from_min.y);
        const float tone = gh.off ? 1.0f - t : t; // the star fills as it rises, empties as it falls
        star(dl, ImVec2(sx, sy), 9 * u, tone > 0.5f);
        dl->AddCircleFilled(ImVec2(sx, sy), 14 * u * (1 - t) , ui::with_alpha(ui::col::accent_hot, 0.18f * (1 - t) * a), 20);
    }
    if (gh.off && age < 0.6f) { // a few dim sparks drop from where the star was
        for (int i = 0; i < 6; ++i) {
            const float dir = IM_PI * (0.15f + 0.7f * i / 5.0f);
            const float v = (26 + 14 * (i % 3)) * u;
            const ImVec2 p(gh.star_from.x + std::cos(dir + IM_PI) * v * age * 1.6f, gh.star_from.y + std::sin(dir) * v * age + 90 * u * age * age);
            dl->AddCircleFilled(p, (2.2f - 1.2f * age) * u, ui::with_alpha(i % 2 ? ui::col::text2 : ui::col::accent, 0.85f * (1 - age / 0.6f)), 8);
        }
    }
    dl->PopClipRect();
}

std::string subtitle(const mgr::ModEntry& m)
{
    const std::string up = (mod_has_update(m) ? tx("  ·  güncelleme var", "  ·  update available") : "") + std::string(mgr::mod_note(g.library, m).empty() ? "" : tx("  ·  not var", "  ·  has a note"));
    const std::string version = mod_version(m).empty() ? "" : "  ·  " + mod_version(m);
    if (m.kind == mgr::ModKind::Dll) {
        return kind_label(m) + up + version;
    }
    return std::string(kind_label(m)) + "  ·  " + std::to_string(m.file_count) + tx_n((size_t)m.file_count, " dosya", " file", " files") + up + version;
}

void mod_menu(const mgr::ModEntry& m)
{
    if (!ui::begin_popup_context_item("menu")) {
        return;
    }
    if (ImGui::MenuItem(mgr::is_favorite(g.library, m) ? tx("Favorilerden çıkar", "Remove from favorites") : tx("Favorilere ekle", "Add to favorites"))) {
        g_after = [m] { mgr::toggle_favorite(g.library, m), save_library(); };
    }
    if (ui::begin_menu(tx("Klasöre taşı", "Move to folder"))) {
        const std::string current = mgr::folder_of(g.library, m);
        ImGui::PushID("folders"); // a folder may be called "Yeni klasör…" too
        for (const auto& f : g.library.folders) {
            if (ImGui::MenuItem(f.c_str(), nullptr, f == current)) {
                g_after = [m, f] { mgr::move_to_folder(g.library, m, f), save_library(); };
            }
        }
        ImGui::PopID();
        if (!g.library.folders.empty()) {
            ImGui::Separator();
        }
        if (ImGui::MenuItem(tx("Yeni klasör…", "New folder…"))) {
            ask(Ask::NewFolder, m);
        }
        if (ImGui::MenuItem(tx("Klasörden çıkar", "Remove from folder"), nullptr, false, !current.empty())) {
            g_after = [m] { mgr::move_to_folder(g.library, m, ""), save_library(); };
        }
        ui::end_menu();
    }
    if (mod_has_page(m) && ImGui::MenuItem(tx("Sayfasını aç", "Open its page"))) {
        open_mod_page(m);
    }
    if (ImGui::MenuItem(tx("Yeniden adlandır…", "Rename…"), nullptr, false, !g.running)) {
        ask(Ask::RenameMod, m);
    }
    if (ImGui::MenuItem(tx("Kaldır…", "Remove…"), nullptr, false, !g.running)) {
        ask(Ask::DeleteMod, m);
    }
    if (m.kind == mgr::ModKind::Files && (g_coop ? g.coop_conflict_count : g.conflict_count).count(m.name)) {
        const int idx = place_of(m.name, m.kind); // 0 already wins every shared file
        ImGui::Separator();
        if (ImGui::MenuItem(tx("Öne al", "Move up"), nullptr, false, !g.running && idx > 0)) {
            g_after = [m, idx] { after_change(mgr::move_mod(*g.game_dir, m, -idx), tx("Öne alma", "Move up")); };
        }
        ImGui::SetItemTooltip(tx("Çakışan dosyalarda bu modunki kullanılır", "This mod's files win when files conflict"));
    }
    ui::end_popup();
}

// After a row's Selectable: the row can be dragged, and another one dropped above or below it.
void row_drag(const mgr::ModEntry& m, ImVec2 row_min, ImVec2 row_max)
{
    if (g_coop || g.running) { // the co-op list has no order of its own
        return;
    }
    const float u = ImGui::GetFontSize() / 17.0f;
    ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(12 * u, 8 * u));
    if (ImGui::BeginDragDropSource(ImGuiDragDropFlags_SourceNoHoldToOpenOthers)) {
        g_drag = { m.name, m.kind };
        ImGui::SetDragDropPayload(k_drag, "", 1);
        ImGui::TextUnformatted(shown_name(m).c_str());
        ImGui::EndDragDropSource();
    }
    ImGui::PopStyleVar();
    if (!ImGui::BeginDragDropTarget()) {
        return;
    }
    const bool below = ImGui::GetIO().MousePos.y > (row_min.y + row_max.y) * 0.5f;
    const int from = place_of(g_drag.name, g_drag.kind), over = place_of(m.name, m.kind);
    const int to = from < 0 || over < 0 || g_drag.kind != m.kind ? from : over + (below ? 1 : 0) - (from < over + (below ? 1 : 0) ? 1 : 0);
    if (to != from) {
        if (const ImGuiPayload* p = ImGui::AcceptDragDropPayload(k_drag, ImGuiDragDropFlags_AcceptBeforeDelivery | ImGuiDragDropFlags_AcceptNoDrawDefaultRect)) {
            const float y = below ? row_max.y : row_min.y;
            ImDrawList* dl = ImGui::GetForegroundDrawList(); // the next row would paint over it
            dl->AddRectFilled(ImVec2(row_min.x, y - 1.5f * u), ImVec2(row_max.x, y + 1.5f * u), ui::col::accent_hot);
            ui::diamond(dl, ImVec2(row_min.x, y), 5 * u, ui::col::accent_hot);
            if (p->IsDelivery()) {
                g_after = [name = g_drag.name, kind = g_drag.kind, delta = to - from] {
                    for (const mgr::ModEntry& o : g.mods) {
                        if (o.name == name && o.kind == kind) {
                            const mgr::ModEntry moved = o; // the rescan replaces g.mods
                            after_change(mgr::move_mod(*g.game_dir, moved, delta), tx("Sıra değiştirme", "Changing the order"));
                            break;
                        }
                    }
                };
            }
        }
    }
    ImGui::EndDragDropTarget();
}

void switch_mod(const mgr::ModEntry& m)
{
    const auto set = g_coop ? mgr::set_coop_enabled : mgr::set_enabled;
    g_after = [m, set] { after_change(set(*g.game_dir, m, !m.enabled), tx("Açma/kapatma", "Switching on/off")); };
}

// section: keeps the IDs apart when a favorite is listed in its folder too.
void mod_row(const mgr::ModEntry& m, const char* section, float indent)
{
    const float u = ImGui::GetFontSize() / 17.0f;
    const float row_h = std::floor(56 * u);
    // per mod, so a toggle never inherits another row's animation
    ImGui::PushID((std::string(section) + "/" + m.name + "#" + std::to_string((int)m.kind)).c_str());
    ImGui::TableNextRow(ImGuiTableRowFlags_None, row_h);
    // A row that was just starred / un-starred: its glide copy is on its way here (first matching row of the frame only).
    bool glide_here = false;
    float glide_age = 0, here_alpha = 1;
    if (g_ghost.active) {
        glide_age = (float)(ImGui::GetTime() - g_ghost.t0);
        if (glide_age >= k_ghost_len || !ui::animations) {
            g_ghost.active = false;
        } else if (ImGui::GetFrameCount() > g_ghost.frame && g_ghost.taken != ImGui::GetFrameCount() && g_ghost.key == burst_key(m)) {
            g_ghost.taken = ImGui::GetFrameCount();
            glide_here = true;
            here_alpha = std::clamp((glide_age - k_glide) / 0.10f, 0.0f, 1.0f);
        }
    }
    const float glide_to_y = ImGui::GetCurrentTable()->RowPosY1;
    ImGui::PushStyleVar(ImGuiStyleVar_Alpha, ImGui::GetStyle().Alpha * ui::reveal(4 + ImGui::TableGetRowIndex()) * here_alpha);
    if (is_selected(m) && here_alpha >= 1.0f) {
        ImGui::TableSetBgColor(ImGuiTableBgTarget_RowBg0, ui::col::selection);
    }
    ImGui::TableSetColumnIndex(0);
    const ImVec2 top = ImGui::GetCursorPos();
    ImGui::PushStyleVar(ImGuiStyleVar_ItemSpacing, ImVec2(ImGui::GetStyle().ItemSpacing.x, 0)); // the hit box stays inside the row
    const bool picked = ImGui::Selectable("##row", false, ImGuiSelectableFlags_SpanAllColumns | ImGuiSelectableFlags_AllowOverlap, ImVec2(0, row_h));
    ImGui::PopStyleVar();
    const ImVec2 row_min = ImGui::GetItemRectMin(), row_max = ImGui::GetItemRectMax();
    if (std::find(g_order_next.begin(), g_order_next.end(), std::pair(m.name, m.kind)) == g_order_next.end()) { // a favorite can be in its folder too
        g_order_next.push_back({ m.name, m.kind });
        if (g_show_picked && is_selected(m)) {
            g_show_picked = false;
            ImGui::ScrollToItem(ImGuiScrollFlags_KeepVisibleEdgeY);
        }
    }
    row_drag(m, row_min, row_max);
    ui::row_hover(is_selected(m));
    if (picked) {
        g.selected = m.name;
        g.selected_kind = m.kind;
    }
    ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(12 * u, 10 * u));
    mod_menu(m);
    ImGui::PopStyleVar();
    auto center = [&](float h) { ImGui::SetCursorPosY(top.y + (row_h - h) * 0.5f); };

    ImGui::SetCursorPosX(top.x);
    center(ImGui::GetFrameHeight() * 0.82f);
    // Held back by EAC: dimmed but in its place, and it still works for the next session without EAC.
    ImGui::PushStyleVar(ImGuiStyleVar_Alpha, ImGui::GetStyle().Alpha * (mods_held(g_coop) && !g.running ? 0.4f : 1.0f));
    const bool flipped = ui::toggle("on", m.enabled, !g.running);
    ImGui::PopStyleVar();
    if (flipped) {
        switch_mod(m);
    }

    ImGui::TableSetColumnIndex(1);
    const float text_h = ImGui::GetTextLineHeight() + ImGui::GetStyle().ItemSpacing.y * 0.3f + ui::small_font()->FontSize;
    center(text_h);
    const float x = ImGui::GetCursorPosX() + indent;
    const float star_box = 28 * u;
    const float name_w = ImGui::GetContentRegionAvail().x - indent - star_box - ImGui::GetStyle().ItemSpacing.x;
    ImGui::SetCursorPosX(x);
    const ImVec2 name_at = ImGui::GetCursorScreenPos(); // the glide copy writes the name exactly here
    if (glide_here) {
        g_ghost.to_text_x = name_at.x;
    }
    ui::text_clipped(shown_name(m), name_w); // long names end in "…" inside the column; the full name on hover
    ImGui::SetCursorPos(ImVec2(x, ImGui::GetCursorPosY() - ImGui::GetStyle().ItemSpacing.y * 0.7f));
    ImGui::PushFont(ui::small_font());
    ui::text2_clipped(subtitle(m), name_w);
    ImGui::PopFont();

    const bool favorite = mgr::is_favorite(g.library, m);
    ImGui::SetCursorPos(ImVec2(x + name_w + ImGui::GetStyle().ItemSpacing.x, top.y + (row_h - star_box) * 0.5f));
    if (ImGui::InvisibleButton("fav", ImVec2(star_box, star_box))) {
        g_burst_key = burst_key(m);
        g_burst_off = favorite;
        if (ui::animations) {
            g_burst_at = ImGui::GetTime() + k_glide; // the burst waits for the row to land
            g_ghost = { true, favorite, burst_key(m), m.name, ImGui::GetTime(), ImGui::GetFrameCount(), -1, row_min, row_max,
                ImVec2(ImGui::GetItemRectMin().x + star_box * 0.5f, ImGui::GetItemRectMin().y + star_box * 0.5f), name_at.x, name_at.x,
                name_at.y - row_min.y };
        } else {
            g_burst_at = ImGui::GetTime();
        }
        g_after = [m] { mgr::toggle_favorite(g.library, m), save_library(); };
    }
    if (ImGui::IsItemHovered()) {
        ImGui::SetMouseCursor(ImGuiMouseCursor_Hand);
        ImGui::SetTooltip("%s", favorite ? tx("Favorilerden çıkar", "Remove from favorites") : tx("Favorilere ekle", "Add to favorites"));
    }
    const ImVec2 s0 = ImGui::GetItemRectMin();
    const ImVec2 star_c(s0.x + star_box * 0.5f, s0.y + star_box * 0.5f);
    // Only where the star is really on screen (a row scrolled out of the list is not clipped on the foreground layer),
    // and once per frame: the same mod can sit in "Favoriler" and in its folder.
    static int burst_frame = -1;
    const bool visible = ImGui::IsItemVisible() && burst_frame != ImGui::GetFrameCount();
    const float age = visible ? burst_age(m) : -1.0f;
    if (age >= 0) {
        burst_frame = ImGui::GetFrameCount();
    }
    star(ImGui::GetWindowDrawList(), star_c, 9 * u * burst_scale(age), favorite);
    if (age >= 0 && !g_burst_off) {
        draw_burst(star_c, 9 * u, age);
    }

    ImGui::TableSetColumnIndex(2);
    center(ImGui::GetFrameHeight());
    last_pill(m, true);

    ImGui::TableSetColumnIndex(3);
    center(ImGui::GetFrameHeight());
    const auto& counts = g_coop ? g.coop_conflict_count : g.conflict_count;
    auto clash = counts.find(m.name);
    if (m.kind == mgr::ModKind::Files && clash != counts.end()) {
        ui::pill((std::to_string(clash->second) + tx_n((size_t)clash->second, " dosya", " file", " files")).c_str(), ui::Tone::Orange, true);
    } else if (m.kind == mgr::ModKind::Files && (g_coop ? g.coop_combined : g.combined).count(m.name)) {
        ui::pill(tx("Birleşik", "Combined"), ui::Tone::Green, true);
    } else {
        ImGui::AlignTextToFramePadding();
        ui::text2_centered("—");
    }
    ImGui::PopStyleVar();
    if (glide_here) {
        // Clipped to the scrolling body: below the frozen header row, so it never lands on top of "Mod / Son oturum".
        ImGuiTable* tbl = ImGui::GetCurrentTable();
        const float body_top = tbl->BgClipRect.Min.y;
        if (glide_to_y < body_top && glide_age < 0.1f) { // the new place is scrolled out of sight above: bring it into view
            ImGuiWindow* win = tbl->InnerWindow;
            ImGui::SetScrollY(win, std::max(0.0f, win->Scroll.y - (body_top - glide_to_y) - 12 * u));
        }
        draw_ghost(g_ghost, glide_to_y, glide_age, u, ImVec2(tbl->InnerClipRect.Min.x, body_top), tbl->InnerClipRect.Max);
    }
    ImGui::PopID();
}

// A 36 px section row across the whole table. open: 0..1 turns the arrow; nullptr draws the favorites star instead.
// Returns true when clicked (folders only).
bool header_row(const std::string& name, size_t count, const float* open)
{
    const float u = ImGui::GetFontSize() / 17.0f;
    const float h = std::floor(36 * u);
    ImGui::TableNextRow(ImGuiTableRowFlags_None, h);
    ImGui::TableSetBgColor(ImGuiTableBgTarget_RowBg0, ui::col::card_foot);
    ImGui::TableSetColumnIndex(0);
    ImGui::PushStyleVar(ImGuiStyleVar_ItemSpacing, ImVec2(ImGui::GetStyle().ItemSpacing.x, 0));
    const bool clicked = ImGui::Selectable("##head", false,
        ImGuiSelectableFlags_SpanAllColumns | (open ? 0 : ImGuiSelectableFlags_Disabled), ImVec2(0, h));
    ImGui::PopStyleVar();
    if (open) {
        ui::row_hover();
    }
    const ImVec2 r0 = ImGui::GetItemRectMin(), r1 = ImGui::GetItemRectMax();
    const ImVec2 icon(r0.x + 18 * u, (r0.y + r1.y) * 0.5f);
    ImGui::TablePushBackgroundChannel();
    ImDrawList* dl = ImGui::GetWindowDrawList();
    if (open) {
        ui::chevron(dl, icon, 5 * u, *open * IM_PI * 0.5f, ui::col::text2); // points right when closed, down when open
    } else {
        star(dl, icon, 8 * u, true);
    }
    const float y = icon.y - ImGui::GetFontSize() * 0.5f;
    const std::string number = std::to_string(count);
    const float name_x = r0.x + 34 * u;
    const float name_max = r1.x - name_x - ImGui::CalcTextSize(number.c_str()).x - 24 * u;
    const float name_w = std::min(ImGui::CalcTextSize(name.c_str()).x, name_max);
    const ImVec4 clip(name_x, r0.y, name_x + name_w, r1.y);
    dl->AddText(ImGui::GetFont(), ImGui::GetFontSize(), ImVec2(name_x, y), ui::col::text, name.c_str(), nullptr, 0, &clip);
    dl->AddText(ImVec2(name_x + name_w + 10 * u, y), ui::col::text2, number.c_str());
    ImGui::TablePopBackgroundChannel();
    return clicked;
}

void folder_section(const std::string& folder, const std::vector<const mgr::ModEntry*>& mods, bool searching)
{
    const float u = ImGui::GetFontSize() / 17.0f;
    ImGui::PushID(("folder/" + folder).c_str());
    const bool open = searching || !closed_folders.count(folder);
    // Unrolls and rolls up on the same clock as the other lists; a search shows its matches at once.
    float k = 1.0f;
    if (!searching) {
        ImGuiStorage* st = ImGui::GetStateStorage();
        const ImGuiID key = ImGui::GetID("open_t");
        float t = st->GetFloat(key, open ? 1.0f : 0.0f);
        const float step = ui::animations ? ImGui::GetIO().DeltaTime / (open ? ui::k_unroll_open : ui::k_unroll_close) : 1.0f;
        t = open ? std::min(1.0f, t + step) : std::max(0.0f, t - step);
        st->SetFloat(key, t);
        k = ui::unroll_ease(t, open);
    }
    if (header_row(folder, mods.size(), &k) && !searching) {
        if (!closed_folders.erase(folder)) {
            closed_folders.insert(folder);
        }
    }
    ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(12 * u, 10 * u));
    if (ui::begin_popup_context_item("menu")) {
        if (ImGui::MenuItem(tx("Yeniden adlandır…", "Rename…"))) {
            ask(Ask::RenameFolder, {}, folder);
        }
        if (ImGui::MenuItem(tx("Klasörü sil…", "Delete folder…"))) {
            ask(Ask::DeleteFolder, {}, folder);
        }
        ui::end_popup();
    }
    ImGui::PopStyleVar();
    ImGui::PopID();

    const float row_h = std::floor(56 * u);
    const float reveal = k * row_h * (float)mods.size();
    for (size_t i = 0; i < mods.size(); ++i) {
        const float room = reveal - row_h * (float)i;
        if (room < row_h - 0.5f) {
            if (room >= 1) { // the row sliding open
                ImGui::TableNextRow(ImGuiTableRowFlags_None, room);
            }
            break;
        }
        mod_row(*mods[i], ("in/" + folder).c_str(), 14 * u);
    }
}

// Arrow keys choose a row; Enter flips the chosen mod's switch.
void handle_keys()
{
    const auto it = std::find_if(g_order.begin(), g_order.end(), [](const auto& r) { return r.first == g.selected && r.second == g.selected_kind; });
    const int at = it == g_order.end() ? -1 : (int)(it - g_order.begin());
    if (const int to = ui::list_key(at, (int)g_order.size(), g_typing); to >= 0) {
        g.selected = g_order[to].first;
        g.selected_kind = g_order[to].second;
        g_show_picked = true;
    } else if (at >= 0 && !g.running && ui::list_enter()) {
        for (const auto& m : g_coop ? g.coop_mods : g.mods) {
            if (is_selected(m)) {
                switch_mod(m);
            }
        }
    }
}

// A dragged row near the top or bottom edge scrolls the list.
void scroll_while_dragging()
{
    const ImGuiPayload* p = ImGui::GetDragDropPayload();
    if (!p || !p->IsDataType(k_drag)) {
        return;
    }
    const float u = ImGui::GetFontSize() / 17.0f, y = ImGui::GetIO().MousePos.y, zone = 40 * u;
    ImGuiTable* t = ImGui::GetCurrentTable();
    const float over = y < t->BgClipRect.Min.y + zone ? y - t->BgClipRect.Min.y - zone : y > t->InnerClipRect.Max.y - zone ? y - t->InnerClipRect.Max.y + zone : 0.0f;
    if (over != 0) {
        ImGuiWindow* win = t->InnerWindow;
        ImGui::SetScrollY(win, std::clamp(win->Scroll.y + std::clamp(over, -zone, zone) * 12 * ImGui::GetIO().DeltaTime, 0.0f, win->ScrollMax.y));
    }
}

void draw_rows()
{
    handle_keys();
    g_order_next.clear();
    const float u = ImGui::GetFontSize() / 17.0f;
    const std::wstring query = fold(g_query);
    const bool searching = !query.empty();
    std::vector<const mgr::ModEntry*> shown, favorites, loose;
    for (const auto& m : g_coop ? g.coop_mods : g.mods) {
        if (searching && fold(m.name).find(query) == std::wstring::npos) {
            continue;
        }
        shown.push_back(&m);
        if (mgr::is_favorite(g.library, m)) {
            favorites.push_back(&m);
        } else if (mgr::folder_of(g.library, m).empty()) {
            loose.push_back(&m);
        }
    }
    if (!favorites.empty()) {
        ImGui::PushID("favorites");
        header_row(tx("Favoriler", "Favorites"), favorites.size(), nullptr);
        ImGui::PopID();
        for (const auto* m : favorites) {
            mod_row(*m, "fav", 14 * u);
        }
    }
    for (const auto& folder : g.library.folders) {
        std::vector<const mgr::ModEntry*> inside;
        std::copy_if(shown.begin(), shown.end(), std::back_inserter(inside),
            [&](const mgr::ModEntry* m) { return mgr::folder_of(g.library, *m) == folder; });
        if (!searching || !inside.empty()) {
            folder_section(folder, inside, searching);
        }
    }
    for (const auto* m : loose) {
        mod_row(*m, "loose", 0);
    }
    if (shown.empty()) {
        ImGui::TableNextRow(ImGuiTableRowFlags_None, std::floor(56 * u));
        ImGui::TableSetColumnIndex(1);
        ImGui::SetCursorPosY(ImGui::GetCursorPosY() + 18 * u);
        ui::text2(tx("Eşleşen mod yok", "No matching mod"));
    }
    g_order.swap(g_order_next);
    scroll_while_dragging();
}

void draw_table()
{
    const ImGuiTableFlags flags = ImGuiTableFlags_ScrollY | ImGuiTableFlags_BordersInnerH | ImGuiTableFlags_PadOuterX;
    ImGuiStorage* const storage = ImGui::GetStateStorage();
    const ImGuiID scroll_key = ImGui::GetID("mods");
    if (!ImGui::BeginTable("mods", 4, flags, ImVec2(list_width("mods"), 0))) {
        return;
    }
    const float toggle_w = ImGui::GetFrameHeight() * 0.82f * 1.65f;
    note_scroll(storage, scroll_key);
    ImGui::TableSetupScrollFreeze(0, 1);
    ImGui::TableSetupColumn("", ImGuiTableColumnFlags_WidthFixed, toggle_w);
    ImGui::TableSetupColumn(tx("Mod"), ImGuiTableColumnFlags_WidthStretch);
    ImGui::TableSetupColumn(tx("Son oturum", "Last session"), ImGuiTableColumnFlags_WidthFixed, ImGui::CalcTextSize(tx("Son oturum   ", "Last session   ")).x * 1.2f);
    ImGui::TableSetupColumn(tx("Çakışma", "Conflict"), ImGuiTableColumnFlags_WidthFixed, ImGui::CalcTextSize(tx("Çakışma   ", "Conflict   ")).x * 1.3f);
    ImGui::PushFont(ui::small_font());
    ImGui::PushStyleColor(ImGuiCol_Text, ImGui::ColorConvertU32ToFloat4(ui::col::text2));
    ui::table_headers(0b1100); // status pills sit centred under their headers
    ImGui::PopStyleColor();
    ImGui::PopFont();
    // Rows set their own height (56 px mods, 36 px sections).
    ImGui::PushStyleVar(ImGuiStyleVar_CellPadding, ImVec2(ImGui::GetStyle().CellPadding.x, 0));
    draw_rows();
    ImGui::PopStyleVar();
    ImGui::EndTable();
}

} // namespace

// Lower case for searching; I, İ, ı and i all match each other.
std::wstring fold(const std::string& s)
{
    std::wstring w = wide(s);
    std::replace(w.begin(), w.end(), L'İ', L'i');
    CharLowerBuffW(w.data(), (DWORD)w.size()); // Turkish letters too
    std::replace(w.begin(), w.end(), L'ı', L'i');
    return w;
}

// A magnifier on the left, a clear mark on the right, and a gold line growing along the foot while typing.
SearchBox draw_search_box(char* query, size_t size, float width, const char* hint)
{
    const float u = ImGui::GetFontSize() / 17.0f;
    const float h = std::floor(36 * u);
    ImGui::PushStyleVar(ImGuiStyleVar_FramePadding, ImVec2(38 * u, (h - ImGui::GetFontSize()) * 0.5f));
    ImGui::SetNextItemWidth(width);
    if (want_search_focus) {
        want_search_focus = false;
        ImGui::SetKeyboardFocusHere();
    }
    bool changed = ImGui::InputTextWithHint("##search", hint ? hint : tx("Mod ara…", "Search mods…"), query, size);
    ImGui::PopStyleVar();
    const bool typing = ImGui::IsItemActive();
    const ImVec2 f0 = ImGui::GetItemRectMin(), f1 = ImGui::GetItemRectMax();
    const ImGuiID id = ImGui::GetItemID();
    ImDrawList* dl = ImGui::GetWindowDrawList();
    const float lit = ui::ease(id + 31, typing ? 1.0f : 0.0f, 16.0f, false);
    const ImVec2 mc(f0.x + 19 * u, (f0.y + f1.y) * 0.5f - 1.5f * u);
    const ImU32 mcol = ui::mix(ui::col::text2, ui::col::accent_hot, lit);
    dl->AddCircle(mc, 5.2f * u, mcol, 20, std::fmax(1.4f, 1.5f * u));
    dl->AddLine(mc + ImVec2(3.8f, 3.8f) * u, mc + ImVec2(8.4f, 8.4f) * u, mcol, std::fmax(1.5f, 1.7f * u));
    if (lit > 0.01f) {
        const float cx = (f0.x + f1.x) * 0.5f, half = (f1.x - f0.x) * 0.5f * lit;
        const ImU32 gold = ui::with_alpha(ui::col::accent, 0.9f * lit);
        dl->AddRectFilledMultiColor(ImVec2(cx - half, f1.y - 2), ImVec2(cx, f1.y), 0, gold, gold, 0);
        dl->AddRectFilledMultiColor(ImVec2(cx, f1.y - 2), ImVec2(cx + half, f1.y), gold, 0, 0, gold);
    }
    if (query[0]) {
        const ImVec2 xc(f1.x - 18 * u, (f0.y + f1.y) * 0.5f);
        const bool over = ImGui::IsWindowHovered() && ImGui::IsMouseHoveringRect(xc - ImVec2(12, 12) * u, xc + ImVec2(12, 12) * u);
        const ImU32 xcol = ui::mix(ui::col::text2, ui::col::accent_hot, ui::ease(id + 32, over ? 1.0f : 0.0f, 22.0f, false));
        dl->AddLine(xc - ImVec2(4, 4) * u, xc + ImVec2(4, 4) * u, xcol, std::fmax(1.4f, 1.5f * u));
        dl->AddLine(xc + ImVec2(-4, 4) * u, xc + ImVec2(4, -4) * u, xcol, std::fmax(1.4f, 1.5f * u));
        if (over) {
            ImGui::SetMouseCursor(ImGuiMouseCursor_Hand);
            if (ImGui::IsMouseClicked(ImGuiMouseButton_Left)) {
                query[0] = 0;
                changed = true;
                if (ImGuiInputTextState* st = ImGui::GetInputTextState(id)) { // the click also opens the field, with the old text
                    st->ReloadUserBufAndMoveToEnd();
                }
            }
        }
    }
    return { h + ImGui::GetStyle().ItemSpacing.y, changed, typing };
}

void draw_mod_list(float width, float height, bool coop)
{
    g_coop = coop;
    const float u = ImGui::GetFontSize() / 17.0f;
    ImGui::BeginGroup();
    if (!g.mods.empty()) {
        const SearchBox box = draw_search_box(g_query, sizeof(g_query), width);
        height -= box.height;
        g_typing = box.active;
    }
    ui::begin_card("list", ImVec2(width, height));
    if (g.mods.empty()) {
        draw_empty_state(tx("Henüz mod yok", "No mods yet"),
            tx("Mod eklemek için .dll, .exe, .zip, .7z, .rar veya klasörü pencereye sürükle ya da \"Mod ekle\"ye bas.", "To add a mod, drag a .dll, .exe, .zip, .7z, .rar or folder onto the window, or press \"Add mod\"."), {}, false);
    } else {
        draw_table();
    }
    ui::end_card();
    ImGui::EndGroup();
    if (g_after) {
        g_after();
        g_after = nullptr;
    }
}
