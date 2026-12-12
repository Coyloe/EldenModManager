// "Kayıtlar → Karakterler": the 10 slots of the selected save, runes / stats editing and slot copy / move
// (core: save_editor.cpp, spec/SPEC-delta-v3.md §3). Every action is confirmed, backs the file up and writes at once.
#include "app_state.h"
#include "theme.h"
#include "unroll.h"

#include <algorithm>
#include <functional>
#include <imgui.h>

namespace {

const char* k_stat_names[8] = { "Vigor", "Mind", "Endurance", "Strength", "Dexterity", "Intelligence", "Faith", "Arcane" };

fs::path g_path;                 // file the bytes below were read from
fs::file_time_type g_stamp;      // its write time then: a newer one means the game saved since
std::vector<uint8_t> g_bytes;
std::string g_error;             // why the file cannot be edited at all
std::vector<save::Slot> g_slots;
int g_selected = -1;
int g_field_slot = -1;           // slot the input fields were filled from
int g_runes = 0, g_stats[8] = {};
int g_target = 0;                // copy / move destination
enum class Ask { None, Save, Copy, Move, Delete } g_ask = Ask::None;

void load(const save::SaveFile& s)
{
    std::error_code ec;
    g_path = s.path;
    g_stamp = fs::last_write_time(s.path, ec);
    g_bytes = save::read_bytes(s.path);
    g_error = save::validate_save(g_bytes);
    g_slots = save::parse_slots(g_bytes);
    g_field_slot = -1;
}

void ensure_loaded(const save::SaveFile& s)
{
    std::error_code ec;
    if (g_path != s.path || fs::last_write_time(s.path, ec) != g_stamp) {
        load(s); // shortcut: a game save while fields hold unsaved numbers resets them; edits are a few numbers
    }
}

// Applies one edit to the bytes read at load time and writes it (with an "editor-oncesi" backup).
void apply(const save::SaveFile& s, const std::function<std::string(std::vector<uint8_t>&)>& edit, const std::string& done)
{
    std::error_code ec;
    if (fs::last_write_time(s.path, ec) != g_stamp) {
        g.message = "Kayıt dosyası yüklendikten sonra değişmiş (oyun kaydetmiş olabilir); yeniden yüklendi, tekrar dene.";
        load(s);
        return;
    }
    std::vector<uint8_t> bytes = g_bytes;
    std::string err = edit(bytes);
    if (err.empty()) {
        err = save::save_edits(g.backups_root, s, bytes);
    }
    g.message = err.empty() ? done + " Önceki hâli \"editor-oncesi\" olarak yedeklendi." : err;
    load(s);
    rescan_saves();
}

std::string time_text(uint32_t seconds)
{
    return std::to_string(seconds / 3600) + " sa " + std::to_string(seconds / 60 % 60) + " dk";
}

std::string slot_title(int i)
{
    const save::Slot& s = g_slots[i];
    return "Slot " + std::to_string(i + 1) + (s.active ? "  ·  " + u8(s.name) : "  ·  boş");
}

int level_of_fields()
{
    int sum = 0;
    for (int v : g_stats) {
        sum += v;
    }
    return sum - (int)save::k_level_base;
}

bool fields_valid()
{
    if (g_runes < 0 || g_runes > (int)save::k_max_runes) {
        return false;
    }
    for (int v : g_stats) {
        if (v < (int)save::k_min_stat || v > (int)save::k_max_stat) {
            return false;
        }
    }
    return true;
}

bool fields_changed(const save::Slot& s)
{
    bool changed = g_runes != (int)s.runes;
    for (int k = 0; k < 8; ++k) {
        changed |= g_stats[k] != (int)s.stats[k];
    }
    return changed;
}

void draw_confirm(const save::SaveFile& file)
{
    if (g_ask != Ask::None) {
        ImGui::OpenPopup("save_editor_confirm");
    }
    ImGui::SetNextWindowPos(ImGui::GetMainViewport()->GetCenter(), ImGuiCond_Appearing, ImVec2(0.5f, 0.5f));
    ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(24, 20));
    if (ImGui::BeginPopupModal("save_editor_confirm", nullptr, ImGuiWindowFlags_AlwaysAutoResize | ImGuiWindowFlags_NoTitleBar)) {
        const int from = g_selected, to = g_target;
        ImGui::PushFont(ui::title_font());
        ImGui::TextUnformatted(g_ask == Ask::Save ? "Değişiklikler kaydedilsin mi?" : g_ask == Ask::Copy ? "Slot kopyalansın mı?"
                : g_ask == Ask::Move ? "Slot taşınsın mı?" : "Karakter silinsin mi?");
        ImGui::PopFont();
        if (g_ask == Ask::Delete) {
            ui::text2(slot_title(from).c_str());
            ImGui::PushStyleColor(ImGuiCol_Text, ImGui::ColorConvertU32ToFloat4(ui::col::red));
            ImGui::TextUnformatted("Karakter bu kayıttan silinir; slot boş görünür.");
            ImGui::PopStyleColor();
        } else if (g_ask == Ask::Save) {
            ui::text2(("Slot " + std::to_string(from + 1) + ": rün " + std::to_string(g_runes) + ", seviye " + std::to_string(level_of_fields())).c_str());
        } else {
            ui::text2((slot_title(from) + "  →  " + slot_title(to)).c_str());
            if (g_slots[to].active) {
                ImGui::PushStyleColor(ImGuiCol_Text, ImGui::ColorConvertU32ToFloat4(ui::col::orange));
                ImGui::TextUnformatted("Hedef slottaki karakterin üzerine yazılacak.");
                ImGui::PopStyleColor();
            }
        }
        ui::text2("Kayıt dosyası önce \"editor-oncesi\" olarak yedeklenir.");
        ImGui::Dummy(ImVec2(0, 4));
        const bool go = g_ask == Ask::Delete ? ui::danger_button("Sil", !g.running)
                                             : ui::primary_button(g_ask == Ask::Save ? "Kaydet" : g_ask == Ask::Copy ? "Kopyala" : "Taşı", !g.running);
        if (go) {
            if (g_ask == Ask::Delete) {
                apply(file, [&](std::vector<uint8_t>& b) { return save::delete_slot(b, from); }, "Karakter silindi.");
            } else if (g_ask == Ask::Save) {
                std::array<uint32_t, 8> stats;
                for (int k = 0; k < 8; ++k) {
                    stats[k] = (uint32_t)g_stats[k];
                }
                const uint32_t runes = (uint32_t)g_runes;
                apply(file, [&](std::vector<uint8_t>& b) { return save::set_slot_values(b, from, runes, stats); }, "Kaydedildi.");
            } else {
                const bool move = g_ask == Ask::Move;
                apply(file, [&](std::vector<uint8_t>& b) { return save::copy_slot(b, from, to, move); }, move ? "Slot taşındı." : "Slot kopyalandı.");
                g_selected = to;
            }
            g_ask = Ask::None;
            ImGui::CloseCurrentPopup();
        }
        ImGui::SameLine();
        if (ui::button("Vazgeç")) {
            g_ask = Ask::None;
            ImGui::CloseCurrentPopup();
        }
        ImGui::EndPopup();
    }
    ImGui::PopStyleVar();
}

