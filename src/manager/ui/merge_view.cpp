// The "Combine mods" window: every mod that changes game values, a switch for each, one button (saves backed up
// first), and the clashes for whoever opens them.
#include "lang.h"
#include "app_state.h"
#include "theme.h"
#include "manager/core/merged_mod.h"

#include <algorithm>
#include <chrono>
#include <future>
#include <imgui.h>

namespace {

struct Done {
    std::string backup_error;
    MergeResult result;
};

struct Window {
    bool open = false;          // show it this frame
    std::future<Done> job;      // a merge in progress
    std::string error;
    char search[128] {};
    std::vector<mgr::ModEntry> mods; // every candidate, winner first
    std::set<std::string> picked;    // the switches
    bool pick_reset = true;          // take the switches from what is on now
    std::optional<mgr::MergedInfo> info;
    mgr::MergedState state = mgr::MergedState::None;
    double next_check = 0;
    bool reload = true;         // info and the shown rows are out of date
    std::string filtered_for;   // the search the rows below were picked with
    std::vector<size_t> rows;   // clashes that match it
} s_merge;

void refresh_merge()
{
    Window& w = s_merge;
    if (!g.game_dir) {
        w.mods.clear();
        w.state = mgr::MergedState::None;
        return;
    }
    const mgr::MergedState before = w.state;
    w.mods = mgr::merge_candidates(g.mods);
    if (w.pick_reset) {
        w.pick_reset = false;
        w.picked.clear();
        for (const mgr::ModEntry& m : w.mods) {
            if (m.enabled) {
                w.picked.insert(m.name);
            }
        }
    }
    w.state = mgr::merged_state(*g.game_dir, g.mods);
    if (w.state == mgr::MergedState::Stale && before != mgr::MergedState::Stale && !ImGui::IsPopupOpen("merge_regulation")) {
        g.message = tx("Birleştirilen modlar değişti. \"Modları birleştir\" penceresinden yeniden birleştir.",
            "The combined mods changed. Combine them again in \"Combine mods\".");
    }
    if (w.reload) {
        w.reload = false;
        w.info = mgr::read_merged_info(*g.game_dir);
        w.filtered_for = "\n"; // never a search: filter again
    }
}

void start_merge()
{
    Window& w = s_merge;
    w.error.clear();
    std::vector<MergeMod> sources;
    for (const mgr::ModEntry& m : w.mods) {
        if (w.picked.count(m.name)) {
            sources.push_back({ m.name, m.path / L"regulation.bin" });
        }
    }
    w.job = std::async(std::launch::async, [game = *g.game_dir, sources, saves = g.save_root, backups = g.backups_root] {
        Done done;
        try { // an exception here would end the whole app when the result is read
            for (const save::SaveFile& s : save::find_saves(saves)) {
                done.backup_error = save::backup_save(backups, s, tx("birleştirme öncesi", "before merge"), false);
                if (!done.backup_error.empty()) {
                    return done;
                }
            }
            done.result = mgr::build_merged_mod(game, sources);
        } catch (const std::exception& e) {
            done.result.error = tx("Birleştirme yapılamadı: ", "The merge failed: ") + std::string(e.what());
        }
        return done;
    });
}

void finish_merge()
{
    Window& w = s_merge;
    const Done done = w.job.get();
    if (!done.backup_error.empty()) {
        w.error = tx("Kayıtlar yedeklenemediği için birleştirme yapılmadı: ", "Nothing was merged because the saves could not be backed up: ") + done.backup_error;
    } else if (!done.result.error.empty()) {
        w.error = done.result.error;
    } else if (!mgr::apply_merge_choice(*g.game_dir, w.picked) || !mgr::activate_merged_mod(*g.game_dir)) {
        w.error = tx("Birleştirildi ama modlar açılıp kapatılamadı; listeden elle yap.", "Combined, but the mods could not be switched; do that in the list.");
    }
    rescan_mods();
    rescan_saves();
    w.reload = true;
    w.pick_reset = w.error.empty();
    refresh_merge();
}

void colored(ImU32 color, const std::string& text)
{
    ImGui::PushStyleColor(ImGuiCol_Text, ImGui::ColorConvertU32ToFloat4(color));
    ImGui::TextWrapped("%s", text.c_str());
    ImGui::PopStyleColor();
}

// One row per candidate: switch, name, and arrows for who wins. An arrow moves the mod at once, like in the list.
void draw_choices()
{
    Window& w = s_merge;
    const bool locked = w.job.valid() || g.running;
    // a line is taller than a frame: it is measured from the lowered switch
    const float row = ImGui::GetFrameHeight() * 1.09f + ImGui::GetStyle().ItemSpacing.y;
    const float shown = std::clamp((float)w.mods.size(), 1.0f, 6.0f);
    int move_from = -1, move_to = -1;
    ImGui::BeginChild("merge_mods", ImVec2(0, shown * row));
    for (int i = 0; i < (int)w.mods.size(); ++i) {
        const mgr::ModEntry& m = w.mods[i];
        ImGui::PushID(m.name.c_str());
        const bool on = w.picked.count(m.name) != 0;
        const float line_y = ImGui::GetCursorPosY();
        ImGui::SetCursorPosY(line_y + ImGui::GetFrameHeight() * 0.09f); // the switch is 0.82 of the row: centre it
        if (ui::toggle("pick", on, !locked)) {
            if (on) {
                w.picked.erase(m.name);
            } else {
                w.picked.insert(m.name);
            }
        }
        ImGui::SameLine();
        ImGui::SetCursorPosY(line_y);
        ImGui::AlignTextToFramePadding();
        const float arrows = 2 * ImGui::GetFrameHeight() + ImGui::GetStyle().ItemSpacing.x;
        ui::text_clipped(m.name, ImGui::GetContentRegionAvail().x - arrows - ImGui::GetStyle().ItemSpacing.x);
        ImGui::SameLine(ImGui::GetContentRegionMax().x - arrows);
        ImGui::SetCursorPosY(line_y); // SameLine goes back to the lowered switch
        if (ui::arrow_button("##up", true, !locked && i > 0)) {
            move_from = i, move_to = i - 1;
        }
        ImGui::SameLine();
        ImGui::SetCursorPosY(line_y);
        if (ui::arrow_button("##down", false, !locked && i + 1 < (int)w.mods.size())) {
            move_from = i, move_to = i + 1;
        }
        ImGui::PopID();
    }
    ImGui::EndChild();
    if (move_from < 0) {
        return;
    }
    // The list has other file mods in between: move by the distance in the whole list.
    int from = -1, to = -1, at = 0;
    for (const mgr::ModEntry& m : g.mods) {
        if (m.kind != mgr::ModKind::Files) {
            continue;
        }
        if (m.name == w.mods[move_from].name) {
            from = at;
        }
        if (m.name == w.mods[move_to].name) {
            to = at;
        }
        ++at;
    }
    if (from >= 0 && to >= 0) {
        const mgr::ModEntry moved = w.mods[move_from];
        if (!mgr::move_mod(*g.game_dir, moved, to - from)) {
            w.error = tx("Sıra değiştirilemedi.", "The order could not be changed.");
        }
        rescan_mods();
        refresh_merge();
    }
}

void draw_state()
{
    const Window& w = s_merge;
    const bool few = w.mods.size() < 2;
    switch (w.state) {
    case mgr::MergedState::Current:
        colored(ui::col::green, tx("Güncel: seçilen modlar birlikte çalışıyor.", "Up to date: the chosen mods work together."));
        break;
    case mgr::MergedState::Stale:
        colored(ui::col::orange, few
                ? tx("Birleştirecek iki mod kalmadı: listeden \"Birleştirilmiş modlar\"ı kapat.", "Fewer than two mods are left: turn \"Combined mods\" off in the list.")
                : tx("Modlar, sıraları ya da oyun değişti. Yeniden birleştir.", "The mods, their order or the game changed. Combine again."));
        break;
    case mgr::MergedState::Off:
    case mgr::MergedState::None:
        if (few) {
            colored(ui::col::text2, tx("Birleştirmek için eşya, seviye gibi oyun ayarlarını değiştiren en az iki mod gerekir.", "Combining needs at least two mods that change game values such as items or levels."));
        } else if (w.picked.size() < 2) {
            colored(ui::col::text2, tx("En az iki mod aç.", "Switch on at least two mods."));
        }
        break;
    }
}

void draw_clashes(float height)
{
    Window& w = s_merge;
    if (!w.info || w.state == mgr::MergedState::None) {
        ImGui::Dummy(ImVec2(0, height));
        return;
    }
    const float y = ImGui::GetCursorPosY();
    const size_t total = w.info->clash_count, listed = w.info->clashes.size();
    const std::string head = tx("Ayrıntılar (", "Details (") + std::to_string(total) + tx_n((size_t)total, " çakışma)", " clash)", " clashes)");
    const bool opened = listed && ui::section_header("clashes", head.c_str());
    if (!opened) {
        ImGui::Dummy(ImVec2(0, std::max(0.0f, height - (ImGui::GetCursorPosY() - y))));
        return;
    }
    ImGui::SetNextItemWidth(-1);
    ImGui::InputTextWithHint("##clash_search", tx("Tablo, satır, değer ya da mod ara…", "Search table, row, value or mod…"), w.search, sizeof(w.search));
    if (w.filtered_for != w.search) {
        w.filtered_for = w.search;
        const std::wstring query = fold(w.search);
        w.rows.clear();
        for (size_t i = 0; i < listed; ++i) {
            const MergeClash& c = w.info->clashes[i];
            if (query.empty() || fold(c.table + " " + std::to_string(c.row) + " " + c.field + " " + c.winner + " " + c.loser).find(query) != std::wstring::npos) {
                w.rows.push_back(i);
            }
        }
    }
    const float table_h = std::max(ImGui::GetTextLineHeightWithSpacing() * 3, height - (ImGui::GetCursorPosY() - y));
    const ImGuiTableFlags flags = ImGuiTableFlags_ScrollY | ImGuiTableFlags_BordersInnerH | ImGuiTableFlags_PadOuterX;
    if (!ImGui::BeginTable("clashes", 4, flags, ImVec2(0, table_h))) {
        return;
    }
    ImGui::TableSetupScrollFreeze(0, 1);
    ImGui::TableSetupColumn(tx("Tablo", "Table"), ImGuiTableColumnFlags_WidthStretch, 1.3f);
    ImGui::TableSetupColumn(tx("Satır", "Row"), ImGuiTableColumnFlags_WidthStretch, 0.7f);
    ImGui::TableSetupColumn(tx("Değer", "Value"), ImGuiTableColumnFlags_WidthStretch, 1.3f);
    ImGui::TableSetupColumn(tx("Kazanan", "Winner"), ImGuiTableColumnFlags_WidthStretch, 1.6f);
    ui::table_headers();
    ImGuiListClipper clipper;
    clipper.Begin((int)w.rows.size());
    while (clipper.Step()) {
        for (int i = clipper.DisplayStart; i < clipper.DisplayEnd; ++i) {
            const MergeClash& c = w.info->clashes[w.rows[i]];
            ImGui::TableNextRow();
            ImGui::TableNextColumn();
            ui::text_clipped(c.table, ImGui::GetContentRegionAvail().x);
            ImGui::TableNextColumn();
            ImGui::Text("%d", c.row);
            ImGui::TableNextColumn();
            ui::text_clipped(c.field.empty() ? std::string(tx("(tüm satır)", "(whole row)")) : c.field, ImGui::GetContentRegionAvail().x);
            ImGui::TableNextColumn();
            ui::text_clipped(c.winner, ImGui::GetContentRegionAvail().x);
            if (ImGui::IsItemHovered()) {
                ui::tooltip((c.winner + tx("  ·  ezilen: ", "  ·  over: ") + c.loser).c_str());
            }
        }
    }
    ImGui::EndTable();
}

} // namespace

