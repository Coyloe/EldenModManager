// The "Combine mods" window: every mod that changes game values, texts or files the app can combine (merged_mod.h), a
// switch for each, one button (saves backed up first), and the clashes for whoever opens them.
#include "manager/lang.h"
#include "app_state.h"
#include "theme.h"
#include "unroll.h"
#include "manager/core/merged_mod.h"
#include "manager/core/nexus.h"
#include "manager/core/originals.h"
#include "manager/core/pack_merge.h"
#include "manager/core/text_merge.h"

#include <algorithm>
#include <chrono>
#include <cmath>
#include <future>
#include <imgui.h>
#include <shellapi.h>

namespace {

struct Done {
    std::string backup_error;
    MergeResult result;
};

// What the disk says. Finding it out goes through many folders: at once after something was done here, else once a second on
// another thread.
struct Look {
    std::vector<mgr::ModEntry> mods; // every candidate, winner first
    mgr::MergedState state = mgr::MergedState::None;
    // Mods made for another version of the game.
    std::string game_data;                          // the version of the game's own data
    std::map<std::string, std::string> made_for;    // mod -> its version, when that is another
    std::map<std::string, std::string> old_folders; // mod -> its other files that a game version can break: "event, map"
    std::set<std::string> no_original;              // of those versions, the ones whose original is not here
    std::optional<mgr::GameData> own;               // is the game's own regulation.bin untouched? Looked at for the window only
    std::optional<mgr::Conflicts> shared;           // files that several of mods bring, as if all were on. For the window only
};

// A height that glides to its next value at the speed the lists unroll.
struct Glide {
    float from = 0, to = 0, t = 1; // t: 0 .. 1, linear with the clock
    float now() const { return to > from ? from + (to - from) * ui::unroll_ease(t, true) : to + (from - to) * ui::unroll_ease(1 - t, false); }
    float step(float target, bool at_once)
    {
        if (std::abs(target - to) > 0.5f) {
            from = now();
            to = target;
            t = 0;
        }
        t = at_once ? 1.0f : std::min(1.0f, t + ImGui::GetIO().DeltaTime / (to > from ? ui::k_unroll_open : ui::k_unroll_close));
        return now();
    }
};

struct Window : Look {
    bool open = false;          // show it this frame
    std::future<Done> job;      // a merge in progress
    std::string error;
    char search[128] {};
    std::set<std::string> picked;    // the switches
    bool pick_reset = true;          // take the switches from what is on now
    std::optional<mgr::MergedInfo> info;
    double next_check = 0;
    std::future<std::optional<Look>> looking;
    unsigned looks = 0, looking_for = 0; // a look begun before the last one here, or before the last scan, is about the past
    unsigned looking_at = 0, shared_at = 0; // shared_at: the scan that shared is from
    bool reload = true;         // info and the shown rows are out of date
    std::string filtered_for;   // the search the rows below were picked with
    std::vector<size_t> rows;   // clashes that match it
    std::string apart;          // files the picked mods share that cannot be combined, as a sentence
    float needed = 0, table = 0; // heights in the last frame: of the window with all that is in it, and of the clash table in it
    Glide height;
    int settling = 0;           // frames after opening in which the height does not glide
    std::future<mgr::OriginalsAdded> adding;        // the archive of originals being read
    std::future<mgr::LaunchMerge> launch;           // the combined mods being made ready for a start
} s_merge;

template <class T> bool ready(const std::future<T>& f) { return f.valid() && f.wait_for(std::chrono::seconds(0)) == std::future_status::ready; }

// The files beside regulation.bin that belong to one version of the game; models, textures and sounds hardly do.
std::string version_folders(const fs::path& mod)
{
    std::string out;
    for (const wchar_t* name : { L"action", L"event", L"map", L"menu", L"param", L"script" }) {
        std::error_code ec;
        if (fs::is_directory(mod / name, ec)) {
            out += (out.empty() ? "" : ", ") + u8(name);
        }
    }
    return out;
}

// Safe on any thread. own: look at the game's regulation.bin too, and keep it when it is the original. share: fill shared.
Look look(const fs::path& game, const std::vector<mgr::ModEntry>& all, const fs::path& originals, bool own, bool share)
{
    Look out;
    const fs::path tables = game / L"regulation.bin";
    out.mods = mgr::merge_candidates(all);
    out.state = mgr::merged_state(game, all);
    out.game_data = mgr::data_version(tables);
    for (const mgr::ModEntry& m : out.mods) {
        const std::string v = mgr::data_version(m.path / L"regulation.bin");
        if (v.empty() || out.game_data.empty() || v == out.game_data) {
            continue;
        }
        out.made_for[m.name] = v;
        if (std::string folders = version_folders(m.path); !folders.empty()) {
            out.old_folders[m.name] = std::move(folders);
        }
        if (mgr::find_original(originals, v).empty()) {
            out.no_original.insert(v);
        }
    }
    if (share) {
        std::vector<mgr::ModEntry> on = out.mods;
        for (mgr::ModEntry& m : on) {
            m.enabled = true;
        }
        out.shared = mgr::find_conflicts(on);
    }
    if (own) {
        out.own = mgr::keep_original(originals, tables);
    }
    return out;
}

// The picked mods made for another version; missing: only those that cannot be brought up to date yet.
std::vector<std::string> picked_old(bool missing)
{
    std::vector<std::string> out;
    for (const auto& [name, version] : s_merge.made_for) {
        if (s_merge.picked.count(name) && (!missing || s_merge.no_original.count(version))) {
            out.push_back(name);
        }
    }
    return out;
}

// Files that two picked mods both bring and the app cannot combine: there only the higher mod's is used, which nobody
// would see otherwise.
std::string shared_apart()
{
    std::set<std::string> names; // the same file of two folders is named once
    bool moves = false;
    for (const auto& [rel, holders] : s_merge.shared ? *s_merge.shared : g.conflicts) {
        if (mgr::can_combine(rel) || std::count_if(holders.begin(), holders.end(), [](const std::string& m) { return s_merge.picked.count(m) != 0; }) < 2) {
            continue;
        }
        names.insert(u8(fs::path(rel).filename().native()));
        moves = moves || rel.ends_with(L".hks") || rel.ends_with(L".behbnd.dcx");
    }
    if (names.empty()) {
        return {};
    }
    constexpr size_t k_named = 3;
    std::string list;
    size_t i = 0;
    for (const std::string& name : names) {
        if (i++ < k_named) {
            list += (list.empty() ? "" : ", ") + name;
        }
    }
    if (names.size() > k_named) {
        list += tx(" ve ", " and ") + std::to_string(names.size() - k_named) + tx(" dosya daha", " more");
    }
    return tx("Birleştirilemeyen ortak dosyalar: ", "Shared files that cannot be combined: ") + list
        + (moves ? tx(". Bunlarda üstteki modunki kullanılır; alttakinin bazı hareketleri eksik kalabilir.", ". The higher mod's are used; some moves of the lower one may be missing.")
                 : tx(". Bunlarda üstteki modunki kullanılır.", ". The higher mod's are used."));
}

void take(Look found)
{
    Window& w = s_merge;
    const mgr::MergedState before = w.state;
    if (!found.own) {
        found.own = w.own;
    }
    if (found.shared) {
        w.shared_at = g.scans;
    } else {
        found.shared = std::move(w.shared);
    }
    static_cast<Look&>(w) = std::move(found);
    if (w.pick_reset) {
        w.pick_reset = false;
        w.picked.clear();
        for (const mgr::ModEntry& m : w.mods) {
            if (m.enabled) {
                w.picked.insert(m.name);
            }
        }
    }
    if (w.state != before) {
        update_conflicts();
    }
    w.apart = shared_apart();
    if (w.state == mgr::MergedState::Stale && before != mgr::MergedState::Stale && !ImGui::IsPopupOpen("merge_regulation")) {
        g.message += (g.message.empty() || g.message.back() == ' ' ? "" : " ") + std::string(tx("Birleştirilen modlar değişti. \"Modları birleştir\" penceresinden yeniden birleştir.",
            "The combined mods changed. Combine them again in \"Combine mods\".")); // after what is still on screen: "X installed."
    }
    if (w.reload) {
        w.reload = false;
        w.info = mgr::read_merged_info(*g.game_dir);
        w.filtered_for = "\n"; // never a search: filter again
    }
}

void refresh_merge()
{
    Window& w = s_merge;
    ++w.looks;
    if (!g.game_dir) {
        w.mods.clear();
        w.state = mgr::MergedState::None;
        return;
    }
    take(look(*g.game_dir, g.mods, g.originals_dir, false, false));
}

// Each frame: once a second a look on another thread, taken in when it is done.
void look_again()
{
    Window& w = s_merge;
    if (ready(w.looking)) {
        auto found = w.looking.get();
        if (w.looking_for != w.looks || w.looking_at != g.scans) {
            w.next_check = 0; // the mods changed meanwhile
        } else if (found) {
            take(std::move(*found));
        }
    }
    if (w.looking.valid() || w.job.valid() || w.launch.valid() || ImGui::GetTime() < w.next_check) {
        return;
    }
    w.next_check = ImGui::GetTime() + 1.0;
    if (!g.game_dir) {
        refresh_merge();
        return;
    }
    w.looking_for = w.looks;
    w.looking_at = g.scans;
    w.looking = std::async(std::launch::async, [game = *g.game_dir, mods = g.mods, originals = g.originals_dir, own = ImGui::IsPopupOpen("merge_regulation"), known = w.shared_at == g.scans]() -> std::optional<Look> {
        try {
            return look(game, mods, originals, own, own && !known);
        } catch (const std::exception&) { // a folder went away under it: the next one will do
            return std::nullopt;
        }
    });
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
    w.job = std::async(std::launch::async, [game = *g.game_dir, sources, originals = g.originals_dir, saves = g.save_root, backups = g.backups_root] {
        Done done;
        try { // an exception here would end the whole app when the result is read
            for (const save::SaveFile& s : save::find_saves(saves)) {
                done.backup_error = save::backup_save(backups, s, tx("birleştirme öncesi", "before merge"), false);
                if (!done.backup_error.empty()) {
                    return done;
                }
            }
            done.result = mgr::build_merged_mod(game, sources, originals);
        } catch (const std::exception& e) {
            done.result.error = tx("Birleştirme yapılamadı: ", "Combining failed: ") + std::string(e.what());
        }
        return done;
    });
}

void finish_merge()
{
    Window& w = s_merge;
    const Done done = w.job.get();
    if (!done.backup_error.empty()) {
        w.error = tx("Kayıtlar yedeklenemediği için birleştirme yapılmadı: ", "Nothing was combined because the saves could not be backed up: ") + done.backup_error;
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
            w.apart = shared_apart();
        }
        ImGui::SameLine();
        ImGui::SetCursorPosY(line_y);
        ImGui::AlignTextToFramePadding();
        const float arrows = 2 * ImGui::GetFrameHeight() + ImGui::GetStyle().ItemSpacing.x;
        const auto old = w.made_for.find(m.name);
        const std::string version = old == w.made_for.end() ? std::string() : data_version_name(old->second);
        const float tag = version.empty() ? 0.0f : ui::pill_width(version.c_str()) + ImGui::GetStyle().ItemSpacing.x;
        ui::text_clipped(m.name, ImGui::GetContentRegionAvail().x - arrows - tag - ImGui::GetStyle().ItemSpacing.x);
        if (tag) {
            ImGui::SameLine(ImGui::GetContentRegionMax().x - arrows - tag);
            ImGui::SetCursorPosY(line_y);
            ui::pill(version.c_str(), ui::Tone::Orange);
            ui::item_tooltip((tx("Oyun verisi ", "Made for game data ") + version + tx(" için yapılmış; sende ", "; yours is ") + data_version_name(w.game_data) + tx(" var.", ".")).c_str());
        }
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

// Mods made for another version of the game: what happens to them, or what is missing for it.
void draw_old_mods()
{
    Window& w = s_merge;
    const auto old = picked_old(false), missing = picked_old(true);
    if (old.empty()) {
        return;
    }
    const std::string yours = data_version_name(w.game_data);
    if (missing.empty()) {
        if (w.state != mgr::MergedState::Current) {
            ImGui::PushTextWrapPos(0);
            ui::text2(old.size() == 1 ? (tx("\"", "\"") + old[0] + tx("\" oyun verisi ", "\" was made for game data ") + data_version_name(w.made_for[old[0]])
                                              + tx(" için yapılmış; değişiklikleri sendeki ", "; its changes are carried over to your ") + yours + tx(" sürümüne taşınır.", ".")).c_str()
                                      : (std::to_string(old.size()) + tx(" mod oyun verisinin başka sürümleri için yapılmış; değişiklikleri sendeki ", " mods were made for other versions of the game data; their changes are carried over to your ")
                                              + yours + tx(" sürümüne taşınır.", ".")).c_str());
            ImGui::PopTextWrapPos();
        }
        for (const std::string& name : old) {
            if (const auto it = w.old_folders.find(name); it != w.old_folders.end()) {
                colored(ui::col::orange, quote_open() + name + tx("\" yalnız oyun ayarlarıyla taşınır; öteki eski dosyaları (", "\": only its game values are carried over; its other old files (") + it->second
                    + tx(") olduğu gibi kalır ve yeni sürümde sorun çıkarabilir.", ") stay as they are and may cause problems in the new version."));
            }
        }
        return;
    }
    std::set<std::string> versions;
    for (const std::string& name : missing) {
        versions.insert(data_version_name(w.made_for[name]));
    }
    std::string list;
    for (const std::string& v : versions) {
        list += (list.empty() ? "" : ", ") + v;
    }
    colored(ui::col::orange, (missing.size() == 1 ? quote_open() + missing[0] + tx("\" oyun verisi ", "\" was made for game data ") + list + tx(" için yapılmış, sende ", ", yours is ") + yours + tx(" var.", ".")
                                                  : std::to_string(missing.size()) + tx(" mod oyun verisinin başka sürümleri için yapılmış (", " mods were made for other versions of the game data (") + list + tx("), sende ", "), yours is ") + yours + tx(" var.", "."))
            + tx(" Neyi değiştirdiğini görmek için o sürümün orijinal dosyası gerekiyor.", " To see what it changes, the original file of that version is needed."));
    ImGui::PushTextWrapPos(0);
    ui::text2(tx("Hepsi Nexus'taki \"ER Regulation Archive\" dosyasında (yaklaşık 64 MB). Bir kez indir; sonraki oyun güncellemeleri için gerekmez.",
        "All of them are in one download on Nexus, \"ER Regulation Archive\" (about 64 MB). Get it once; later game updates do not need it."));
    ImGui::PopTextWrapPos();
    const bool reading = w.adding.valid();
    if (ui::button(tx("İndirme sayfasını aç", "Open the download page"), !reading)) {
        ShellExecuteW(g.hwnd, L"open", mgr::nexus_page(mgr::k_originals_mod, true).c_str(), nullptr, nullptr, SW_SHOWNORMAL);
    }
    ImGui::SameLine();
    if (ui::button(reading ? tx("Okunuyor…", "Reading…") : tx("İndirdiğim dosyayı seç…", "Choose the downloaded file…"), !reading)) {
        if (const auto picked = pick_paths(false, tx(L"ER Regulation Archive dosyasını seç", L"Choose the ER Regulation Archive file")); !picked.empty()) {
            w.error.clear();
            w.adding = std::async(std::launch::async, [store = g.originals_dir, file = picked[0]] {
                try {
                    return mgr::add_originals(store, file);
                } catch (const std::exception& e) {
                    return mgr::OriginalsAdded { 0, 0, e.what() };
                }
            });
        }
    }
}

// The switches are not what is on now, and the last result is about what is on.
bool choice_changed()
{
    return std::any_of(s_merge.mods.begin(), s_merge.mods.end(), [](const mgr::ModEntry& m) { return m.enabled != (s_merge.picked.count(m.name) != 0); });
}

void draw_state()
{
    const Window& w = s_merge;
    const auto old = picked_old(false);
    const bool few = w.mods.size() < 2 && w.made_for.empty();
    switch (w.job.valid() ? mgr::MergedState::None : w.state) {
    case mgr::MergedState::Current:
        if (choice_changed()) {
            if (w.picked.size() < 2 && old.empty()) {
                colored(ui::col::text2, tx("En az iki mod aç. Birlikte kullanmak istemiyorsan listeden \"Birleştirilmiş modlar\"ı kapat.",
                    "Switch on at least two mods. To use none together, turn \"Combined mods\" off in the list."));
            } else {
                colored(ui::col::orange, tx("Seçimin değişti. Geçerli olması için yeniden birleştir.", "Your choice changed. Combine again to use it."));
            }
            break;
        }
        colored(ui::col::green, w.info && w.info->sources.size() == 1 ? tx("Güncel: mod, oyununun sürümüne taşındı.", "Up to date: the mod was carried over to your game's version.")
                                                                      : tx("Güncel: seçilen modlar birlikte çalışıyor.", "Up to date: the chosen mods work together."));
        if (w.info && w.info->lost) {
            colored(ui::col::orange, std::to_string(w.info->lost) + tx_n(w.info->lost, " değişiklik taşınamadı: oyunda artık karşılığı yok. Ayrıntılarda \"taşınamadı\" yazıyor.",
                " change could not be carried over: the game no longer has what it changes. It is marked \"not carried over\" in the details.",
                " changes could not be carried over: the game no longer has what they change. They are marked \"not carried over\" in the details."));
        }
        if (w.info && !w.info->file_error.empty()) {
            colored(ui::col::orange, tx("Bazı dosyalar birleştirilemedi, orada üstteki modunki kullanılır. ", "Some files could not be combined; there the higher mod's are used. ") + w.info->file_error);
        }
        break;
    case mgr::MergedState::Stale:
        colored(ui::col::orange, few
                ? tx("Birleştirecek iki mod kalmadı: listeden \"Birleştirilmiş modlar\"ı kapat.", "Fewer than two mods are left: turn \"Combined mods\" off in the list.")
                : tx("Modlar, sıraları ya da oyun değişti. Yeniden birleştir.", "The mods, their order or the game changed. Combine again."));
        break;
    case mgr::MergedState::Off:
    case mgr::MergedState::None:
        if (w.job.valid()) {
            colored(ui::col::text2, tx("Birleştiriliyor, birkaç saniye sürebilir.", "Combining, this can take a few seconds."));
        } else if (few) {
            colored(ui::col::text2, tx("Birleştirmek için oyun ayarlarını, yazıları ya da aynı hareketleri, menü simgelerini, efektleri değiştiren en az iki mod gerekir.",
                "Combining needs at least two mods that change game values, texts, or the same moves, menu icons or effects."));
        } else if (w.picked.size() < 2 && old.empty()) {
            colored(ui::col::text2, tx("En az iki mod aç.", "Switch on at least two mods."));
        }
        break;
    }
    if (!w.apart.empty()) {
        colored(ui::col::orange, w.apart);
    }
}

// A whole file inside a container has no row.
std::string row_text(const MergeClash& c) { return c.row == k_no_row ? "–" : std::to_string(c.row); }

// most: the tallest the window can be. On a low screen the table gives way, down to three rows.
void draw_clashes(float most)
{
    Window& w = s_merge;
    const float rest = w.needed - w.table;
    w.table = 0;
    if (!w.info || w.state == mgr::MergedState::None) {
        return;
    }
    const size_t total = w.info->clash_count - w.info->lost, listed = w.info->clashes.size();
    const std::string head = tx("Ayrıntılar (", "Details (") + std::to_string(total) + tx_n((size_t)total, " çakışma", " clash", " clashes")
        + (w.info->lost ? ", " + std::to_string(w.info->lost) + tx(" taşınamadı", " not carried over") : std::string()) + ")";
    if (!listed || !ui::section_header("clashes", head.c_str())) {
        return;
    }
    if (w.info->pack_files && total) {
        ImGui::PushTextWrapPos(0);
        ui::text2(tx("Eski bir mod, oyunun dosyalarının eski kopyalarını da getirir. Bir şey eksik kalırsa onu yeni modun altına al ve yeniden birleştir.",
            "An older mod also brings old copies of the game's own files. If something is missing, move it below the newer mod and combine again."));
        ImGui::PopTextWrapPos();
    }
    ImGui::SetNextItemWidth(-1);
    ImGui::InputTextWithHint("##clash_search", tx("Tablo, satır, değer ya da mod ara…", "Search table, row, value or mod…"), w.search, sizeof(w.search));
    if (w.filtered_for != w.search) {
        w.filtered_for = w.search;
        const std::wstring query = fold(w.search);
        w.rows.clear();
        for (size_t i = 0; i < listed; ++i) {
            const MergeClash& c = w.info->clashes[i];
            if (query.empty() || fold(c.table + " " + row_text(c) + " " + c.field + " " + c.winner + " " + c.loser).find(query) != std::wstring::npos) {
                w.rows.push_back(i);
            }
        }
    }
    const float line = ImGui::GetTextLineHeight() + 2 * ImGui::GetStyle().CellPadding.y;
    w.table = std::max(4.0f, std::min(1.0f + std::min(listed, (size_t)6), std::floor((most - rest) / line))) * line; // whole rows, with the head
    const ImGuiTableFlags flags = ImGuiTableFlags_ScrollY | ImGuiTableFlags_BordersInnerH | ImGuiTableFlags_PadOuterX;
    if (!ImGui::BeginTable("clashes", 4, flags, ImVec2(0, w.table))) {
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
            ImGui::TextUnformatted(row_text(c).c_str());
            ImGui::TableNextColumn();
            ui::text_clipped(c.field.empty() ? std::string(tx("(tüm satır)", "(whole row)")) : c.field == k_text_field ? std::string(tx("yazı", "text")) : c.field, ImGui::GetContentRegionAvail().x);
            ImGui::TableNextColumn();
            if (c.winner.empty()) { // a change the game no longer has a place for
                ui::text2_clipped(tx("taşınamadı: ", "not carried over: ") + c.loser, ImGui::GetContentRegionAvail().x);
                continue;
            }
            ui::text_clipped(c.winner, ImGui::GetContentRegionAvail().x);
            if (ImGui::IsItemHovered()) {
                ui::tooltip(c.loser.empty() ? (c.winner + tx("  ·  oyunun aynı numaralı yeni satırının yerine geçti", "  ·  replaces the game's own new row of that number")).c_str()
                                            : (c.winner + tx("  ·  ezilen: ", "  ·  over: ") + c.loser).c_str());
            }
        }
    }
    ImGui::EndTable();
}

} // namespace

