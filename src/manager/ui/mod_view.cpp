// "Modlarım": the detail panel on the right and the draggable divider; the list on the left is mod_list.cpp.
#include "manager/lang.h"
#include "app_state.h"
#include "mod_dialogs.h"
#include "theme.h"

#include <algorithm>
#include <cmath>
#include <cwchar>
#include <imgui.h>
#include <imgui_internal.h> // ImGuiTable: whether a list scrolls
#include <shellapi.h>

// ---- Shared motion helpers (also used by external_view.cpp, saves_view.cpp, mod_scan.cpp) ----

// True when motion should play: the in-app switch and Windows "Show animations" both on. Evaluated once per frame.
bool anim_on()
{
    static int frame = -1;
    static bool on = true;
    if (frame != ImGui::GetFrameCount()) {
        frame = ImGui::GetFrameCount();
        if (!ui::animations) {
            on = false;
        } else {
            const ImGuiID probe = 0xA11A11A1; // ui::ease snaps to its target only when Windows animations are off
            ImGui::GetStateStorage()->SetFloat(probe, 0.0f);
            on = ui::ease(probe, 1.0f, 0.001f, true) < 0.5f;
        }
    }
    return on;
}

// Time-based ease-out cubic: 0 until t0 + delay, 1 at t0 + delay + dur. Always 1 when motion is off.
float anim_ease(double t0, float delay, float dur)
{
    if (!anim_on()) {
        return 1.0f;
    }
    const float p = std::clamp((float)(ImGui::GetTime() - t0 - delay) / dur, 0.0f, 1.0f);
    const float q = 1.0f - p;
    return 1.0f - q * q * q;
}

// Everything drawn between fx_begin and fx_end (vertices of dl) is faded to alpha and moved down by dy pixels.
int fx_begin(ImDrawList* dl)
{
    return dl->VtxBuffer.Size;
}

void fx_end(ImDrawList* dl, int first, float alpha, float dy)
{
    if (alpha >= 1.0f && dy == 0.0f) {
        return;
    }
    alpha = std::clamp(alpha, 0.0f, 1.0f);
    ImDrawVert* v = dl->VtxBuffer.Data;
    for (int i = first; i < dl->VtxBuffer.Size; ++i) {
        const ImU32 a = (ImU32)((float)(v[i].col >> IM_COL32_A_SHIFT) * alpha + 0.5f);
        v[i].col = (v[i].col & ~IM_COL32_A_MASK) | (a << IM_COL32_A_SHIFT);
        v[i].pos.y += dy;
    }
}

bool is_selected(const mgr::ModEntry& m)
{
    return m.name == g.selected && m.kind == g.selected_kind;
}

const char* kind_label(const mgr::ModEntry& m)
{
    return m.kind == mgr::ModKind::Dll ? tx("DLL mod") : tx("Mod");
}

bool section_begin(ImGuiID id, bool open); // mod_scan.cpp: a collapsible body
void section_end();

namespace {

bool s_coop = false; // the detail panel is drawn for the co-op page: its switches and conflicts
const std::vector<mgr::ModEntry>& shown_mods() { return s_coop ? g.coop_mods : g.mods; }
const mgr::Conflicts& shown_conflicts() { return s_coop ? g.coop_conflicts : g.conflicts; }
const std::map<std::string, size_t>& shown_counts() { return s_coop ? g.coop_conflict_count : g.conflict_count; }

const mgr::ModEntry* selected_mod()
{
    for (const auto& m : shown_mods()) {
        if (is_selected(m)) {
            return &m;
        }
    }
    return nullptr;
}

// The last session's CRASH line blames this DLL mod.
bool crashed(const mgr::ModEntry& m)
{
    return m.kind == mgr::ModKind::Dll && g.log.crash && g.log.crash->mod == m.name;
}

} // namespace