std::string merge_before_launch()
{
    mgr::LaunchMerge done;
    try {
        done = mgr::prepare_merged_for_launch(*g.game_dir);
    } catch (const std::exception& e) {
        done = { mgr::LaunchMerge::Failed, e.what() };
    }
    rescan_mods();
    s_merge.reload = true;
    s_merge.pick_reset = true;
    refresh_merge();
    const std::string why = done.why.empty() ? std::string() : " " + done.why;
    switch (done.what) {
    case mgr::LaunchMerge::Rebuilt:
        return tx("Birleştirilmiş modlar yeniden hazırlandı.", "The combined mods were rebuilt.");
    case mgr::LaunchMerge::SwitchedOff:
        return tx("Birleştirilmiş modlar güncel değildi, kapatıldı.", "The combined mods were out of date and were switched off.") + why;
    case mgr::LaunchMerge::Failed:
        return tx("Birleştirilmiş modlar güncellenemedi; listeden kapat.", "The combined mods could not be updated; turn them off in the list.") + why;
    case mgr::LaunchMerge::Nothing:
        break;
    }
    return {};
}

mgr::MergedState merge_state() { return s_merge.state; }

const mgr::MergedInfo* merged_info() { return s_merge.info ? &*s_merge.info : nullptr; }

size_t merge_source_count() { return mgr::merge_sources(g.mods).size(); }