void merge_launch_begin()
{
    s_merge.launch = std::async(std::launch::async, [game = *g.game_dir, originals = g.originals_dir] {
        try {
            mgr::keep_original(originals, game / L"regulation.bin"); // the game may have been updated since the start
            return mgr::prepare_merged_for_launch(game, originals);
        } catch (const std::exception& e) {
            return mgr::LaunchMerge { mgr::LaunchMerge::Failed, e.what() };
        }
    });
}

bool merge_launch_ready(std::string& said)
{
    Window& w = s_merge;
    if (!ready(w.launch)) {
        return false;
    }
    const mgr::LaunchMerge done = w.launch.get();
    rescan_mods();
    w.reload = true;
    w.pick_reset = true;
    refresh_merge();
    const std::string why = done.why.empty() ? std::string() : " " + done.why;
    switch (done.what) {
    case mgr::LaunchMerge::Rebuilt:
        said = tx("Birleştirilmiş modlar yeniden hazırlandı.", "The combined mods were rebuilt.");
        break;
    case mgr::LaunchMerge::SwitchedOff:
        said = tx("Birleştirilmiş modlar güncel değildi, kapatıldı.", "The combined mods were out of date and were switched off.") + why;
        break;
    case mgr::LaunchMerge::Failed:
        said = tx("Birleştirilmiş modlar güncellenemedi; listeden kapat.", "The combined mods could not be updated; turn them off in the list.") + why;
        break;
    case mgr::LaunchMerge::Nothing:
        said.clear();
        break;
    }
    return true;
}