void draw_editor(const save::Slot& s)
{
    if (g_field_slot != g_selected) {
        g_runes = (int)s.runes;
        for (int k = 0; k < 8; ++k) {
            g_stats[k] = (int)s.stats[k];
        }
        g_field_slot = g_selected;
        g_target = g_selected == 0 ? 1 : 0;
    }
    ImGui::BeginDisabled(!s.intact || g.running);
    ImGui::PushStyleVar(ImGuiStyleVar_ItemSpacing, ImVec2(ImGui::GetStyle().ItemSpacing.x, ImGui::GetFontSize() * 0.35f));
    const float input_w = ImGui::GetFontSize() * 6.5f;
    ImGui::SetNextItemWidth(input_w * 1.6f);
    ImGui::InputInt("Rün", &g_runes, 0);
    ImGui::PushStyleVar(ImGuiStyleVar_CellPadding, ImVec2(0, 2));
    if (ImGui::BeginTable("stats", 2, ImGuiTableFlags_SizingStretchSame)) { // rows read CellPadding as they start
        for (int k = 0; k < 8; ++k) {
            ImGui::TableNextColumn();
            ImGui::SetNextItemWidth(input_w);
            ImGui::InputInt(k_stat_names[k], &g_stats[k], 0);
        }
        ImGui::EndTable();
    }
    ImGui::PopStyleVar(2);
    ImGui::EndDisabled();

    ImGui::PushFont(ui::small_font());
    if (!fields_valid()) {
        ImGui::PushStyleColor(ImGuiCol_Text, ImGui::ColorConvertU32ToFloat4(ui::col::red));
        ImGui::TextUnformatted("Nitelikler 1-99, rün 0-999 999 999 arasında olmalı.");
        ImGui::PopStyleColor();
    } else {
        ImGui::PushTextWrapPos(0);
        ui::text2("Level statlardan hesaplanır (toplam - 79). HP/FP/stamina oyunda yeniden hesaplanır.");
        ImGui::PopTextWrapPos();
    }
    ImGui::PopFont();
}

