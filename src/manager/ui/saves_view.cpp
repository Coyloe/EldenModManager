// "Kayıtlar": save backups (core: save_manager.cpp, spec/SPEC-delta-v3.md §2).
// Left: save file picker, "Şimdi yedekle", auto-backup switch, backup list. Right: details, Geri yükle / Sil (both confirmed).
#include "app_state.h"
#include "theme.h"
#include "unroll.h"

#include <algorithm>
#include "manager/core/coop.h"

#include <imgui.h>

// Motion helpers: mod_view.cpp (fade/slide, time-based ease-out cubic) and mod_scan.cpp (animated section).
bool anim_on();
float anim_ease(double t0, float delay, float dur);
int fx_begin(ImDrawList* dl);
void fx_end(ImDrawList* dl, int first, float alpha, float dy);
bool section_begin(ImGuiID id, bool open);
void section_end();

namespace {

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

std::string file_label(const save::SaveFile& s)
{
    const auto mods = g.ini.find("savefile"); // which mod keeps its own save, from the loader's config
    const std::string kind = save::save_kind(u8(s.path.extension().native()), g_coop_ext,
        mods == g.ini.end() ? IniSection {} : mods->second);
    return kind + "  ·  " + u8(s.steam_id); // the kind first: it stays readable when the box is narrow
}

void draw_restore_modal(const save::Backup& b, const save::SaveFile& s)
{
    if (g_ask_restore) {
        ImGui::OpenPopup("restore_backup");
        g_ask_restore = false;
    }
    ImGui::SetNextWindowPos(ImGui::GetMainViewport()->GetCenter(), ImGuiCond_Appearing, ImVec2(0.5f, 0.5f));
    ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(24, 20));
    if (ImGui::BeginPopupModal("restore_backup", nullptr, ImGuiWindowFlags_AlwaysAutoResize | ImGuiWindowFlags_NoTitleBar)) {
        ImGui::PushFont(ui::title_font());
        ImGui::TextUnformatted(std::string("Bu yedek geri yüklensin mi?").c_str());
        ImGui::PopFont();
        ui::text2(("Yedek: " + b.created.substr(0, 19) + (b.label.empty() ? "" : "  ·  " + b.label)).c_str());
        ui::text2("Mevcut kayıt önce \"geri-yukleme-oncesi\" etiketiyle yedeklenir; istersen geri dönebilirsin.");
        ImGui::Dummy(ImVec2(0, 4));
        if (ui::primary_button("Geri yükle", !g.running)) {
            const std::string err = save::restore_backup(g.backups_root, b, s);
            g.message = err.empty() ? "Yedek geri yüklendi." : err;
            if (err.empty()) {
                g_flash_dir = b.dir;
                g_flash_t0 = ImGui::GetTime();
            }
            rescan_saves();
            ImGui::CloseCurrentPopup();
        }
        ImGui::SameLine();
        if (ui::button("Vazgeç")) {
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
    ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(24, 20));
    if (ImGui::BeginPopupModal("delete_backup", nullptr, ImGuiWindowFlags_AlwaysAutoResize | ImGuiWindowFlags_NoTitleBar)) {
        ImGui::PushFont(ui::title_font());
        ImGui::TextUnformatted(std::string("Yedek silinsin mi?").c_str());
        ImGui::PopFont();
        ui::text2("Geri Dönüşüm Kutusu'na taşınır. Oradan geri alınabilir.");
        ImGui::Dummy(ImVec2(0, 4));
        if (ui::danger_button("Sil")) {
            g.message = save::delete_backup(b, true) ? "Yedek Geri Dönüşüm Kutusu'na taşındı." : "Yedek silinemedi (dosya kullanımda olabilir).";
            g.backup_selected.clear();
            rescan_saves();
            ImGui::CloseCurrentPopup();
        }
        ImGui::SameLine();
        if (ui::button("Vazgeç")) {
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
        draw_empty_state(height, "Yedekler", "Ayrıntı ve geri yükleme için soldaki listeden bir yedek seç.",
            { "Geri yüklemeden önce mevcut kayıt da yedeklenir",
                "Oyun başlarken otomatik yedek alınabilir; son " + std::to_string(g.backup_keep) + " yedek saklanır",
                "Yedekler oyunun kayıt klasörünün dışında saklanır" });
        ui::end_card();
        return;
    }
    const float actions_h = ImGui::GetFrameHeightWithSpacing() * 2.0f;
    ImGui::BeginChild("save_body", ImVec2(0, ImGui::GetContentRegionAvail().y - actions_h));
    ImDrawList* fdl = ImGui::GetWindowDrawList();
    const int fx = fx_begin(fdl);
    ImGui::PushFont(ui::title_font());
    ImGui::TextUnformatted(b->created.substr(0, 16).c_str());
    ImGui::PopFont();
    ui::pill(b->automatic ? "Otomatik" : "Elle", ui::Tone::Info);
    ImGui::SameLine();
    ui::pill(b->intact ? "Sağlam" : "Bozuk", b->intact ? ui::Tone::Green : ui::Tone::Red);
    ImGui::Separator();
    if (!b->label.empty() && !b->automatic) {
        ui::field("Etiket", b->label);
    }
    ui::field("Karakterler", b->characters.empty() ? "—" : b->characters);
    ui::field("Klasör", u8(b->dir.native()));
    const float fe = anim_ease(fade_t0, 0.0f, 0.2f);
    fx_end(fdl, fx, fe, (1.0f - fe) * 8.0f * (ImGui::GetFontSize() / 17.0f));
    ImGui::EndChild();

    ImGui::PushFont(ui::small_font());
    if (g.running) {
        ImGui::PushStyleColor(ImGuiCol_Text, ImGui::ColorConvertU32ToFloat4(ui::col::orange));
        ImGui::TextUnformatted("Oyun açıkken geri yükleme yapılamaz.");
        ImGui::PopStyleColor();
    } else {
        ui::text2(b->intact ? "Geri yüklemeden önce mevcut kayıt yedeklenir." : "Bozuk yedek geri yüklenemez.");
    }
    ImGui::PopFont();
    if (ui::primary_button("Geri yükle", !g.running && b->intact)) {
        g_ask_restore = true;
    }
    ImGui::SameLine();
    if (ui::danger_button("Sil")) {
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
    ImGui::PushStyleVar(ImGuiStyleVar_ItemSpacing, ImVec2(gap, st.ItemSpacing.y));
    const float rest = ImGui::GetFontSize() * 10.5f + ImGui::CalcTextSize("Şimdi yedekle").x + st.FramePadding.x * 2 + st.ItemSpacing.x * 2;
    if (g.saves.size() > 1) {
        ImGui::SetNextItemWidth(std::max(ImGui::GetFontSize() * 7, std::min(ImGui::GetFontSize() * 22, ImGui::GetContentRegionAvail().x - rest)));
        if (ui::begin_combo("##save_file", file_label(s).c_str())) {
            for (size_t i = 0; i < g.saves.size(); ++i) {
                if (ImGui::Selectable(file_label(g.saves[i]).c_str(), i == g.save_index)) {
                    g.save_index = i;
                    g.backup_selected.clear();
                    rescan_saves();
                }
            }
            ui::end_combo();
        }
    } else {
        ImGui::AlignTextToFramePadding();
        ImGui::TextUnformatted(file_label(s).c_str());
    }
    ImGui::SameLine();
    ImGui::SetNextItemWidth(ImGui::GetFontSize() * 10.5f);
    ImGui::InputTextWithHint("##label", "Etiket (isteğe bağlı)", g_label, sizeof(g_label));
    ImGui::SameLine();
    if (ui::primary_button("Şimdi yedekle")) {
        save::Backup b;
        const std::string err = save::backup_save(g.backups_root, s, g_label, false, &b);
        g.message = !err.empty() ? err : b.intact ? "Yedek alındı." : "Yedek alındı ama kayıt bozuk görünüyor (MD5 tutmuyor).";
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
    ImGui::TextUnformatted("Oyunu başlatırken yedek al");
    ImGui::SameLine();
    ImGui::SetCursorPosY(label_y);
    ui::text2(("(son " + std::to_string(g.backup_keep) + " otomatik yedek saklanır)").c_str());
}

void draw_list(float width, float height)
{
    ui::begin_card("save_list", ImVec2(width, height));
    const save::SaveFile* s = current_save();
    if (!s) {
        ImGui::SetCursorPosY(height * 0.38f);
        ImGui::TextUnformatted("Kayıt bulunamadı");
        ImGui::PushTextWrapPos(0);
        ui::text2(("Elden Ring kayıtları burada aranır: " + u8(g.save_root.native())).c_str());
        ImGui::PopTextWrapPos();
        ui::end_card();
        return;
    }
    draw_toolbar(*s);
    ImGui::Spacing();
    if (g.backups.empty()) {
        ImGui::SetCursorPosY(height * 0.42f);
        ImGui::TextUnformatted("Henüz yedek yok");
        ui::text2("\"Şimdi yedekle\" ile kaydının bir kopyasını al.");
        ui::end_card();
        return;
    }
    const ImGuiTableFlags flags = ImGuiTableFlags_ScrollY | ImGuiTableFlags_BordersInnerH | ImGuiTableFlags_PadOuterX;
    if (!ImGui::BeginTable("backups", 3, flags)) {
        ui::end_card();
        return;
    }
    ImGui::TableSetupScrollFreeze(0, 1);
    ImGui::TableSetupColumn("Yedek", ImGuiTableColumnFlags_WidthStretch);
    ImGui::TableSetupColumn("Tür", ImGuiTableColumnFlags_WidthFixed, ImGui::CalcTextSize("Otomatik    ").x * 1.2f);
    ImGui::TableSetupColumn("Durum", ImGuiTableColumnFlags_WidthFixed, ImGui::CalcTextSize("Sağlam    ").x * 1.2f);
    ImGui::PushFont(ui::small_font());
    ImGui::PushStyleColor(ImGuiCol_Text, ImGui::ColorConvertU32ToFloat4(ui::col::text2));
    ui::table_headers();
    ImGui::PopStyleColor();
    ImGui::PopFont();

    const float row_h = ImGui::GetFrameHeight() * 1.55f;
    if (ImGui::GetFrameCount() - g_list_frame > 1) { // the page was just opened: restart the stagger
        g_list_t0 = ImGui::GetTime();
    }
    g_list_frame = ImGui::GetFrameCount();
    ImDrawList* dl = ImGui::GetWindowDrawList();
    const float slide = 6.0f * (ImGui::GetFontSize() / 17.0f);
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
                ImGui::TableSetBgColor(ImGuiTableBgTarget_RowBg0, IM_COL32(0xD4, 0xA6, 0x3F, (int)(a * 70.0f)));
            }
        }
        ImGui::TableSetColumnIndex(0);
        const ImVec2 top = ImGui::GetCursorPos();
        const bool picked = ImGui::Selectable("##row", false, ImGuiSelectableFlags_SpanAllColumns, ImVec2(0, row_h));
        ui::row_hover(b.dir == g.backup_selected);
        if (picked) {
            g.backup_selected = b.dir;
        }
        auto center = [&](float h) { ImGui::SetCursorPosY(top.y + (row_h - h) * 0.5f); };
        ImGui::SetCursorPosX(top.x);
        center(ImGui::GetTextLineHeight() + ImGui::GetStyle().ItemSpacing.y * 0.3f + ui::small_font()->FontSize);
        ImGui::TextUnformatted((b.created.substr(0, 16) + (b.label.empty() || b.automatic ? "" : "  ·  " + b.label)).c_str());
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
        ui::text2(b.automatic ? "Otomatik" : "Elle");
        ImGui::TableSetColumnIndex(2);
        center(ImGui::GetFrameHeight());
        ui::pill(b.intact ? "Sağlam" : "Bozuk", b.intact ? ui::Tone::Green : ui::Tone::Red);
        ImGui::PopID();
        fx_end(dl, fx, re, (1.0f - re) * slide);
    }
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
}

std::string auto_backup_before_launch()
{
    const save::SaveFile* s = current_save();
    if (!g.auto_backup || !s) {
        return "";
    }
    const std::string err = save::backup_save(g.backups_root, *s, "otomatik", true);
    if (err.empty()) {
        save::prune_auto_backups(g.backups_root, *s, (size_t)g.backup_keep, true);
    }
    return err.empty() ? "" : "Otomatik yedek alınamadı (" + err + "); oyun yine de başlatıldı.";
}

void draw_saves(float height)
{
    static int page = 0; // 0 Yedekler, 1 Karakterler
    const float y = ImGui::GetCursorPosY();
    const char* pages[] = { "Yedekler", "Karakterler" };
    ui::segmented("saves_page", &page, pages, 2);
    height -= ImGui::GetCursorPosY() - y;
    if (page == 1 && current_save()) {
        draw_characters(height, *current_save());
        return;
    }
    const float spacing = ImGui::GetStyle().ItemSpacing.x;
    const float avail = ImGui::GetContentRegionAvail().x;
    const float detail_w = std::max(avail * 0.36f, ImGui::GetFontSize() * 20);
    draw_list(avail - detail_w - spacing, height);
    ImGui::SameLine();
    draw_detail(height);
}