void last_pill(const mgr::ModEntry& m, bool centered)
{
    const auto pill = [centered](const char* text, ui::Tone tone, const char* hint) { // hint: what it means and what to do
        ui::pill(text, tone, centered);
        ui::item_tooltip(hint);
    };
    if (!m.enabled) {
        pill(tx("Kapalı", "Off"), ui::Tone::Grey, tx("Bu mod kapalı; oyun onu yüklemez. Kullanmak için anahtarını aç.", "This mod is off, so the game does not load it. Turn on its switch to use it."));
    } else if (crashed(m)) {
        pill(tx("Çökme şüphesi", "Crash suspect"), ui::Tone::Red, tx("Son oturumda oyun çöktü ve çökme bu modun içinde ya da onun yüzünden oldu. Modu kapatıp yeniden dene ya da yeni sürümüne bak.",
            "The game crashed last session, inside this mod or because of it. Turn the mod off and try again, or look for a newer version."));
    } else if (mods_held(s_coop) && m.last != mgr::LastSession::Failed) { // "Loaded" would read as "working now"
        pill(tx("EAC açık", "EAC on"), ui::Tone::Grey, tx("Anti-cheat (EAC) açıkken hiçbir mod yüklenmez. Modlarla oynamak için onu Modlarım sayfasının üstündeki Anti-cheat anahtarından kapat.",
            "No mod loads while anti-cheat (EAC) is on. To play with mods, turn it off with the Anti-cheat switch at the top of the My Mods page."));
    } else if (m.last == mgr::LastSession::Loaded) {
        pill(tx("Yüklendi", "Loaded"), ui::Tone::Green, tx("Oyun modlarla son açıldığında bu mod yüklendi.", "The game loaded this mod the last time it ran with mods."));
    } else if (m.last == mgr::LastSession::Failed) {
        ui::pill((tx("Hata ", "Error ") + m.last_detail).c_str(), ui::Tone::Red, centered);
        if (ImGui::IsItemHovered(ImGuiHoveredFlags_ForTooltip)) {
            const mgr::LoadHelp& help = g.load_help[{ m.kind, m.name }];
            ui::tooltip(((help.what.empty() ? std::string(tx("Oyun bu modu yükleyemedi.", "The game could not load this mod.")) : help.what) + " " + help.todo).c_str());
        }
    } else {
        pill(tx("Görülmedi", "Not seen"), ui::Tone::Orange, g.log.present ? tx("Oyun modlarla son açıldığında bu mod yüklenmedi. Modu ondan sonra kurduysan ya da açtıysan bu normal: oyunu bir kez aç ve yeniden bak. Hep böyle kalırsa Günlük sayfasına bak.",
                "This mod was not loaded the last time the game ran with mods. That is normal if you installed it or turned it on after that: start the game once and look again. If it stays like this, check the Log page.")
            : tx("Oyun bu loader ile henüz açılmadı. Bir kez aç ve yeniden bak.", "The game has not been started with this loader yet. Start it once and look again."));
    }
}

