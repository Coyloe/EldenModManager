// "Harici Modlar": mods in the game folder that this manager did not install (core: external.cpp).
// Toggle renames to/from .disabled, Kaldır sends the files to the Recycle Bin; ModEngine2 rows are read-only.
#include "manager/lang.h"
#include "app_state.h"
#include "theme.h"

#include <algorithm>
#include <imgui.h>
#include <imgui_internal.h> // ScrollToItem

// Motion helpers: mod_view.cpp (fade/slide, time-based ease-out cubic) and mod_scan.cpp (animated section).
bool anim_on();
float anim_ease(double t0, float delay, float dur);
int fx_begin(ImDrawList* dl);
void fx_end(ImDrawList* dl, int first, float alpha, float dy);
bool section_begin(ImGuiID id, bool open);
void section_end();

namespace {

using mgr::ExternalKind;
using mgr::ExternalMod;

char g_query[128];
bool g_typing = false; // the search box has the keyboard

// Gold flash (400 ms) on the row just switched; rows stagger in (25 ms apart, first 12, 6px, 180 ms) when the page opens.
std::string g_flash_name;
int g_flash_kind = -1;
double g_flash_t0 = -10;
double g_list_t0 = -10;
int g_list_frame = -10;

const char* kind_name(ExternalKind k)
{
    switch (k) {
    case ExternalKind::Tool: return tx("Araç", "Tool");
    case ExternalKind::Library: return tx("Kütüphane", "Library");
    case ExternalKind::UnknownDll: return "DLL";
    case ExternalKind::Executable: return tx("Program");
    case ExternalKind::ModEngine2: return "ModEngine2";
    }
    return "";
}

bool visible(const ExternalMod& m)
{
    return g.show_libs || m.kind != ExternalKind::Library;
}

bool can_toggle(const ExternalMod& m)
{
    return m.kind != ExternalKind::Executable && m.kind != ExternalKind::ModEngine2;
}

bool can_remove(const ExternalMod& m)
{
    return m.kind != ExternalKind::ModEngine2;
}

bool is_selected(const ExternalMod& m)
{
    return m.name == g.ext_selected && m.kind == g.ext_selected_kind;
}

const ExternalMod* selected_ext()
{
    for (const auto& m : g.external) {
        if (is_selected(m) && visible(m)) {
            return &m;
        }
    }
    return nullptr;
}

void after_change(bool ok, const char* what)
{
    g.message = ok ? "" : std::string(what) + tx(" yapılamadı (dosya kilitli, yazma izni yok ya da korunan bir dosya).", " failed (file locked, no write permission or a protected file).");
    rescan_external();
}

std::string subtitle(const ExternalMod& m)
{
    std::string s = kind_name(m.kind);
    if (!m.version.empty()) {
        s += "  ·  " + m.version;
    }
    if (m.files.size() > 1) {
        s += "  ·  " + std::to_string(m.files.size()) + tx_n(m.files.size(), " dosya", " file", " files");
    }
    return s;
}

void state_pill(const ExternalMod& m, bool centered = false)
{
    if (m.redundant) { // the row's switch already shows on / off
        ui::pill(tx("Gereksiz", "Unneeded"), ui::Tone::Orange, centered);
        return;
    }
    if (m.kind == ExternalKind::Executable) { // a program has no on/off state
        ImGui::AlignTextToFramePadding();
        ui::text2_centered("—");
        return;
    }
    ui::pill(m.enabled ? tx("Açık", "On") : tx("Kapalı", "Off"), m.enabled ? ui::Tone::Green : ui::Tone::Grey, centered);
}

void draw_detail_body(const ExternalMod& m)
{
    ui::title(m.name);
    ui::pill(kind_name(m.kind), ui::Tone::Info);
    if (m.kind != ExternalKind::Executable) {
        ImGui::SameLine();
        ui::pill(m.enabled ? tx("Açık", "On") : tx("Kapalı", "Off"), m.enabled ? ui::Tone::Green : ui::Tone::Grey);
    }
    if (m.redundant) {
        ImGui::SameLine();
        ui::pill(tx("Gereksiz", "Unneeded"), ui::Tone::Orange);
    }
    ImGui::Separator();
    if (m.redundant) {
        ImGui::PushStyleColor(ImGuiCol_Text, ImGui::ColorConvertU32ToFloat4(ui::col::orange));
        ui::field(tx("Gereksiz", "Unneeded"), tx("Bu araç yalnızca EAC'yi kapatır. Elden Mod Manager bunu zaten kendisi yapıyor: üstteki Anti-cheat "
                              "anahtarını kullan. Bu aracı kapatabilir ya da Kaldır ile silebilirsin.", "This tool only turns EAC off. Elden Mod Manager already does that: use the Anti-cheat switch at the top. You can turn this tool off, or delete it with Remove."));
        ImGui::PopStyleColor();
    }

    if (!m.version.empty()) {
        ui::field(tx("Sürüm", "Version"), m.version);
    }
    if (!m.detail.empty() && m.detail != m.name) {
        ui::field(m.kind == ExternalKind::ModEngine2 ? tx("Yol (config)", "Path (config)") : tx("Bilgi", "Info"), m.detail);
    }
    for (const auto& w : m.warnings) {
        ImGui::PushStyleColor(ImGuiCol_Text, ImGui::ColorConvertU32ToFloat4(ui::col::orange));
        ui::field(tx("Dikkat", "Warning"), w);
        ImGui::PopStyleColor();
    }
    if (m.files.empty()) {
        return;
    }
    // Same look as the mod list's "Dosyalar (n)": a small grey heading that opens to the files.
    const bool open = ui::section_header("files", (tx("Dosyalar (", "Files (") + std::to_string(m.files.size()) + ")").c_str(), true);
    if (!section_begin(ImGui::GetItemID(), open)) {
        return;
    }
    ImGui::PushID("files");
    for (const auto& f : m.files) {
        if (ImGui::Selectable(u8(f.lexically_relative(*g.game_dir).native()).c_str())) {
            reveal_path(f);
        }
        if (ImGui::IsItemHovered()) {
            ImGui::SetTooltip(tx("Klasörde göster", "Show in folder"));
        }
    }
    ImGui::PopID();
    section_end();
}

void draw_remove_modal(const ExternalMod& m)
{
    ImGui::SetNextWindowPos(ImGui::GetMainViewport()->GetCenter(), ImGuiCond_Appearing, ImVec2(0.5f, 0.5f));
    ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ui::dialog_padding());
    if (ImGui::BeginPopupModal(tx("Harici modu kaldır", "Remove external mod"), nullptr, ImGuiWindowFlags_AlwaysAutoResize | ImGuiWindowFlags_NoTitleBar)) {
        ui::title(tx("\"", "Remove \"") + std::string(m.name) + tx("\" kaldırılsın mı?", "\"?"), ImGui::GetCursorPosX() + ImGui::GetFontSize() * 30);
        ImGui::PushTextWrapPos(ImGui::GetCursorPosX() + ImGui::GetFontSize() * 30);
        ui::text2((std::to_string(m.files.size()) + tx_n(m.files.size(), " dosya Geri Dönüşüm Kutusu'na taşınır. Oradan geri alınabilir.", " file will move to the Recycle Bin. You can restore it from there.", " files will move to the Recycle Bin. You can restore them from there.")).c_str());
        ImGui::PopTextWrapPos();
        ImGui::Dummy(ImVec2(0, 4));
        if (ui::danger_button(tx("Kaldır", "Remove"))) {
            const std::string name = m.name;
            after_change(mgr::remove_external(*g.game_dir, m, true), tx("Kaldırma", "Removal"));
            if (g.message.empty()) {
                g.message = name + tx(" kaldırıldı.", " removed.");
                g.ext_selected.clear();
            }
            ImGui::CloseCurrentPopup();
        }
        ImGui::SameLine();
        if (ui::cancel_button(tx("Vazgeç", "Cancel"))) {
            ImGui::CloseCurrentPopup();
        }
        ImGui::EndPopup();
    }
    ImGui::PopStyleVar();
}

