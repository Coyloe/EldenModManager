// "Kayıtlar → Karakterler": the 10 slots of the selected save, runes / stats editing and slot copy / move
// (core: save_editor.cpp, spec/SPEC-delta-v3.md §3). Every action is confirmed, backs the file up and writes at once.
#include "manager/lang.h"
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
    for (const auto& c : g_slots) {
        ui::need_glyphs(u8(c.name));
    }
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
        g.message = tx("Kayıt dosyası yüklendikten sonra değişmiş (oyun kaydetmiş olabilir); yeniden yüklendi, tekrar dene.", "The save file changed after it was loaded (the game may have saved); it was reloaded, try again.");
        load(s);
        return;
    }
    std::vector<uint8_t> bytes = g_bytes;
    std::string err = edit(bytes);
    if (err.empty()) {
        err = save::save_edits(g.backups_root, s, bytes);
    }
    g.message = err.empty() ? done + tx(" Önceki hâli \"düzenleme öncesi\" olarak yedeklendi.", " The previous state was backed up as \"before edit\".") : err;
    load(s);
    rescan_saves();
}

std::string time_text(uint32_t seconds)
{
    return std::to_string(seconds / 3600) + tx(" sa ", " h ") + std::to_string(seconds / 60 % 60) + tx(" dk", " min");
}