// Fixed at the bottom of the panel so they stay visible however tall the fields get.
void draw_actions(const save::Slot& s)
{
    const bool can = s.intact && !g.running;
    const bool valid = fields_valid();
    if (ui::primary_button("Kaydet", can && valid && fields_changed(s))) {
        g_ask = Ask::Save;
    }
    ImGui::SameLine();
    ImGui::AlignTextToFramePadding();
    ImGui::TextUnformatted(valid ? ("Level " + std::to_string(level_of_fields())).c_str() : "Level ?");
    const float del_w = ImGui::CalcTextSize("Karakteri sil").x + ImGui::GetStyle().FramePadding.x * 2;
    ImGui::SameLine(std::max(ImGui::GetCursorPosX(), ImGui::GetWindowContentRegionMax().x - del_w));
    if (ui::danger_button("Karakteri sil", s.active && !g.running)) {
        g_ask = Ask::Delete;
    }
    ImGui::AlignTextToFramePadding();
    ImGui::TextUnformatted("Hedef");
    ImGui::SameLine();
    ImGui::SetNextItemWidth(ImGui::GetFontSize() * 11);
    if (ui::begin_combo("##target", slot_title(g_target).c_str())) {
        for (int i = 0; i < save::k_slots; ++i) {
            if (i != g_selected && ImGui::Selectable(slot_title(i).c_str(), i == g_target)) {
                g_target = i;
            }
        }
        ui::end_combo();
    }
    ImGui::SameLine();
    if (ui::button("Kopyala", can)) {
        g_ask = Ask::Copy;
    }
    ImGui::SameLine();
    if (ui::button("Taşı", can)) {
        g_ask = Ask::Move;
    }
}

void draw_detail(float height, const save::SaveFile& file)
{
    ui::begin_card("char_detail", ImVec2(0, height));
    if (g_selected < 0 || !g_slots[g_selected].active) {
        const int count = (int)std::count_if(g_slots.begin(), g_slots.end(), [](const save::Slot& s) { return s.active; });
        draw_empty_state(height, "Karakter düzenleyici",
            count ? "Bu kayıtta " + std::to_string(count) + " karakter var. Soldaki listeden birini seç." : "Bu kayıtta karakter yok.",
            { "Rün ve statları değiştir, Level kendiliğinden hesaplanır", "Karakteri başka bir slota kopyala ya da taşı",
                "Her değişiklikten önce kayıt dosyası yedeklenir" });
        ui::end_card();
        return;
    }
    const save::Slot& s = g_slots[g_selected];
    const float actions_h = ImGui::GetFrameHeightWithSpacing() * 2.0f;
    ImGui::BeginChild("char_body", ImVec2(0, ImGui::GetContentRegionAvail().y - actions_h));
    ImGui::PushFont(ui::title_font());
    ImGui::TextUnformatted(u8(s.name).c_str());
    ImGui::PopFont();
    ui::pill(s.intact ? "Sağlam" : "Salt okunur", s.intact ? ui::Tone::Green : ui::Tone::Orange);
    ImGui::SameLine();
    ui::text2(("Slot " + std::to_string(g_selected + 1) + "  ·  " + time_text(s.seconds)).c_str());

    ImGui::PushStyleColor(ImGuiCol_Text, ImGui::ColorConvertU32ToFloat4(ui::col::orange));
    ImGui::PushFont(ui::small_font());
    ImGui::TextWrapped("Düzenlenmiş kayıtla çevrimiçi oynama ban riski taşır. EAC açıkken kullanma.");
    if (!s.intact) {
        ImGui::TextWrapped("%s", s.why.c_str());
    } else if (g.running) {
        ImGui::TextUnformatted("Oyun açıkken kayıt düzenlenemez.");
    }
    ImGui::PopFont();
    ImGui::PopStyleColor();
    ImGui::Separator();
    draw_editor(s);
    ImGui::EndChild();
    draw_actions(s);
    draw_confirm(file);
    ui::end_card();
}