void draw_detail(float height)
{
    ui::begin_card("ext_detail", ImVec2(0, height));
    const ExternalMod* sel = selected_ext();
    static std::string prev_name; // a new selection: content fades in and slides up 8px over 200 ms
    static int prev_kind = -1;
    static double fade_t0 = -10;
    if (sel && (sel->name != prev_name || (int)sel->kind != prev_kind)) {
        prev_name = sel->name;
        prev_kind = (int)sel->kind;
        fade_t0 = ImGui::GetTime();
    } else if (!sel && prev_kind != -1) {
        prev_name.clear();
        prev_kind = -1;
    }
    if (!sel) {
        draw_empty_state(tx("Harici Modlar", "External Mods"), tx("Ayrıntı için soldaki listeden bir mod seç.", "Pick a mod from the list on the left for details."));
        ui::end_card();
        return;
    }
    // The hint over the buttons wraps in a narrow panel; the body gives up the extra lines.
    const char* hint = g.running ? tx("Oyun açıkken değişiklik yapılamaz.", "Changes are not possible while the game is running.")
        : sel->kind == ExternalKind::ModEngine2 ? tx("ModEngine2 / mod yöneticisi yönetir; buradan değiştirilmez.", "Managed by ModEngine2 / a mod manager; it cannot be changed here.")
        : sel->kind == ExternalKind::Executable ? tx("Program: açılıp kapatılmaz, yalnızca kaldırılabilir.", "Program: cannot be switched on or off, only removed.")
                                                : tx("Kapatınca dosyalar .disabled uzantısı alır.", "Turning it off renames its files to .disabled.");
    ImGui::PushFont(ui::small_font());
    const float hint_h = ImGui::CalcTextSize(hint, nullptr, false, ImGui::GetContentRegionAvail().x).y;
    ImGui::PopFont();
    const float actions_h = ImGui::GetFrameHeightWithSpacing() + hint_h + ImGui::GetStyle().ItemSpacing.y;
    begin_detail_body("ext_body", actions_h);
    ImDrawList* fdl = ImGui::GetWindowDrawList();
    const int fx = fx_begin(fdl);
    draw_detail_body(*sel);
    const float fe = anim_ease(fade_t0, 0.0f, 0.2f);
    fx_end(fdl, fx, fe, (1.0f - fe) * 8.0f * (ImGui::GetFontSize() / 17.0f));
    ImGui::EndChild();

    const bool can = !g.running;
    ImGui::PushFont(ui::small_font());
    ImGui::PushTextWrapPos(0);
    if (g.running) {
        ImGui::PushStyleColor(ImGuiCol_Text, ImGui::ColorConvertU32ToFloat4(ui::col::orange));
        ImGui::TextUnformatted(hint);
        ImGui::PopStyleColor();
    } else {
        ui::text2(hint);
    }
    ImGui::PopTextWrapPos();
    ImGui::PopFont();
    bool flip = false; // applied last: the rescan replaces g.external, and sel with it
    if (can_toggle(*sel)) {
        flip = ui::button(sel->enabled ? tx("Kapat", "Turn off") : tx("Aç", "Turn on"), can);
        ImGui::SameLine();
    }
    if (can_remove(*sel) && ui::danger_button(tx("Kaldır", "Remove"), can)) {
        ImGui::OpenPopup(tx("Harici modu kaldır", "Remove external mod"));
    }
    draw_remove_modal(*sel);
    ui::end_card();
    if (flip) {
        const std::string name = sel->name;
        const int kind = (int)sel->kind;
        after_change(mgr::set_external_enabled(*g.game_dir, *sel, !sel->enabled), tx("Açma/kapatma", "Switching on/off"));
        if (g.message.empty()) {
            g_flash_name = name;
            g_flash_kind = kind;
            g_flash_t0 = ImGui::GetTime();
        }
    }
}

