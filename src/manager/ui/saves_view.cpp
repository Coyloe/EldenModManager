// "Kayıtlar": save backups (core: save_manager.cpp, spec/SPEC-delta-v3.md §2).
// Left: save file picker, "Şimdi yedekle", auto-backup switch, backup list. Right: details, Geri yükle / Sil (both confirmed).
#include "manager/lang.h"
#include "app_state.h"
#include "theme.h"
#include "unroll.h"

#include <algorithm>
#include "manager/core/coop.h"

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

// Labels the program itself gives are stored in Turkish (old backups must keep working).
std::string shown_label(const std::string& label)
{
    if (label == "editor-oncesi") {
        return tx("düzenleme öncesi", "before edit");
    }
    if (label == "geri-yukleme-oncesi") {
        return tx("geri yükleme öncesi", "before restore");
    }
    if (label == "kopya-oncesi") {
        return tx("kopyalama öncesi", "before copy");
    }
    return label;
}

char g_label[64] = "";
bool g_ask_restore = false, g_ask_delete = false;
fs::path g_flash_dir; // gold flash (400 ms) on the backup just made or restored
double g_flash_t0 = -10;
double g_list_t0 = -10; // rows stagger in (25 ms apart, first 12, 6px, 180 ms) when the page opens
int g_list_frame = -10;

const save::SaveFile* current_save()
{
    return g.save_index < g.saves.size() ? &g.saves[g.save_index] : nullptr;
}

const save::Backup* selected_backup()
{
    for (const auto& b : g.backups) {
        if (b.dir == g.backup_selected) {
            return &b;
        }
    }
    return nullptr;
}

std::string g_coop_ext; // Seamless Co-op's save_file_extension, read with the save list

int g_page = 0; // 0 Yedekler, 1 Karakterler

} // namespace

std::string save_label(const save::SaveFile& s)
{
    const auto mods = g.ini.find("savefile"); // which mod keeps its own save, from the loader's config
    const std::string kind = save::save_kind(u8(s.path.extension().native()), g_coop_ext,
        mods == g.ini.end() ? IniSection {} : mods->second);
    return kind + "  ·  " + u8(s.steam_id); // the kind first: it stays readable when the box is narrow
}