void open_merge_window()
{
    s_merge.open = true;
    s_merge.pick_reset = true;
    s_merge.reload = true;
    s_merge.error.clear();
    s_merge.search[0] = 0;
    refresh_merge();
}

void draw_merge_window()
{
    Window& w = s_merge;
    const bool busy = w.job.valid();
    if (busy && w.job.wait_for(std::chrono::seconds(0)) == std::future_status::ready) {
        finish_merge();
    } else if (!busy && ImGui::GetTime() >= w.next_check) {
        w.next_check = ImGui::GetTime() + 1.0;
        refresh_merge();
    }
    if (w.open) {
        w.open = false;
        ImGui::OpenPopup("merge_regulation");
    }
    const float u = ImGui::GetFontSize() / 17.0f;
    const ImVec2 screen = ImGui::GetMainViewport()->Size;
    ImGui::SetNextWindowPos(ImGui::GetMainViewport()->GetCenter(), ImGuiCond_Appearing, ImVec2(0.5f, 0.5f));
    ImGui::SetNextWindowSize(ImVec2(std::min(720 * u, screen.x - 24), std::min(520 * u, screen.y - 24)), ImGuiCond_Appearing);
    ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ui::dialog_padding());
    if (ImGui::BeginPopupModal("merge_regulation", nullptr, ImGuiWindowFlags_NoTitleBar | ImGuiWindowFlags_NoResize)) {
        ui::title(std::string(tx("Modları birleştir", "Combine mods")));
        ImGui::PushTextWrapPos(0);
        ui::text2(tx("Eşya, seviye, ganimet gibi oyun ayarlarını değiştiren modlar normalde birbirini ezer. Birlikte kullanmak istediklerini aç; "
                     "kapalı bıraktıkların devre dışı kalır. Aynı şeyi değiştirirlerse üstteki kazanır. Kayıtların önce yedeklenir.",
            "Mods that change game values such as items, levels or drops normally replace each other. Switch on the ones to use together; "
            "the ones left off are disabled. Where two change the same thing, the higher one wins. Your saves are backed up first."));
        ui::text2(tx("Oyun klasöründeki regulation.bin orijinal olmalı. Üzerine bir mod kopyaladıysan önce Steam'den oyun dosyalarını doğrula.",
            "The game's own regulation.bin must be the original. If a mod was copied over it, verify the game files in Steam first."));
        ImGui::PopTextWrapPos();
        draw_choices();
        draw_state();
        if (!w.error.empty()) {
            colored(ui::col::red, w.error);
        }
        // below the clashes: the gap, the spacer, another gap and the button row
        const float buttons = ImGui::GetFrameHeight() + 2 * ImGui::GetStyle().ItemSpacing.y + 2 * u;
        draw_clashes(std::max(0.0f, ImGui::GetContentRegionAvail().y - buttons));
        ImGui::Dummy(ImVec2(0, 2 * u));
        const bool running = w.job.valid();
        const char* label = running ? tx("Birleştiriliyor…", "Merging…")
            : w.state == mgr::MergedState::None ? tx("Birleştir", "Combine") : tx("Yeniden birleştir", "Combine again");
        if (ui::primary_button(label, !running && !g.running && w.picked.size() >= 2)) {
            start_merge();
        }
        ImGui::SameLine();
        if (ui::button(tx("Kapat", "Close"), !running) || (!running && ImGui::IsKeyPressed(ImGuiKey_Escape))) {
            ImGui::CloseCurrentPopup();
        }
        if (g.running) {
            ImGui::SameLine();
            ui::text2(tx("Oyun açıkken birleştirilemez.", "Cannot merge while the game is running."));
        }
        ImGui::EndPopup();
    }
    ImGui::PopStyleVar();
}