void merge_shutdown()
{
    const auto end = [](auto& job) {
        if (job.valid()) {
            job.wait();
        }
    };
    end(s_merge.looking);
    end(s_merge.job);
    end(s_merge.adding);
    end(s_merge.launch);
}

mgr::MergedState merge_state() { return s_merge.state; }

const mgr::MergedInfo* merged_info() { return s_merge.info ? &*s_merge.info : nullptr; }

size_t merge_source_count() { return mgr::merge_sources(g.mods).size(); }

std::string mod_made_for(const std::string& mod)
{
    const auto it = s_merge.made_for.find(mod);
    return it == s_merge.made_for.end() ? std::string() : it->second;
}

std::string installed_data_version() { return s_merge.game_data; }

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
    if (ready(w.adding)) {
        w.error = w.adding.get().error;
        w.next_check = 0;
    }
    if (w.open) {
        w.open = false;
        w.next_check = 0;
        w.settling = 3;
        ImGui::OpenPopup("merge_regulation");
    }
    if (ready(w.job)) {
        finish_merge();
    } else {
        look_again();
    }
    const float u = ImGui::GetFontSize() / 17.0f;
    const ImVec2 screen = ImGui::GetMainViewport()->Size;
    // As tall as what is in it, but never lower than 520. Where the screen is too low for that, the part above the buttons scrolls.
    const float most = screen.y - 24;
    const float height = w.height.step(std::clamp(w.needed, std::min(520 * u, most), most), w.settling > 0 || !ui::animations);
    w.settling -= w.settling > 0;
    ImGui::SetNextWindowPos(ImGui::GetMainViewport()->GetCenter(), ImGuiCond_Always, ImVec2(0.5f, 0.5f));
    ImGui::SetNextWindowSize(ImVec2(std::min(720 * u, screen.x - 24), height));
    ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ui::dialog_padding());
    if (ImGui::BeginPopupModal("merge_regulation", nullptr, ImGuiWindowFlags_NoTitleBar | ImGuiWindowFlags_NoResize)) {
        ui::title(std::string(tx("Modları birleştir", "Combine mods")));
        // below what scrolls: the gap, the spacer, another gap and the button row
        const float buttons = ImGui::GetFrameHeight() + 2 * ImGui::GetStyle().ItemSpacing.y + 2 * u, top = ImGui::GetCursorPosY();
        ImGui::BeginChild("body", ImVec2(0, std::max(1.0f, ImGui::GetContentRegionAvail().y - buttons)), 0,
            w.needed > most + 1 ? 0 : ImGuiWindowFlags_NoScrollbar | ImGuiWindowFlags_NoScrollWithMouse);
        ImGui::PushTextWrapPos(0);
        ui::text2(tx("Oyun ayarlarını (eşya, seviye, ganimet), yazıları, hareketleri, menü simgelerini ya da efektleri değiştiren modlar normalde birbirini ezer; birleştirince hepsinin değişiklikleri kalır. "
                     "Yalnız ikisi aynı değeri değiştirirse listede üstteki kazanır; bunlar sonra Ayrıntılar'da yazar. Birlikte kullanmak istediklerini aç; kapalı bıraktıkların devre dışı kalır. Kayıtların önce yedeklenir.",
            "Mods that change game values (items, levels, drops), texts, moves, menu icons or effects normally replace each other; combined, the changes of all of them stay. "
            "Only where two change the very same value does the one higher in the list win; Details then shows where. Switch on the ones to use together; the ones left off are disabled. Your saves are backed up first."));
        if (w.own == mgr::GameData::Unknown) {
            ui::text2(tx("Oyun klasöründeki regulation.bin orijinal olmalı. Üzerine bir mod kopyaladıysan önce Steam'den oyun dosyalarını doğrula.",
                "The game's own regulation.bin must be the original. If a mod was copied over it, verify the game files in Steam first."));
        }
        ImGui::PopTextWrapPos();
        if (w.own == mgr::GameData::Changed) {
            colored(ui::col::orange, tx("Oyun klasöründeki regulation.bin orijinal değil: üzerine bir mod kopyalanmış. Önce Steam'den oyun dosyalarını doğrula, yoksa sonuç yanlış olur.",
                "The regulation.bin in the game folder is not the original: a mod was copied over it. Verify the game files in Steam first, or the result will be wrong."));
        }
        draw_choices();
        draw_old_mods();
        draw_state();
        if (!w.error.empty()) {
            colored(ui::col::red, w.error);
        }
        draw_clashes(most);
        w.needed = std::ceil(top + ImGui::GetCursorPosY() - ImGui::GetStyle().ItemSpacing.y + buttons + ImGui::GetStyle().WindowPadding.y);
        ImGui::EndChild();
        ImGui::Dummy(ImVec2(0, 2 * u));
        const bool running = w.job.valid();
        const char* label = running ? tx("Birleştiriliyor…", "Combining…")
            : w.state == mgr::MergedState::None ? tx("Birleştir", "Combine") : tx("Yeniden birleştir", "Combine again");
        if (ui::primary_button(label, !running && !g.running && !w.adding.valid() && (w.picked.size() >= 2 || !picked_old(false).empty()) && picked_old(true).empty())) {
            start_merge();
        }
        ImGui::SameLine();
        if (ui::button(tx("Kapat", "Close"), !running) || (!running && ImGui::IsKeyPressed(ImGuiKey_Escape))) {
            ImGui::CloseCurrentPopup();
        }
        if (g.running) {
            ImGui::SameLine();
            ui::text2(tx("Oyun açıkken birleştirilemez.", "Mods cannot be combined while the game is running."));
        }
        ImGui::EndPopup();
    }
    ImGui::PopStyleVar();
}