void draw_libs_switch()
{
    const float toggle_h = ImGui::GetFrameHeight() * 0.82f;
    const float y = ImGui::GetCursorPosY();
    ImGui::SetCursorPosX(ImGui::GetCursorPosX() + ImGui::GetStyle().CellPadding.x); // under the rows' switches
    if (ui::toggle("libs", g.show_libs)) {
        g.show_libs = !g.show_libs;
    }
    ImGui::SameLine();
    ImGui::SetCursorPosY(y + (toggle_h - ImGui::GetTextLineHeight()) * 0.5f);
    size_t libs = 0;
    for (const auto& m : g.external) {
        libs += m.kind == ExternalKind::Library;
    }
    const float label_y = ImGui::GetCursorPosY();
    ImGui::TextUnformatted(tx("Kütüphaneleri göster", "Show libraries"));
    ImGui::SameLine();
    ImGui::SetCursorPosY(label_y);
    ui::text2(("(" + std::to_string(libs) + ")").c_str());
}

void draw_list(float width, float height)
{
    ui::begin_card("ext_list", ImVec2(width, height));
    draw_libs_switch();
    ImGui::Spacing();
    size_t shown = 0;
    for (const auto& m : g.external) {
        shown += visible(m);
    }
    if (shown == 0) {
        draw_empty_state(tx("Harici mod yok", "No external mods"), tx("Oyun klasöründe bu yöneticinin kurmadığı bir mod bulunamadı.", "No mods were found in the game folder that this manager did not install."), {}, false);
        ui::end_card();
        return;
    }
    const ImGuiTableFlags flags = ImGuiTableFlags_ScrollY | ImGuiTableFlags_BordersInnerH | ImGuiTableFlags_PadOuterX;
    ImGuiStorage* const storage = ImGui::GetStateStorage();
    const ImGuiID scroll_key = ImGui::GetID("external");
    if (!ImGui::BeginTable("external", 4, flags, ImVec2(list_width("external"), 0))) {
        ui::end_card();
        return;
    }
    const float toggle_w = ImGui::GetFrameHeight() * 0.82f * 1.65f;
    note_scroll(storage, scroll_key);
    ImGui::TableSetupScrollFreeze(0, 1);
    ImGui::TableSetupColumn("", ImGuiTableColumnFlags_WidthFixed, toggle_w);
    ImGui::TableSetupColumn(tx("Mod", "Mod"), ImGuiTableColumnFlags_WidthStretch);
    ImGui::TableSetupColumn(tx("Durum", "Status"), ImGuiTableColumnFlags_WidthFixed, std::max({ ui::pill_width(tx("Gereksiz", "Unneeded")), ui::pill_width(tx("Kapalı", "Off")), ImGui::CalcTextSize(tx("Durum  ", "Status  ")).x }) + ImGui::GetFontSize());
    ImGui::TableSetupColumn(tx("Not", "Note"), ImGuiTableColumnFlags_WidthFixed, ImGui::CalcTextSize(tx("Dikkat    ", "Warning    ")).x * 1.3f);
    ImGui::PushFont(ui::small_font());
    ImGui::PushStyleColor(ImGuiCol_Text, ImGui::ColorConvertU32ToFloat4(ui::col::text2));
    ui::table_headers(0b1100);
    ImGui::PopStyleColor();
    ImGui::PopFont();

    const float u = ImGui::GetFontSize() / 17.0f;
    const float row_h = std::floor(56 * u); // as on My Mods
    ImGui::PushStyleVar(ImGuiStyleVar_CellPadding, ImVec2(ImGui::GetStyle().CellPadding.x, 0));
    const std::wstring query = fold(g_query);
    size_t matches = 0;
    if (ImGui::GetFrameCount() - g_list_frame > 1) { // the page was just opened: restart the stagger
        g_list_t0 = ImGui::GetTime();
    }
    g_list_frame = ImGui::GetFrameCount();
    ImDrawList* dl = ImGui::GetWindowDrawList();
    const float slide = 6.0f * (ImGui::GetFontSize() / 17.0f);
    std::optional<ExternalMod> flip; // applied after the table: the rescan replaces g.external, which the rows still read
    std::vector<size_t> rows; // as shown, for the arrow keys
    int chosen = -1;
    for (size_t i = 0; i < g.external.size(); ++i) {
        if (visible(g.external[i]) && fold(g.external[i].name).find(query) != std::wstring::npos) {
            chosen = is_selected(g.external[i]) ? (int)rows.size() : chosen;
            rows.push_back(i);
        }
    }
    const int key_row = ui::list_key(chosen, (int)rows.size(), g_typing);
    if (key_row >= 0) {
        g.ext_selected = g.external[rows[key_row]].name;
        g.ext_selected_kind = g.external[rows[key_row]].kind;
    } else if (chosen >= 0 && !g.running && can_toggle(g.external[rows[chosen]]) && ui::list_enter()) {
        flip = g.external[rows[chosen]];
    }
    for (size_t i = 0; i < g.external.size(); ++i) {
        const auto& m = g.external[i];
        if (!visible(m) || fold(m.name).find(query) == std::wstring::npos) {
            continue;
        }
        const float re = matches < 12 ? anim_ease(g_list_t0, 0.025f * (float)matches, 0.18f) : 1.0f;
        ++matches;
        ImGui::PushID((m.name + "#" + std::to_string((int)m.kind)).c_str()); // per mod, so a toggle never inherits another row's animation
        ImGui::TableNextRow(ImGuiTableRowFlags_None, row_h);
        const int fx = fx_begin(dl); // after TableNextRow: it paints the previous row's background
        if (is_selected(m)) {
            ImGui::TableSetBgColor(ImGuiTableBgTarget_RowBg0, ui::col::selection);
        }
        if (g_flash_kind == (int)m.kind && m.name == g_flash_name) {
            const float a = 1.0f - anim_ease(g_flash_t0, 0.0f, 0.4f);
            if (a > 0.01f) {
                ImGui::TableSetBgColor(ImGuiTableBgTarget_RowBg0, ui::with_alpha(ui::col::accent, a * 0.27f));
            }
        }
        ImGui::TableSetColumnIndex(0);
        const ImVec2 top = ImGui::GetCursorPos();
        ImGui::PushStyleVar(ImGuiStyleVar_ItemSpacing, ImVec2(ImGui::GetStyle().ItemSpacing.x, 0)); // the hit box stays inside the row
        const bool picked = ImGui::Selectable("##row", false, ImGuiSelectableFlags_SpanAllColumns | ImGuiSelectableFlags_AllowOverlap, ImVec2(0, row_h));
        ImGui::PopStyleVar();
        if (key_row >= 0 && rows[key_row] == i) {
            ImGui::ScrollToItem(ImGuiScrollFlags_KeepVisibleEdgeY);
        }
        ui::row_hover(is_selected(m));
        if (picked) {
            g.ext_selected = m.name;
            g.ext_selected_kind = m.kind;
        }
        auto center = [&](float h) { ImGui::SetCursorPosY(top.y + (row_h - h) * 0.5f); };

        ImGui::SetCursorPosX(top.x);
        if (can_toggle(m)) {
            center(ImGui::GetFrameHeight() * 0.82f);
            if (ui::toggle("on", m.enabled, !g.running)) {
                flip = m;
            }
        }

        ImGui::TableSetColumnIndex(1);
        center(ImGui::GetTextLineHeight() + ImGui::GetStyle().ItemSpacing.y * 0.3f + ui::small_font()->FontSize);
        const float name_w = ImGui::GetContentRegionAvail().x;
        ui::text_clipped(m.name, name_w);
        ImGui::SetCursorPosY(ImGui::GetCursorPosY() - ImGui::GetStyle().ItemSpacing.y * 0.7f);
        ImGui::PushFont(ui::small_font());
        ui::text2_clipped(subtitle(m), name_w);
        ImGui::PopFont();

        ImGui::TableSetColumnIndex(2);
        center(ImGui::GetFrameHeight());
        state_pill(m, true);

        ImGui::TableSetColumnIndex(3);
        center(ImGui::GetFrameHeight());
        if (!m.warnings.empty()) {
            ui::pill(tx("Dikkat", "Warning"), ui::Tone::Orange, true);
        } else {
            ImGui::AlignTextToFramePadding();
            ui::text2_centered("—");
        }
        ImGui::PopID();
        fx_end(dl, fx, re, (1.0f - re) * slide);
    }
    if (matches == 0) {
        ImGui::TableNextRow(ImGuiTableRowFlags_None, row_h);
        ImGui::TableSetColumnIndex(1);
        ImGui::SetCursorPosY(ImGui::GetCursorPosY() + 18 * u);
        ui::text2(tx("Eşleşen mod yok", "No matching mod"));
    }
    ImGui::PopStyleVar();
    ImGui::EndTable();
    ui::end_card();
    if (flip) {
        after_change(mgr::set_external_enabled(*g.game_dir, *flip, !flip->enabled), tx("Açma/kapatma", "Switching on/off"));
        if (g.message.empty()) {
            g_flash_name = flip->name;
            g_flash_kind = (int)flip->kind;
            g_flash_t0 = ImGui::GetTime();
        }
    }
}

void draw_list_column(float width, float height)
{
    ImGui::BeginGroup();
    if (!g.external.empty()) {
        const SearchBox box = draw_search_box(g_query, sizeof(g_query), width);
        height -= box.height;
        g_typing = box.active;
    }
    draw_list(width, height);
    ImGui::EndGroup();
}

} // namespace

void rescan_external()
{
    if (g.game_dir) {
        g.external = mgr::scan_external(*g.game_dir);
    }
}

void draw_other_mods(float height)
{
    draw_split(height, draw_list_column, draw_detail);
}