void draw_list(float width, float height)
{
    ui::begin_card("char_list", ImVec2(width, height));
    const ImGuiTableFlags flags = ImGuiTableFlags_ScrollY | ImGuiTableFlags_BordersInnerH | ImGuiTableFlags_PadOuterX;
    if (!ImGui::BeginTable("chars", 3, flags)) {
        ui::end_card();
        return;
    }
    ImGui::TableSetupScrollFreeze(0, 1);
    ImGui::TableSetupColumn("Karakter", ImGuiTableColumnFlags_WidthStretch);
    ImGui::TableSetupColumn("Süre", ImGuiTableColumnFlags_WidthFixed, ImGui::CalcTextSize("000 sa 00 dk  ").x);
    ImGui::TableSetupColumn("Durum", ImGuiTableColumnFlags_WidthFixed, ImGui::CalcTextSize("Salt okunur    ").x);
    ImGui::PushFont(ui::small_font());
    ImGui::PushStyleColor(ImGuiCol_Text, ImGui::ColorConvertU32ToFloat4(ui::col::text2));
    ui::table_headers();
    ImGui::PopStyleColor();
    ImGui::PopFont();

    const float row_h = ImGui::GetFrameHeight() * 1.55f;
    for (int i = 0; i < save::k_slots; ++i) {
        const save::Slot& s = g_slots[i];
        ImGui::PushID(i);
        ImGui::TableNextRow(ImGuiTableRowFlags_None, row_h);
        if (i == g_selected) {
            ImGui::TableSetBgColor(ImGuiTableBgTarget_RowBg0, ui::col::selection);
        }
        ImGui::TableSetColumnIndex(0);
        const ImVec2 top = ImGui::GetCursorPos();
        const bool picked = ImGui::Selectable("##row", false, ImGuiSelectableFlags_SpanAllColumns, ImVec2(0, row_h));
        ui::row_hover(i == g_selected);
        if (picked) {
            g_selected = i;
        }
        auto center = [&](float h) { ImGui::SetCursorPosY(top.y + (row_h - h) * 0.5f); };
        ImGui::SetCursorPosX(top.x);
        center(ImGui::GetTextLineHeight() + ImGui::GetStyle().ItemSpacing.y * 0.3f + ui::small_font()->FontSize);
        ImGui::TextUnformatted(s.active ? u8(s.name).c_str() : "—");
        ImGui::SetCursorPosY(ImGui::GetCursorPosY() - ImGui::GetStyle().ItemSpacing.y * 0.7f);
        ImGui::PushFont(ui::small_font());
        ui::text2(("Slot " + std::to_string(i + 1) + (s.active ? "  ·  Level " + std::to_string(s.level) : "")).c_str());
        ImGui::PopFont();

        ImGui::TableSetColumnIndex(1);
        center(ImGui::GetFrameHeight());
        ImGui::AlignTextToFramePadding();
        ui::text2(s.active ? time_text(s.seconds).c_str() : "");
        ImGui::TableSetColumnIndex(2);
        center(ImGui::GetFrameHeight());
        if (s.active) {
            ui::pill(s.intact ? "Sağlam" : "Salt okunur", s.intact ? ui::Tone::Green : ui::Tone::Orange);
        } else {
            ui::pill("Boş", ui::Tone::Grey);
        }
        ImGui::PopID();
    }
    ImGui::EndTable();
    ui::end_card();
}

} // namespace

void draw_characters(float height, const save::SaveFile& file)
{
    ensure_loaded(file);
    if (!g_error.empty()) {
        ui::begin_card("char_error", ImVec2(0, height));
        ImGui::SetCursorPosY(height * 0.4f);
        ImGui::TextUnformatted("Bu kayıt düzenlenemez");
        ui::text2(g_error.c_str());
        ui::end_card();
        return;
    }
    const float spacing = ImGui::GetStyle().ItemSpacing.x;
    const float avail = ImGui::GetContentRegionAvail().x;
    const float detail_w = std::max(avail * 0.42f, ImGui::GetFontSize() * 24);
    draw_list(avail - detail_w - spacing, height);
    ImGui::SameLine();
    draw_detail(height, file);
}