namespace {

// Shown while no mod is selected: the collection at a glance instead of an empty panel.
// Nothing picked: the same centred panel as the other tabs, with the collection's numbers as its rows.
void draw_overview()
{
    size_t on = 0, loaded = 0;
    for (const auto& m : shown_mods()) {
        on += m.enabled;
        loaded += m.enabled && m.last == mgr::LastSession::Loaded;
    }
    using ui::Tone;
    const size_t total = shown_mods().size(), clashes = shown_conflicts().size();
    draw_empty_state(s_coop ? tx("Co-op modları", "Co-op mods") : tx("Modlarım", "My Mods"), tx("Ayrıntı için soldaki listeden bir mod seç.", "Pick a mod from the list on the left for details."),
        { mods_held(s_coop) && total ? EmptyRow { held_text(), Tone::Grey } : EmptyRow { std::to_string(on) + " / " + std::to_string(total) + tx_n(total, " mod açık", " mod on", " mods on"), on ? Tone::Green : Tone::Grey },
            { tx("Son oturumda ", "Loaded last session: ") + std::to_string(loaded) + tx_n(loaded, " mod yüklendi", " mod", " mods"), loaded ? Tone::Green : on ? Tone::Orange : Tone::Grey },
            { clashes ? std::to_string(clashes) + tx_n(clashes, " dosya çakışıyor", " file conflict", " file conflicts") : std::string(tx("Çakışan dosya yok", "No conflicting files")), clashes ? Tone::Orange : Tone::Green } });
}

// "126" -> "126: Belirtilen modül bulunamadı." in the system language.
std::string win32_text(const std::string& code)
{
    wchar_t* buf = nullptr;
    const DWORD n = FormatMessageW(FORMAT_MESSAGE_ALLOCATE_BUFFER | FORMAT_MESSAGE_FROM_SYSTEM | FORMAT_MESSAGE_IGNORE_INSERTS,
        nullptr, (DWORD)strtoul(code.c_str(), nullptr, 10), 0, (LPWSTR)&buf, 0, nullptr);
    std::wstring text = n ? std::wstring(buf, n) : L"";
    LocalFree(buf);
    while (!text.empty() && iswspace(text.back())) {
        text.pop_back();
    }
    return text.empty() ? code : code + ": " + u8(text);
}

// The enabled file mod that gives the game this file now (first in priority order), or "" for the game's own.
std::string serving_mod(const fs::path& rel)
{
    for (const auto& m : shown_mods()) {
        std::error_code ec;
        if (m.kind == mgr::ModKind::Files && m.enabled && fs::is_regular_file(m.path / rel, ec)) {
            return m.name;
        }
    }
    return "";
}

// A file switch clicked this frame. Applied after the panel is drawn: the rescan replaces g.mods, which the panel reads.
struct FileAction {
    fs::path rel;
    bool enable;
};
std::optional<FileAction> g_file_action;
bool g_disable_crashed = false; // "Modu kapat" under a crash notice, applied like g_file_action

// Gold flash on the file row that was just switched (400 ms fade).
std::wstring g_flash_rel;
double g_flash_t0 = -10;

// Small switch + path; records the click. Locked while the game runs.
void file_row(const wchar_t* rel, bool on)
{
    ImGui::PushID(rel);
    if (!g_flash_rel.empty() && std::wcscmp(g_flash_rel.c_str(), rel) == 0) {
        const float a = 1.0f - anim_ease(g_flash_t0, 0.0f, 0.4f);
        if (a > 0.01f) {
            const ImVec2 p = ImGui::GetCursorScreenPos();
            ImGui::GetWindowDrawList()->AddRectFilled(ImVec2(p.x - 4, p.y - 2), ImVec2(p.x + ImGui::GetContentRegionAvail().x, p.y + ImGui::GetFrameHeight() * 0.82f + 2),
                ui::with_alpha(ui::col::accent, a * 0.24f));
        }
    }
    const float y = ImGui::GetCursorPosY();
    if (ui::toggle("file", on, !g.running)) {
        g_file_action = FileAction { rel, !on };
    }
    ImGui::SameLine();
    ImGui::SetCursorPosY(y + (ImGui::GetFrameHeight() * 0.82f - ImGui::GetTextLineHeight()) * 0.5f);
    ImGui::TextUnformatted(u8(rel).c_str());
    ImGui::PopID();
}

// The user's own note on a mod; saved when the box loses focus.
void draw_note_section(const mgr::ModEntry& m)
{
    static std::string note_key;
    static char buf[600] = "";
    const std::string key = (m.kind == mgr::ModKind::Dll ? "d:" : "f:") + m.name;
    if (note_key != key) { // another mod: its own text
        note_key = key;
        snprintf(buf, sizeof(buf), "%s", mgr::mod_note(g.library, m).c_str());
    }
    ImGui::PushID("note");
    ImGui::PushFont(ui::small_font());
    ui::text2(tx("Not", "Note"));
    ImGui::PopFont();
    const float h = ImGui::GetTextLineHeight() * 3.6f;
    ImGui::InputTextMultiline("##note", buf, sizeof(buf), ImVec2(-1, h));
    if (!buf[0] && !ImGui::IsItemActive()) { // the empty box says what it is for
        const ImVec2 p = ImGui::GetItemRectMin();
        ImGui::GetWindowDrawList()->AddText(ImGui::GetFont(), ImGui::GetFontSize(), ImVec2(p.x + ImGui::GetStyle().FramePadding.x, p.y + ImGui::GetStyle().FramePadding.y),
            ui::col::text2, tx("Kendi notun: bu mod ne işe yarıyor, neye dikkat etmeli…", "Your own note: what this mod does, what to watch out for…"), nullptr,
            ImGui::GetItemRectSize().x - ImGui::GetStyle().FramePadding.x * 2); // wraps in a narrow panel
    }
    if (ImGui::IsItemDeactivatedAfterEdit()) {
        mgr::set_mod_note(g.library, m, buf);
        save_library();
    }
    ImGui::Dummy(ImVec2(0, 2));
    ImGui::PopID();
}

// On a mod that shares files with another one which the app can combine, and on the combined mod: one line on what applies,
// and the merge window.
void draw_merge_offer(const mgr::ModEntry& m)
{
    const bool merged = mgr::is_merged_mod(m);
    bool clashing = false, own_way = false;
    for (const auto& [rel, holders] : shown_conflicts()) {
        if (m.enabled && mgr::can_combine(rel) && std::find(holders.begin(), holders.end(), m.name) != holders.end()) {
            clashing = true;
            own_way = own_way || rel == L"regulation.bin" || rel.starts_with(L"msg\\"); // values and texts
        }
    }
    const bool settled = (s_coop ? g.coop_combined : g.combined).count(m.name) != 0;
    const std::string made_for = merged || settled ? std::string() : mod_made_for(m.name);
    if (!made_for.empty()) {
        ImGui::PushFont(ui::small_font());
        ImGui::PushStyleColor(ImGuiCol_Text, ImGui::ColorConvertU32ToFloat4(ui::col::orange));
        ImGui::TextWrapped("%s", (tx("Oyun verisi ", "Made for game data ") + data_version_name(made_for) + tx(" için yapılmış, sende ", ", yours is ") + data_version_name(installed_data_version())
            + tx(" var. Oyun çökebilir ya da eşyalar yanlış olabilir.", ". The game may crash or items may be wrong.")).c_str());
        ImGui::PopStyleColor();
        ImGui::PopFont();
    }
    // A randomizer combines values and texts better itself, and draw_randomizer says how.
    if (!merged && ((!clashing && !settled) || (own_way && has_randomizer(m)))) {
        if (!made_for.empty() && !s_coop && ui::button(tx("Güncelle", "Bring up to date"))) {
            open_merge_window();
        }
        return;
    }
    const mgr::MergedState state = merge_state();
    const bool current = settled || state == mgr::MergedState::Current;
    ImGui::PushFont(ui::small_font());
    ImGui::PushStyleColor(ImGuiCol_Text, ImGui::ColorConvertU32ToFloat4(current ? ui::col::green : ui::col::orange));
    const bool alone = current && merged_info() && merged_info()->sources.size() == 1;
    ImGui::TextWrapped("%s", alone ? tx("Oyununun sürümüne taşındı.", "Brought up to date with your game.")
            : current ? tx("Modlar birleştirildi, birlikte çalışıyor.", "The mods are combined and work together.")
            : state == mgr::MergedState::Stale ? tx("Modlar değişti. Yeniden birleştir.", "The mods changed. Combine them again.")
            : tx("Başka bir modla aynı dosyaları değiştiriyor; birleştirilmeden yalnız üstteki çalışır.",
                  "Changes the same files as another mod; until they are combined, only the higher one works."));
    ImGui::PopStyleColor();
    ImGui::PopFont();
    // Which mods are inside is the first thing to know about the combined one: never behind "Ayrıntılar".
    if (const mgr::MergedInfo* info = merged ? merged_info() : nullptr) {
        std::string names;
        for (const auto& [name, changes] : info->sources) {
            const auto old = info->moved.find(name);
            names += (names.empty() ? "" : "\n") + std::string("•  ") + name + (old == info->moved.end() ? "" : tx("  ·  eski sürüm: ", "  ·  brought up from ") + data_version_name(old->second));
        }
        ui::field(tx("İçindeki modlar", "Mods inside"), names);
        if (!info->file_error.empty()) {
            ImGui::PushStyleColor(ImGuiCol_Text, ImGui::ColorConvertU32ToFloat4(ui::col::orange));
            ImGui::TextWrapped("%s", (tx("Bazı dosyalar birleştirilemedi: ", "Some files could not be combined: ") + info->file_error).c_str());
            ImGui::PopStyleColor();
        }
    }
    if (current && !merged) {
        return;
    }
    if (s_coop) {
        ui::text2(tx("Birleştirmek için Modlarım sayfasını kullan.", "To combine them, use the My Mods page."));
    } else if (ui::button(tx("Modları birleştir", "Combine mods"))) {
        open_merge_window();
    }
}

// Windows could not load the mod: what that means, what to do, and the page that has the missing piece.
void draw_load_error(const mgr::ModEntry& m)
{
    const mgr::LoadHelp& help = g.load_help[{ m.kind, m.name }];
    const std::string windows = win32_text(m.last_detail);
    ImGui::PushStyleColor(ImGuiCol_Text, ImGui::ColorConvertU32ToFloat4(ui::col::red));
    ui::field(tx("Son oturumdaki hata", "Error from the last session"), help.what.empty() ? windows : help.what);
    ImGui::PopStyleColor();
    ImGui::PushTextWrapPos(0);
    ImGui::TextUnformatted(help.todo.c_str());
    if (!help.what.empty()) { // Windows' own words, to search the web with
        ImGui::PushFont(ui::small_font());
        ui::text2(("Windows: " + windows).c_str());
        ImGui::PopFont();
    }
    ImGui::PopTextWrapPos();
    const float right = ImGui::GetCursorScreenPos().x + ImGui::GetContentRegionAvail().x;
    if (help.runtime && ui::button(tx("Microsoft'un sayfasını aç", "Open Microsoft's page"))) {
        ShellExecuteW(g.hwnd, L"open", L"https://learn.microsoft.com/cpp/windows/latest-supported-vc-redist", nullptr, nullptr, SW_SHOWNORMAL);
    }
    if (mod_has_page(m)) {
        const char* const label = tx("Modun sayfasını aç", "Open the mod's page");
        const ImGuiStyle& st = ImGui::GetStyle();
        if (help.runtime && ImGui::GetItemRectMax().x + st.ItemSpacing.x + ImGui::CalcTextSize(label).x + st.FramePadding.x * 2 <= right) {
            ImGui::SameLine();
        }
        if (ui::button(label)) {
            open_mod_page(m, false);
        }
    }
    ImGui::Dummy(ImVec2(0, 2));
}

void draw_detail_extra(const mgr::ModEntry& m);

void draw_detail_body(const mgr::ModEntry& m)
{
    ui::title(shown_name(m)); // first, as on the other pages; the model comes under it
    ui::pill(kind_label(m), ui::Tone::Info);
    ImGui::SameLine();
    ui::pill(m.enabled ? tx("Açık", "On") : tx("Kapalı", "Off"), m.enabled && !mods_held(s_coop) ? ui::Tone::Green : ui::Tone::Grey);
    if (m.enabled) { // last_pill would only repeat "Kapalı"
        ImGui::SameLine();
        last_pill(m);
    }
    if (const std::string v = mod_version(m); !v.empty()) {
        const float right = ImGui::GetCursorScreenPos().x + ImGui::GetContentRegionAvail().x;
        if (ImGui::GetItemRectMax().x + ImGui::GetStyle().ItemSpacing.x + ui::pill_width(v.c_str()) <= right) {
            ImGui::SameLine();
        }
        ui::pill(v.c_str(), ui::Tone::Grey);
    }
    ImGui::Separator();
    if (mod_has_update(m)) {
        ImGui::PushStyleColor(ImGuiCol_Text, ImGui::ColorConvertU32ToFloat4(ui::col::accent));
        ImGui::TextUnformatted(tx("Bu modun yeni bir sürümü var.", "There is a new version of this mod."));
        ImGui::PopStyleColor();
        if (ui::button(tx("İndirme sayfasını aç", "Open download page"))) {
            open_mod_page(m);
        }
        draw_changes(m, !m.enabled || (m.last != mgr::LastSession::Failed && !crashed(m))); // what to do about an error comes below and matters more
    }
    const bool page = !draw_preview(m); // a mod without a model shows the picture of its page
    const bool trouble = m.enabled && (m.last == mgr::LastSession::Failed || crashed(m)); // then what to do about it comes first
    if (page && !trouble) {
        draw_page_card(m);
    }
    if (m.kind == mgr::ModKind::Files) {
        draw_merge_offer(m); // up here: below the note it is out of sight
        draw_randomizer(m, s_coop);
    }

    if (m.enabled && m.last == mgr::LastSession::Failed) {
        draw_load_error(m);
    }
    if (m.enabled && crashed(m)) {
        ImGui::PushStyleColor(ImGuiCol_Text, ImGui::ColorConvertU32ToFloat4(ui::col::red));
        ui::field(tx("Son oturumda oyun çöktü", "The game crashed last session"), mgr::crash_code_text(g.log.crash->code) + "  ·  " + g.log.crash->module);
        ImGui::PushStyleColor(ImGuiCol_Text, ImGui::ColorConvertU32ToFloat4(ui::col::text2));
        ImGui::TextWrapped(tx("Çökme bu modun kodunda ya da onun çağrısı sırasında oldu. Modu kapatıp oyunu yeniden dene.", "The crash happened in this mod's code or during a call it made. Turn the mod off and try the game again."));
        ImGui::PopStyleColor(2);
        if (ui::button(tx("Modu kapat", "Turn mod off"), !g.running)) {
            g_disable_crashed = true; // applied after the card: the rescan replaces the entry m points to
        }
    }

    if (page && trouble) {
        draw_page_card(m);
    }
    const auto count = shown_counts().find(m.name);
    draw_mod_facts(m, count == shown_counts().end() ? 0 : count->second, (s_coop ? g.coop_combined : g.combined).count(m.name) != 0);

    // Everything else is for whoever asks: closed until opened, remembered per mod.
    ImGui::PushID(m.name.c_str());
    const bool open = ui::section_header("details", tx("Ayrıntılar", "Details"));
    if (section_begin(ImGui::GetItemID(), open)) {
        draw_detail_extra(m);
        section_end();
    }
    ImGui::PopID();
}

void draw_detail_extra(const mgr::ModEntry& m)
{
    if (ui::link_field(tx("Konum", "Location"), u8(m.path.native()))) {
        reveal_path(m.path);
    }
    draw_mod_files(m);
    draw_config_buttons(m);
    ImGui::Dummy(ImVec2(0, 2));
    draw_update_section(m);
    draw_note_section(m);
    if (m.kind == mgr::ModKind::Files) {
        if (auto lines = g.part_lines.find(m.name); lines != g.part_lines.end()) {
            std::string all;
            for (const auto& l : lines->second) {
                all += (all.empty() ? "" : "\n") + l;
            }
            ui::field(tx("Değiştirdiği ekipman", "Equipment it changes"), all);
        }
        if (!m.savefile.empty()) {
            ui::field(tx("Ayrı kayıt dosyası", "Separate save file"), m.savefile + tx("\nBu mod açıkken oyun kendi kaydını kullanır, normal kayıtların "
                "değişmez. İlk açılışta yeni karakterle başla.", "\nWhile this mod is on the game uses its own save; your normal saves do not change. Start with a new character the first time."));
        }
    }
    if (m.kind != mgr::ModKind::Files) {
        return;
    }
    auto count = shown_counts().find(m.name);
    if (m.enabled && count != shown_counts().end()) {
        ImGui::PushFont(ui::small_font());
        ui::text2((tx("Çakışan dosyalar (", "Conflicting files (") + std::to_string(count->second) + ")").c_str());
        ImGui::PushTextWrapPos(0);
        ui::text2(tx("Bu dosyaları birden fazla mod değiştiriyor; oyunda \"kazanır\" yazan modunki görünür. Başka bir modun "
                  "kazanması için onu listede sürükleyip bunun üstüne bırak. Bir dosyayı burada kapatırsan diğer modunki kullanılır.", "More than one mod changes these files; the game shows the one marked \"wins\". For another mod to win, drag it above this one in the list. If you turn a file off here, the other mod's file is used."));
        if (s_coop) {
            ui::text2(tx("Sıra değiştirmek için Modlarım sayfasını kullan.", "To change the order, use the My Mods page."));
        }
        ImGui::PopTextWrapPos();
        ImGui::PopFont();
        for (const auto& [rel, holders] : shown_conflicts()) {
            if (std::find(holders.begin(), holders.end(), m.name) == holders.end()) {
                continue;
            }
            const bool wins = holders[0] == m.name;
            file_row(rel.c_str(), true);
            ImGui::SameLine();
            ImGui::PushStyleColor(ImGuiCol_Text, ImGui::ColorConvertU32ToFloat4(wins ? ui::col::green : ui::col::orange));
            ImGui::TextUnformatted(wins ? tx("kazanır", "wins") : (tx("ezilir  ·  ", "overridden  ·  ") + holders[0]).c_str());
            ImGui::PopStyleColor();
        }
    }
    auto off = g.disabled_files.find(m.name);
    if (off == g.disabled_files.end()) {
        return;
    }
    ImGui::Spacing();
    ImGui::PushFont(ui::small_font());
    ui::text2((tx("Kapatılan dosyalar (", "Turned-off files (") + std::to_string(off->second.size()) + tx(")  ·  anahtarla geri aç", ")  ·  turn back on with the switch")).c_str());
    ImGui::PopFont();
    for (const auto& rel : off->second) {
        file_row(rel.c_str(), false);
        ImGui::SameLine();
        const std::string now = serving_mod(rel);
        ui::text2(now.empty() ? tx("→ oyunun kendi dosyası kullanılıyor", "→ the game's own file is used") : ("→ " + now + tx(" kullanılıyor", " is used")).c_str());
    }
}

void draw_detail(float height)
{
    ui::begin_card("detail", ImVec2(0, height));
    const mgr::ModEntry* sel = selected_mod();
    static std::string prev_name; // a new selection: the content fades in and slides up 8px over 200 ms
    static int prev_kind = -1;
    static double fade_t0 = -10;
    const bool picked = sel && (sel->name != prev_name || (int)sel->kind != prev_kind);
    if (picked) {
        prev_name = sel->name;
        prev_kind = (int)sel->kind;
        fade_t0 = ImGui::GetTime();
    } else if (!sel && prev_kind != -1) {
        prev_name.clear();
        prev_kind = -1;
    }
    if (!sel) {
        release_preview();
        draw_overview();
        ui::end_card();
        return;
    }
    const float actions_h = ImGui::GetFrameHeightWithSpacing() + (g.running ? ImGui::GetTextLineHeightWithSpacing() : 0.0f);
    begin_detail_body("detail_body", actions_h);
    if (picked) {
        ImGui::SetScrollY(0); // not where the last mod was left
    }
    ImDrawList* dl = ImGui::GetWindowDrawList();
    const int fx = fx_begin(dl);
    draw_detail_body(*sel);
    const float e = anim_ease(fade_t0, 0.0f, 0.2f);
    fx_end(dl, fx, e, (1.0f - e) * 8.0f * (ImGui::GetFontSize() / 17.0f));
    ImGui::EndChild();

    if (g.running) {
        ImGui::PushStyleColor(ImGuiCol_Text, ImGui::ColorConvertU32ToFloat4(ui::col::orange));
        ImGui::TextUnformatted(tx("Oyun açıkken değişiklik yapılamaz.", "Changes are not possible while the game is running."));
        ImGui::PopStyleColor();
    }
    if (ui::danger_button(tx("Kaldır", "Remove"), !g.running)) {
        ask_delete_mod(*sel);
    }
    if (!s_coop) {
        draw_previous_button(*sel);
    }
    ui::end_card();
    if (g_disable_crashed) {
        g_disable_crashed = false;
        const auto set = s_coop ? mgr::set_coop_enabled : mgr::set_enabled;
        after_change(set(*g.game_dir, *sel, false), tx("Açma/kapatma", "Switching on/off"));
    } else if (g_file_action) {
        const std::string error = mgr::set_file_enabled(*sel, g_file_action->rel, g_file_action->enable);
        const fs::path flashed = g_file_action->rel;
        g_file_action.reset();
        rescan_mods(); // sel is gone after this
        g.message = error;
        if (error.empty()) {
            g_flash_rel = flashed.native();
            g_flash_t0 = ImGui::GetTime();
        }
    }
}

// The gap between list and detail: drag it to resize. The width is remembered in manager.ini.
void divider(float width, float height, float detail_w, float lo, float hi)
{
    const float u = ImGui::GetFontSize() / 17.0f;
    static float grab; // detail width + mouse x when the drag began
    const float mouse = ImGui::GetIO().MousePos.x;
    ImGui::InvisibleButton("##divider", ImVec2(width, height));
    if (ImGui::IsItemActivated()) {
        grab = detail_w + mouse;
    }
    if (ImGui::IsItemActive() && ImGui::IsMouseDragging(ImGuiMouseButton_Left, 0)) {
        g.detail_width = std::clamp(grab - mouse, lo, hi) / u;
    }
    if (ImGui::IsItemDeactivated()) {
        save_settings();
    }
    if (ImGui::IsItemHovered() || ImGui::IsItemActive()) {
        ImGui::SetMouseCursor(ImGuiMouseCursor_ResizeEW);
        const ImVec2 r0 = ImGui::GetItemRectMin(), r1 = ImGui::GetItemRectMax();
        const float x = (r0.x + r1.x) * 0.5f;
        ImGui::GetWindowDrawList()->AddLine(ImVec2(x, r0.y + 14 * u), ImVec2(x, r1.y - 14 * u), ui::col::accent, 2 * u);
    }
}

} // namespace