namespace {

void draw_restore_modal(const save::Backup& b, const save::SaveFile& s)
{
    if (g_ask_restore) {
        ImGui::OpenPopup("restore_backup");
        g_ask_restore = false;
    }
    ImGui::SetNextWindowPos(ImGui::GetMainViewport()->GetCenter(), ImGuiCond_Appearing, ImVec2(0.5f, 0.5f));
    ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ui::dialog_padding());
    if (ImGui::BeginPopupModal("restore_backup", nullptr, ImGuiWindowFlags_AlwaysAutoResize | ImGuiWindowFlags_NoTitleBar)) {
        ImGui::PushFont(ui::title_font());
        ImGui::TextUnformatted(std::string(tx("Bu yedek geri yüklensin mi?", "Restore this backup?")).c_str());
        ImGui::PopFont();
        ui::text2((tx("Yedek: ", "Backup: ") + b.created.substr(0, 19) + (b.label.empty() ? "" : "  ·  " + shown_label(b.label))).c_str());
        ui::text2(tx("Mevcut kayıt önce \"geri yükleme öncesi\" etiketiyle yedeklenir; istersen geri dönebilirsin.", "The current save is first backed up with the label \"before restore\"; you can go back to it."));
        ImGui::Dummy(ImVec2(0, 4));
        if (ui::primary_button(tx("Geri yükle", "Restore"), !g.running)) {
            const std::string err = save::restore_backup(g.backups_root, b, s);
            g.message = err.empty() ? tx("Yedek geri yüklendi.", "Backup restored.") : err;
            if (err.empty()) {
                g_flash_dir = b.dir;
                g_flash_t0 = ImGui::GetTime();
            }
            rescan_saves();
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

void draw_delete_modal(const save::Backup& b)
{
    if (g_ask_delete) {
        ImGui::OpenPopup("delete_backup");
        g_ask_delete = false;
    }
    ImGui::SetNextWindowPos(ImGui::GetMainViewport()->GetCenter(), ImGuiCond_Appearing, ImVec2(0.5f, 0.5f));
    ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ui::dialog_padding());
    if (ImGui::BeginPopupModal("delete_backup", nullptr, ImGuiWindowFlags_AlwaysAutoResize | ImGuiWindowFlags_NoTitleBar)) {
        ImGui::PushFont(ui::title_font());
        ImGui::TextUnformatted(std::string(tx("Yedek silinsin mi?", "Delete the backup?")).c_str());
        ImGui::PopFont();
        ui::text2(tx("Geri Dönüşüm Kutusu'na taşınır. Oradan geri alınabilir.", "It will move to the Recycle Bin. You can restore it from there."));
        ImGui::Dummy(ImVec2(0, 4));
        if (ui::danger_button(tx("Sil", "Delete"))) {
            g.message = save::delete_backup(b, true) ? tx("Yedek Geri Dönüşüm Kutusu'na taşındı.", "Backup moved to the Recycle Bin.") : tx("Yedek silinemedi (dosya kullanımda olabilir).", "Could not delete the backup (the file may be in use).");
            g.backup_selected.clear();
            rescan_saves();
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
    ui::begin_card("save_detail", ImVec2(0, height));
    const save::Backup* b = selected_backup();
    const save::SaveFile* s = current_save();
    static fs::path prev_dir; // a new selection: content fades in and slides up 8px over 200 ms
    static double fade_t0 = -10;
    if (b && b->dir != prev_dir) {
        prev_dir = b->dir;
        fade_t0 = ImGui::GetTime();
    } else if (!b && !prev_dir.empty()) {
        prev_dir.clear();
    }
    if (!b || !s) {
        draw_empty_state(tx("Yedekler", "Backups"), tx("Ayrıntı ve geri yükleme için soldaki listeden bir yedek seç.", "Pick a backup from the list on the left to see it or restore it."),
            { tx("Geri yüklemeden önce mevcut kayıt da yedeklenir", "The current save is backed up too before restoring"),
                tx("Oyun başlarken otomatik yedek alınabilir; son ", "A backup can be taken automatically when the game starts; the last ") + std::to_string(g.backup_keep) + tx(" yedek saklanır", " are kept"),
                tx("Yedekler oyunun kayıt klasörünün dışında saklanır", "Backups are kept outside the game's save folder") });
        ui::end_card();
        return;
    }
    const char* const hint = g.running ? tx("Oyun açıkken geri yükleme yapılamaz.", "Cannot restore while the game is running.")
        : b->intact ? tx("Geri yüklemeden önce mevcut kayıt yedeklenir.", "The current save is backed up before restoring.") : tx("Bozuk yedek geri yüklenemez.", "A damaged backup cannot be restored.");
    ImGui::PushFont(ui::small_font());
    const float hint_h = ImGui::CalcTextSize(hint, nullptr, false, ImGui::GetContentRegionAvail().x).y;
    ImGui::PopFont();
    const float actions_h = ImGui::GetFrameHeightWithSpacing() + hint_h + ImGui::GetStyle().ItemSpacing.y;
    begin_detail_body("save_body", actions_h);
    ImDrawList* fdl = ImGui::GetWindowDrawList();
    const int fx = fx_begin(fdl);
    ImGui::PushFont(ui::title_font());
    ImGui::TextUnformatted(b->created.substr(0, 16).c_str());
    ImGui::PopFont();
    ui::pill(b->automatic ? tx("Otomatik", "Automatic") : tx("Elle", "Manual"), ui::Tone::Info);
    ImGui::SameLine();
    ui::pill(b->intact ? tx("Sağlam", "Healthy") : tx("Bozuk", "Damaged"), b->intact ? ui::Tone::Green : ui::Tone::Red);
    ImGui::Separator();
    if (!b->label.empty() && !b->automatic) {
        ui::field(tx("Etiket", "Label"), shown_label(b->label));
    }
    ui::field(tx("Karakterler", "Characters"), b->characters.empty() ? "—" : b->characters);
    ui::field(tx("Klasör", "Folder"), u8(b->dir.native()));
    const float fe = anim_ease(fade_t0, 0.0f, 0.2f);
    fx_end(fdl, fx, fe, (1.0f - fe) * 8.0f * (ImGui::GetFontSize() / 17.0f));
    ImGui::EndChild();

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
    if (ui::button(tx("Geri yükle", "Restore"), !g.running && b->intact)) {
        g_ask_restore = true;
    }
    ImGui::SameLine();
    if (ui::danger_button(tx("Sil", "Delete"))) {
        g_ask_delete = true;
    }
    draw_restore_modal(*b, *s);
    draw_delete_modal(*b);
    ui::end_card();
}

void draw_toolbar(const save::SaveFile& s)
{
    // The picker shrinks first, so the label field and "Şimdi yedekle" stay on the row in a narrow window.
    const ImGuiStyle& st = ImGui::GetStyle();
    const float gap = ImGui::GetFontSize() * 0.8f;
    const float inset = st.CellPadding.x; // in line with the table's text below
    ImGui::Indent(inset);
    ImGui::PushStyleVar(ImGuiStyleVar_ItemSpacing, ImVec2(gap, st.ItemSpacing.y));
    const float button_w = ImGui::CalcTextSize(tx("Şimdi yedekle", "Back up now")).x + st.FramePadding.x * 2;
    const float rest = ImGui::GetFontSize() * 10.5f + button_w + st.ItemSpacing.x * 2;
    if (g.saves.size() > 1) {
        ImGui::SetNextItemWidth(std::max(ImGui::GetFontSize() * 7, std::min(ImGui::GetFontSize() * 22, ImGui::GetContentRegionAvail().x - rest)));
        if (ui::begin_combo("##save_file", save_label(s).c_str())) {
            for (size_t i = 0; i < g.saves.size(); ++i) {
                if (ImGui::Selectable(save_label(g.saves[i]).c_str(), i == g.save_index)) {
                    g.save_index = i;
                    g.backup_selected.clear();
                    rescan_saves();
                }
            }
            ui::end_combo();
        }
    } else {
        ImGui::AlignTextToFramePadding();
        ImGui::TextUnformatted(save_label(s).c_str());
    }
    ImGui::SameLine();
    ImGui::SetNextItemWidth(std::clamp(ImGui::GetContentRegionAvail().x - button_w - st.ItemSpacing.x, ImGui::GetFontSize() * 4, ImGui::GetFontSize() * 10.5f));
    ImGui::InputTextWithHint("##label", tx("Etiket (isteğe bağlı)", "Label (optional)"), g_label, sizeof(g_label));
    ImGui::SameLine();
    if (ui::button(tx("Şimdi yedekle", "Back up now"))) {
        save::Backup b;
        const std::string err = save::backup_save(g.backups_root, s, g_label, false, &b);
        g.message = !err.empty() ? err : b.intact ? tx("Yedek alındı.", "Backup created.") : tx("Yedek alındı ama kayıt bozuk görünüyor (MD5 tutmuyor).", "Backup created, but the save looks damaged (MD5 does not match).");
        g_label[0] = 0;
        g.backup_selected = b.dir;
        if (err.empty()) {
            g_flash_dir = b.dir;
            g_flash_t0 = ImGui::GetTime();
        }
        rescan_saves();
    }
    ImGui::PopStyleVar();
    ImGui::Dummy(ImVec2(0, gap * 0.8f)); // the switch is its own row, not part of the fields above

    const float toggle_h = ImGui::GetFrameHeight() * 0.82f;
    const float y = ImGui::GetCursorPosY();
    if (ui::toggle("auto_backup", g.auto_backup)) {
        g.auto_backup = !g.auto_backup;
        save_settings();
    }
    ImGui::SameLine(0, ImGui::GetFontSize() * 0.6f);
    ImGui::SetCursorPosY(y + (toggle_h - ImGui::GetTextLineHeight()) * 0.5f);
    const float label_y = ImGui::GetCursorPosY();
    ImGui::TextUnformatted(tx("Oyunu başlatırken yedek al", "Back up when starting the game"));
    ImGui::SameLine();
    ImGui::SetCursorPosY(label_y);
    ui::text2((tx("(son ", "(the last ") + std::to_string(g.backup_keep) + tx(" otomatik yedek saklanır)", " automatic backups are kept)")).c_str());
    ImGui::Unindent(inset);
}

void draw_list(float width, float height)
{
    ui::begin_card("save_list", ImVec2(width, height));
    const save::SaveFile* s = current_save();
    if (!s) {
        draw_empty_state(tx("Kayıt bulunamadı", "No save found"), tx("Elden Ring kayıtları burada aranır: ", "Elden Ring saves are looked for here: ") + u8(g.save_root.native()), {}, false);
        ui::end_card();
        return;
    }
    draw_toolbar(*s);
    ImGui::Spacing();
    if (g.backups.empty()) {
        draw_empty_state(tx("Henüz yedek yok", "No backups yet"), tx("\"Şimdi yedekle\" ile kaydının bir kopyasını al.", "Use \"Back up now\" to keep a copy of your save."), {}, false);
        ui::end_card();
        return;
    }
    const ImGuiTableFlags flags = ImGuiTableFlags_ScrollY | ImGuiTableFlags_BordersInnerH | ImGuiTableFlags_PadOuterX;
    ImGuiStorage* const storage = ImGui::GetStateStorage();
    const ImGuiID scroll_key = ImGui::GetID("backups");
    if (!ImGui::BeginTable("backups", 3, flags, ImVec2(list_width("backups"), 0))) {
        ui::end_card();
        return;
    }
    note_scroll(storage, scroll_key);
    ImGui::TableSetupScrollFreeze(0, 1);
    ImGui::TableSetupColumn(tx("Yedek", "Backup"), ImGuiTableColumnFlags_WidthStretch);
    ImGui::TableSetupColumn(tx("Tür", "Type"), ImGuiTableColumnFlags_WidthFixed, ImGui::CalcTextSize(tx("Otomatik    ", "Automatic    ")).x * 1.2f);
    ImGui::TableSetupColumn(tx("Durum", "Status"), ImGuiTableColumnFlags_WidthFixed, ImGui::CalcTextSize(tx("Sağlam    ", "Healthy    ")).x * 1.2f);
    ImGui::PushFont(ui::small_font());
    ImGui::PushStyleColor(ImGuiCol_Text, ImGui::ColorConvertU32ToFloat4(ui::col::text2));
    ui::table_headers(0b110);
    ImGui::PopStyleColor();
    ImGui::PopFont();

    const float row_h = std::floor(56 * ImGui::GetFontSize() / 17.0f); // as on My Mods
    ImGui::PushStyleVar(ImGuiStyleVar_CellPadding, ImVec2(ImGui::GetStyle().CellPadding.x, 0));
    if (ImGui::GetFrameCount() - g_list_frame > 1) { // the page was just opened: restart the stagger
        g_list_t0 = ImGui::GetTime();
    }
    g_list_frame = ImGui::GetFrameCount();
    ImDrawList* dl = ImGui::GetWindowDrawList();
    const float slide = 6.0f * (ImGui::GetFontSize() / 17.0f);
    int chosen = -1;
    for (size_t i = 0; i < g.backups.size(); ++i) {
        chosen = g.backups[i].dir == g.backup_selected ? (int)i : chosen;
    }
    const int key_row = ui::list_key(chosen, (int)g.backups.size());
    if (key_row >= 0) {
        g.backup_selected = g.backups[key_row].dir;
    }
    for (size_t i = 0; i < g.backups.size(); ++i) {
        const auto& b = g.backups[i];
        const float re = i < 12 ? anim_ease(g_list_t0, 0.025f * (float)i, 0.18f) : 1.0f;
        ImGui::PushID((int)i);
        ImGui::TableNextRow(ImGuiTableRowFlags_None, row_h);
        const int fx = fx_begin(dl); // after TableNextRow: it paints the previous row's background
        if (b.dir == g.backup_selected) {
            ImGui::TableSetBgColor(ImGuiTableBgTarget_RowBg0, ui::col::selection);
        }
        if (!g_flash_dir.empty() && b.dir == g_flash_dir) {
            const float a = 1.0f - anim_ease(g_flash_t0, 0.0f, 0.4f);
            if (a > 0.01f) {
                ImGui::TableSetBgColor(ImGuiTableBgTarget_RowBg0, ui::with_alpha(ui::col::accent, a * 0.27f));
            }
        }
        ImGui::TableSetColumnIndex(0);
        const ImVec2 top = ImGui::GetCursorPos();
        ImGui::PushStyleVar(ImGuiStyleVar_ItemSpacing, ImVec2(ImGui::GetStyle().ItemSpacing.x, 0)); // the hit box stays inside the row
        const bool picked = ImGui::Selectable("##row", false, ImGuiSelectableFlags_SpanAllColumns, ImVec2(0, row_h));
        ImGui::PopStyleVar();
        if ((int)i == key_row) {
            ImGui::ScrollToItem(ImGuiScrollFlags_KeepVisibleEdgeY);
        }
        ui::row_hover(b.dir == g.backup_selected);
        if (picked) {
            g.backup_selected = b.dir;
        }
        auto center = [&](float h) { ImGui::SetCursorPosY(top.y + (row_h - h) * 0.5f); };
        ImGui::SetCursorPosX(top.x);
        center(ImGui::GetTextLineHeight() + ImGui::GetStyle().ItemSpacing.y * 0.3f + ui::small_font()->FontSize);
        ImGui::TextUnformatted((b.created.substr(0, 16) + (b.label.empty() || b.automatic ? "" : "  ·  " + shown_label(b.label))).c_str());
        ImGui::SetCursorPosY(ImGui::GetCursorPosY() - ImGui::GetStyle().ItemSpacing.y * 0.7f);
        ImGui::PushFont(ui::small_font());
        if (b.characters.empty()) {
            ui::text2("—");
        } else {
            ui::text2_clipped(b.characters, ImGui::GetContentRegionAvail().x);
        }
        ImGui::PopFont();

        ImGui::TableSetColumnIndex(1);
        center(ImGui::GetFrameHeight());
        ImGui::AlignTextToFramePadding();
        ui::text2_centered(b.automatic ? tx("Otomatik", "Automatic") : tx("Elle", "Manual"));
        ImGui::TableSetColumnIndex(2);
        center(ImGui::GetFrameHeight());
        ui::pill(b.intact ? tx("Sağlam", "Healthy") : tx("Bozuk", "Damaged"), b.intact ? ui::Tone::Green : ui::Tone::Red, true);
        ImGui::PopID();
        fx_end(dl, fx, re, (1.0f - re) * slide);
    }
    ImGui::PopStyleVar();
    ImGui::EndTable();
    ui::end_card();
}

} // namespace

void rescan_saves()
{
    g.saves = save::find_saves(g.save_root);
    if (g.game_dir) {
        g_coop_ext = mgr::read_coop_settings(*g.game_dir)["save_file_extension"];
    }
    if (g.save_index >= g.saves.size()) {
        g.save_index = 0;
    }
    g.backups = g.saves.empty() ? std::vector<save::Backup> {} : save::list_backups(g.backups_root, g.saves[g.save_index]);
    for (const auto& b : g.backups) {
        ui::need_glyphs(b.characters);
    }
}

std::string auto_backup_before_launch()
{
    if (!g.auto_backup) {
        return "";
    }
    // Every save file, not only the one shown on the page: co-op and overhaul launches play on their own files.
    std::string err;
    for (const save::SaveFile& s : save::find_saves(g.save_root)) {
        const std::string failed = save::backup_save(g.backups_root, s, "otomatik", true);
        if (failed.empty()) {
            save::prune_auto_backups(g.backups_root, s, (size_t)g.backup_keep, true);
        } else if (err.empty()) {
            err = failed;
        }
    }
    return err.empty() ? "" : tx("Otomatik yedek alınamadı (", "Automatic backup failed (") + err + tx("); oyun yine de başlatıldı.", "); the game was started anyway.");
}

void show_character(const fs::path& file, int slot)
{
    rescan_saves(); // the list is newest first: the file just written may have moved
    for (size_t i = 0; i < g.saves.size(); ++i) {
        if (g.saves[i].path == file && i != g.save_index) {
            g.save_index = i;
            g.backup_selected.clear();
            rescan_saves();
            break;
        }
    }
    g.tab = TabSaves;
    g_page = 1;
    select_character(slot);
}

void draw_saves(float height)
{
    const float y = ImGui::GetCursorPosY();
    const char* pages[] = { tx("Yedekler", "Backups"), tx("Karakterler", "Characters") };
    ui::segmented("saves_page", &g_page, pages, 2);
    height -= ImGui::GetCursorPosY() - y;
    if (g_page == 1 && current_save()) {
        draw_characters(height, *current_save());
        return;
    }
    draw_split(height, draw_list, draw_detail);
}