std::string slot_title(int i)
{
    const save::Slot& s = g_slots[i];
    return tx("Slot ", "Slot ") + std::to_string(i + 1) + (s.active ? "  ·  " + u8(s.name) : tx("  ·  boş", "  ·  empty"));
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
    return level_of_fields() >= 1;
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
    ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ui::dialog_padding());
    if (ImGui::BeginPopupModal("save_editor_confirm", nullptr, ImGuiWindowFlags_AlwaysAutoResize | ImGuiWindowFlags_NoTitleBar)) {
        const int from = g_selected, to = g_target;
        const float w = ImGui::GetFontSize() * 30;
        ui::title(g_ask == Ask::Save ? tx("Değişiklikler kaydedilsin mi?", "Save the changes?") : g_ask == Ask::Copy ? tx("Slot kopyalansın mı?", "Copy the slot?")
                : g_ask == Ask::Move ? tx("Slot taşınsın mı?", "Move the slot?") : tx("Karakter silinsin mi?", "Delete the character?"), ImGui::GetCursorPosX() + w);
        ImGui::PushTextWrapPos(ImGui::GetCursorPosX() + w);
        if (g_ask == Ask::Delete) {
            ui::text2(slot_title(from).c_str());
            ImGui::PushStyleColor(ImGuiCol_Text, ImGui::ColorConvertU32ToFloat4(ui::col::red));
            ImGui::TextUnformatted(tx("Karakter bu kayıttan silinir; slot boş görünür.", "The character is deleted from this save; the slot will look empty."));
            ImGui::PopStyleColor();
        } else if (g_ask == Ask::Save) {
            ui::text2((tx("Slot ", "Slot ") + std::to_string(from + 1) + tx(": rün ", ": runes ") + std::to_string(g_runes) + tx(", Level ", ", level ") + std::to_string(level_of_fields())).c_str());
        } else {
            ui::text2((slot_title(from) + "  →  " + slot_title(to)).c_str());
            if (g_slots[to].active) {
                ImGui::PushStyleColor(ImGuiCol_Text, ImGui::ColorConvertU32ToFloat4(ui::col::orange));
                ImGui::TextUnformatted(tx("Hedef slottaki karakterin üzerine yazılacak.", "The character in the target slot will be overwritten."));
                ImGui::PopStyleColor();
            }
        }
        ui::text2(tx("Kayıt dosyası önce \"düzenleme öncesi\" olarak yedeklenir.", "The save file is first backed up as \"before edit\"."));
        ImGui::PopTextWrapPos();
        ImGui::Dummy(ImVec2(0, 4));
        const bool go = g_ask == Ask::Delete ? ui::danger_button(tx("Sil", "Delete"), !g.running)
                                             : ui::primary_button(g_ask == Ask::Save ? tx("Kaydet", "Save") : g_ask == Ask::Copy ? tx("Kopyala", "Copy") : tx("Taşı", "Move"), !g.running);
        if (go) {
            if (g_ask == Ask::Delete) {
                apply(file, [&](std::vector<uint8_t>& b) { return save::delete_slot(b, from); }, tx("Karakter silindi.", "Character deleted."));
            } else if (g_ask == Ask::Save) {
                std::array<uint32_t, 8> stats;
                for (int k = 0; k < 8; ++k) {
                    stats[k] = (uint32_t)g_stats[k];
                }
                const uint32_t runes = (uint32_t)g_runes;
                apply(file, [&](std::vector<uint8_t>& b) { return save::set_slot_values(b, from, runes, stats); }, tx("Kaydedildi.", "Saved."));
            } else {
                const bool move = g_ask == Ask::Move;
                apply(file, [&](std::vector<uint8_t>& b) { return save::copy_slot(b, from, to, move); }, move ? tx("Slot taşındı.", "Slot moved.") : tx("Slot kopyalandı.", "Slot copied."));
                g_selected = to;
            }
            g_ask = Ask::None;
            ImGui::CloseCurrentPopup();
        }
        ImGui::SameLine();
        if (ui::cancel_button(tx("Vazgeç", "Cancel"))) {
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
    const char* const runes = tx("Rün", "Runes");
    const float column = ui::label_column({ runes, tx(k_stat_names[0]), tx(k_stat_names[1]), tx(k_stat_names[2]), tx(k_stat_names[3]), tx(k_stat_names[4]), tx(k_stat_names[5]), tx(k_stat_names[6]), tx(k_stat_names[7]) });
    ui::row_label(runes, column);
    ImGui::SetNextItemWidth(ImGui::GetFontSize() * 8);
    ImGui::InputInt("##runes", &g_runes, 0);
    ImGui::PushStyleVar(ImGuiStyleVar_CellPadding, ImVec2(0, 2));
    if (ImGui::BeginTable("stats", 2, ImGuiTableFlags_SizingStretchSame)) { // rows read CellPadding as they start
        for (int k = 0; k < 8; ++k) {
            ImGui::TableNextColumn();
            ImGui::PushID(k);
            ui::row_label(tx(k_stat_names[k]), column);
            ImGui::SetNextItemWidth(ImGui::GetFontSize() * 4);
            ImGui::InputInt("##stat", &g_stats[k], 0);
            ImGui::PopID();
        }
        ImGui::EndTable();
    }
    ImGui::PopStyleVar(2);
    ImGui::EndDisabled();

    ImGui::PushFont(ui::small_font());
    if (!fields_valid()) {
        ImGui::PushStyleColor(ImGuiCol_Text, ImGui::ColorConvertU32ToFloat4(ui::col::red));
        ImGui::TextUnformatted(tx("Statlar 1-99, rün 0-999 999 999 arasında olmalı.", "Stats must be 1-99 and runes 0-999 999 999."));
        ImGui::PopStyleColor();
    } else {
        ImGui::PushTextWrapPos(0);
        ui::text2(tx("Level statlardan hesaplanır (toplam - 79). HP/FP/stamina oyunda yeniden hesaplanır.", "Level is calculated from the stats (total - 79). HP/FP/stamina are recalculated in the game."));
        ImGui::PopTextWrapPos();
    }
    ImGui::PopFont();
}

// Fixed at the bottom of the panel so they stay visible however tall the fields get.
void draw_actions(const save::Slot& s)
{
    const bool can = s.intact && !g.running;
    const bool valid = fields_valid();
    if (ui::button(tx("Kaydet", "Save"), can && valid && fields_changed(s))) {
        g_ask = Ask::Save;
    }
    ImGui::SameLine();
    ImGui::AlignTextToFramePadding();
    // Stats can each be fine and still add up to less than level 1.
    const bool too_low = !valid && level_of_fields() < 1;
    ImGui::TextUnformatted(too_low ? tx("Level 1'in altında", "Below level 1") : valid ? (tx("Level ") + std::to_string(level_of_fields())).c_str() : tx("Level ?"));
    const float del_w = ImGui::CalcTextSize(tx("Karakteri sil", "Delete character")).x + ImGui::GetStyle().FramePadding.x * 2;
    ImGui::SameLine(std::max(ImGui::GetCursorPosX(), ImGui::GetWindowContentRegionMax().x - del_w));
    if (ui::danger_button(tx("Karakteri sil", "Delete character"), s.active && !g.running)) {
        g_ask = Ask::Delete;
    }
    ImGui::AlignTextToFramePadding();
    ImGui::TextUnformatted(tx("Hedef", "Target"));
    ImGui::SameLine();
    const ImGuiStyle& st = ImGui::GetStyle(); // the list takes what the two buttons leave: both rows end at the panel's edge
    ImGui::SetNextItemWidth(ImGui::GetContentRegionAvail().x - ImGui::CalcTextSize(tx("Kopyala", "Copy")).x - ImGui::CalcTextSize(tx("Taşı", "Move")).x - st.FramePadding.x * 4 - st.ItemSpacing.x * 2);
    if (ui::begin_combo("##target", slot_title(g_target).c_str())) {
        for (int i = 0; i < save::k_slots; ++i) {
            if (i != g_selected && ImGui::Selectable(slot_title(i).c_str(), i == g_target)) {
                g_target = i;
            }
        }
        ui::end_combo();
    }
    ImGui::SameLine();
    if (ui::button(tx("Kopyala", "Copy"), can)) {
        g_ask = Ask::Copy;
    }
    ImGui::SameLine();
    if (ui::button(tx("Taşı", "Move"), can)) {
        g_ask = Ask::Move;
    }
}

const save::SaveFile* g_file = nullptr; // the save on the page, for draw_split's two halves

void draw_detail(float height)
{
    const save::SaveFile& file = *g_file;
    ui::begin_card("char_detail", ImVec2(0, height));
    if (g_selected < 0 || !g_slots[g_selected].active) {
        const int count = (int)std::count_if(g_slots.begin(), g_slots.end(), [](const save::Slot& s) { return s.active; });
        draw_empty_state(tx("Karakter düzenleyici", "Character editor"),
            count ? tx("Bu kayıtta ", "This save has ") + std::to_string(count) + tx_n((size_t)count, " karakter var. Soldaki listeden birini seç.", " character. Pick it from the list on the left.", " characters. Pick one from the list on the left.") : tx("Bu kayıtta karakter yok.", "There is no character in this save."),
            { tx("Rün ve statları değiştir, Level kendiliğinden hesaplanır", "Change runes and stats, the level is calculated for you"), tx("Karakteri başka bir slota kopyala ya da taşı", "Copy or move a character to another slot"),
                tx("Her değişiklikten önce kayıt dosyası yedeklenir", "The save file is backed up before every change") });
        ui::end_card();
        return;
    }
    const save::Slot& s = g_slots[g_selected];
    const float actions_h = ImGui::GetFrameHeightWithSpacing() * 2.0f;
    g.toast_lift += ImGui::GetFrameHeightWithSpacing(); // two rows of buttons here
    begin_detail_body("char_body", actions_h);
    ImGui::PushFont(ui::title_font());
    ImGui::TextUnformatted(u8(s.name).c_str());
    ImGui::PopFont();
    ImGui::AlignTextToFramePadding(); // the text beside the pill sits on its centre line
    ui::pill(s.intact ? tx("Sağlam", "Healthy") : tx("Salt okunur", "Read-only"), s.intact ? ui::Tone::Green : ui::Tone::Orange);
    ImGui::SameLine();
    ui::text2((tx("Slot ", "Slot ") + std::to_string(g_selected + 1) + "  ·  " + time_text(s.seconds)).c_str());

    ImGui::PushStyleColor(ImGuiCol_Text, ImGui::ColorConvertU32ToFloat4(ui::col::orange));
    ImGui::PushFont(ui::small_font());
    ImGui::TextWrapped(tx("Düzenlenmiş kayıtla çevrimiçi oynama ban riski taşır. EAC açıkken kullanma.", "Playing online with an edited save risks a ban. Do not use it with EAC on."));
    if (!s.intact) {
        ImGui::TextWrapped("%s", s.why.c_str());
    } else if (g.running) {
        ImGui::TextUnformatted(tx("Oyun açıkken kayıt düzenlenemez.", "Saves cannot be edited while the game is running."));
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
    ImGuiStorage* const storage = ImGui::GetStateStorage();
    const ImGuiID scroll_key = ImGui::GetID("chars");
    const float below = ImGui::GetFrameHeight() + ImGui::GetStyle().ItemSpacing.y * 2; // the button under the list
    if (!ImGui::BeginTable("chars", 3, flags, ImVec2(list_width("chars"), -below))) {
        ui::end_card();
        return;
    }
    note_scroll(storage, scroll_key);
    ImGui::TableSetupScrollFreeze(0, 1);
    ImGui::TableSetupColumn(tx("Karakter", "Character"), ImGuiTableColumnFlags_WidthStretch);
    ImGui::TableSetupColumn(tx("Süre", "Play time"), ImGuiTableColumnFlags_WidthFixed, ImGui::CalcTextSize(tx("000 sa 00 dk  ", "000 h 00 min  ")).x);
    ImGui::TableSetupColumn(tx("Durum", "Status"), ImGuiTableColumnFlags_WidthFixed, ImGui::CalcTextSize(tx("Salt okunur    ", "Read-only    ")).x);
    ImGui::PushFont(ui::small_font());
    ImGui::PushStyleColor(ImGuiCol_Text, ImGui::ColorConvertU32ToFloat4(ui::col::text2));
    ui::table_headers(0b110);
    ImGui::PopStyleColor();
    ImGui::PopFont();

    const float row_h = std::floor(56 * ImGui::GetFontSize() / 17.0f); // as on My Mods
    ImGui::PushStyleVar(ImGuiStyleVar_CellPadding, ImVec2(ImGui::GetStyle().CellPadding.x, 0));
    for (int i = 0; i < save::k_slots; ++i) {
        const save::Slot& s = g_slots[i];
        ImGui::PushID(i);
        ImGui::TableNextRow(ImGuiTableRowFlags_None, row_h);
        if (i == g_selected) {
            ImGui::TableSetBgColor(ImGuiTableBgTarget_RowBg0, ui::col::selection);
        }
        ImGui::TableSetColumnIndex(0);
        const ImVec2 top = ImGui::GetCursorPos();
        ImGui::PushStyleVar(ImGuiStyleVar_ItemSpacing, ImVec2(ImGui::GetStyle().ItemSpacing.x, 0)); // the hit box stays inside the row
        const bool picked = ImGui::Selectable("##row", false, ImGuiSelectableFlags_SpanAllColumns, ImVec2(0, row_h));
        ImGui::PopStyleVar();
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
        ui::text2((tx("Slot ", "Slot ") + std::to_string(i + 1) + (s.active ? tx("  ·  Level ") + std::to_string(s.level) : "")).c_str());
        ImGui::PopFont();

        ImGui::TableSetColumnIndex(1);
        center(ImGui::GetFrameHeight());
        ImGui::AlignTextToFramePadding();
        ui::text2_centered(s.active ? time_text(s.seconds).c_str() : "—");
        ImGui::TableSetColumnIndex(2);
        center(ImGui::GetFrameHeight());
        if (s.active) {
            ui::pill(s.intact ? tx("Sağlam", "Healthy") : tx("Salt okunur", "Read-only"), s.intact ? ui::Tone::Green : ui::Tone::Orange, true);
        } else {
            ui::pill(tx("Boş", "Empty"), ui::Tone::Grey, true);
        }
        ImGui::PopID();
    }
    ImGui::PopStyleVar();
    ImGui::EndTable();
    ImGui::Dummy(ImVec2(0, 0));
    if (ui::button(tx("Başka kayıttan karakter ekle…", "Bring in a character…"), !g.running)) {
        import_paths(pick_paths(false, tx(L"Karakterin olduğu kayıt dosyasını seç", L"Choose the save file with the character"), true));
    }
    ui::item_tooltip(tx("Başka bir kayıt dosyasındaki karakteri kendi kaydına ekler. Dosya .sl2, .co2 ya da indirdiğin arşiv olabilir.",
        "Adds a character from another save file to one of your saves. The file can be .sl2, .co2 or the archive you downloaded."));
    ui::end_card();
}

} // namespace

void select_character(int slot)
{
    g_selected = slot;
}

void draw_characters(float height, const save::SaveFile& file)
{
    ensure_loaded(file);
    if (!g_error.empty()) {
        ui::begin_card("char_error", ImVec2(0, height));
        draw_empty_state(tx("Bu kayıt düzenlenemez", "This save cannot be edited"), g_error);
        ui::end_card();
        return;
    }
    g_file = &file;
    draw_split(height, draw_list, draw_detail);
}