// A list's scrollbar goes into the card's right padding, so the rows keep the same margin on both sides. Known one
// frame late: begin with this width, then note_scroll() inside the table.
float list_width(const char* id)
{
    const bool scrolls = ImGui::GetStateStorage()->GetBool(ImGui::GetID(id));
    return ImGui::GetContentRegionAvail().x + (scrolls ? ImGui::GetStyle().ScrollbarSize : 0.0f);
}

void begin_detail_body(const char* id, float actions_h)
{
    ImGuiStorage* const storage = ImGui::GetStateStorage();
    const ImGuiID key = ImGui::GetID(id);
    ImGui::BeginChild(id, ImVec2(list_width(id), ImGui::GetContentRegionAvail().y - actions_h));
    storage->SetBool(key, ImGui::GetScrollMaxY() > 0);
}

void note_scroll(ImGuiStorage* storage, ImGuiID key)
{
    storage->SetBool(key, ImGui::GetCurrentTable()->InnerWindow->ScrollbarY);
}

void draw_split(float height, void (*list)(float width, float height), void (*detail)(float height))
{
    const float u = ImGui::GetFontSize() / 17.0f;
    const float gap = 12 * u;
    const float avail = ImGui::GetContentRegionAvail().x;
    // 360 to 760 px, but never so wide that the list's columns are crushed.
    const float lo = 360 * u, hi = std::max(lo, std::min(760 * u, avail - gap - 640 * u));
    const float detail_w = std::clamp(g.detail_width > 0 ? g.detail_width * u : avail * 0.36f, lo, hi);
    list(avail - detail_w - gap, height);
    ImGui::SameLine(0, 0);
    divider(gap, height, detail_w, lo, hi);
    ImGui::SameLine(0, 0);
    detail(height);
}

void draw_mods(float height)
{
    apply_mod_dialog();
    draw_split(height, [](float w, float h) { draw_mod_list(w, h); }, draw_detail);
    draw_mod_dialogs();
}

void draw_coop_mods(float height)
{
    apply_mod_dialog();
    s_coop = true;
    draw_split(height, [](float w, float h) { draw_mod_list(w, h, true); }, draw_detail);
    s_coop = false;
    draw_mod_dialogs();
}
