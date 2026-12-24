// Mod scanning (mods\, config, last session log) and the per-mod file list of the detail panel.
#include "manager/lang.h"
#include "app_state.h"
#include "manager/core/merged_mod.h"
#include "manager/core/randomizer.h"
#include "theme.h"
#include "unroll.h"

#include <algorithm>
#include <fstream>
#include <imgui.h>

bool anim_on();                                       // mod_view.cpp
int fx_begin(ImDrawList* dl);
void fx_end(ImDrawList* dl, int first, float alpha, float dy);

namespace {

fs::file_time_type stamp(const fs::path& p)
{
    std::error_code ec;
    auto t = fs::last_write_time(p, ec);
    return ec ? fs::file_time_type {} : t;
}

// The mod's files relative to mods\, read when its list is first opened (rescan_mods clears the cache).
std::map<std::string, std::vector<std::string>> g_file_lists;

const std::vector<std::string>& mod_files(const mgr::ModEntry& m)
{
    const std::string key = m.name + "#" + std::to_string((int)m.kind);
    auto it = g_file_lists.find(key);
    if (it != g_file_lists.end()) {
        return it->second;
    }
    std::vector<std::string> out;
    const fs::path mods = m.path.parent_path();
    std::vector<fs::path> dirs { m.path };
    if (m.kind == mgr::ModKind::Dll) {
        out.push_back(u8(m.path.filename().native()));
        dirs = mgr::mod_parts(*g.game_dir, g.ini, m);
        dirs.push_back(mods / m.path.stem()); // a DLL's own folder
    }
    for (const auto& dir : dirs) {
        std::error_code ec;
        if (fs::is_regular_file(dir, ec)) {
            out.push_back(u8(dir.filename().native()));
        }
        for (fs::recursive_directory_iterator f(dir, fs::directory_options::skip_permission_denied, ec), end; !ec && f != end; f.increment(ec)) {
            if (f->is_regular_file(ec)) {
                out.push_back(u8(f->path().lexically_relative(mods).native()));
            }
        }
    }
    std::sort(out.begin() + (m.kind == mgr::ModKind::Dll), out.end());
    return g_file_lists[key] = std::move(out);
}

// Animated collapsible body. section_begin(header_id, open) after a ui::section_header and
// section_end() after the content when it returned true. The reveal is time-based (the unroll.h clock): the progress p
// moves linearly with the clock, so the first and last rows land together. Sections nest: g_secs is their stack.
struct Section {
    ImVec2 start;
    int vtx = 0;
    ImGuiID id = 0;
    float e = 1.0f, h = 0.0f;
    bool animating = false;
};
std::vector<Section> g_secs;

} // namespace

bool section_begin(ImGuiID id, bool open)
{
    ImGuiStorage* st = ImGui::GetStateStorage();
    const float target = open ? 1.0f : 0.0f;
    float p = st->GetFloat(id + 0x51, target);
    if (anim_on()) {
        const float step = ImGui::GetIO().DeltaTime / (open ? ui::k_unroll_open : ui::k_unroll_close);
        p = open ? std::min(1.0f, p + step) : std::max(0.0f, p - step);
    } else {
        p = target;
    }
    st->SetFloat(id + 0x51, p);
    if (p <= 0.0f && !open) {
        return false;
    }
    Section g_sec;
    g_sec.id = id;
    g_sec.animating = p < 1.0f;
    g_sec.e = ui::unroll_ease(p, open);
    g_sec.h = st->GetFloat(id + 0x52, 0.0f);
    g_sec.start = ImGui::GetCursorScreenPos();
    ImDrawList* dl = ImGui::GetWindowDrawList();
    g_sec.vtx = fx_begin(dl);
    if (g_sec.animating) {
        const float reveal = g_sec.h * g_sec.e;
        const ImVec2 w = ImGui::GetWindowPos();
        ImGui::PushClipRect(ImVec2(w.x, g_sec.start.y), ImVec2(w.x + ImGui::GetWindowWidth(), g_sec.start.y + reveal), true);
    }
    g_secs.push_back(g_sec);
    ImGui::Indent();
    return true;
}

void section_end()
{
    const Section g_sec = g_secs.back();
    g_secs.pop_back();
    ImGui::Unindent();
    const float full = ImGui::GetCursorScreenPos().y - g_sec.start.y;
    ImGui::GetStateStorage()->SetFloat(g_sec.id + 0x52, full);
    if (g_sec.animating) {
        ImGui::PopClipRect();
        const ImVec2 w = ImGui::GetWindowPos();
        const float edge = g_sec.start.y + full * g_sec.e;
        if (edge > w.y && edge < w.y + ImGui::GetWindowHeight()) {
            ui::unroll_edge(g_sec.start.x, w.x + ImGui::GetWindowWidth() - ImGui::GetStyle().WindowPadding.x, edge, 1.0f - g_sec.e * g_sec.e);
        }
        fx_end(ImGui::GetWindowDrawList(), g_sec.vtx, g_sec.e, 0.0f);
        ImGui::SetCursorScreenPos(ImVec2(ImGui::GetCursorScreenPos().x, g_sec.start.y + full * g_sec.e));
    }
}

// "Dosyalar (29)": opens downwards to the full list.
void draw_mod_files(const mgr::ModEntry& m)
{
    const size_t n = m.kind == mgr::ModKind::Files ? m.file_count : mod_files(m).size();
    const bool open = ui::section_header("files", (tx("Dosyalar (", "Files (") + std::to_string(n) + ")").c_str());
    if (!section_begin(ImGui::GetItemID(), open)) {
        return;
    }
    ImGuiListClipper clip; // big texture packs list thousands of files
    const auto& files = mod_files(m);
    clip.Begin((int)files.size());
    while (clip.Step()) {
        for (int i = clip.DisplayStart; i < clip.DisplayEnd; ++i) {
            ImGui::TextUnformatted(files[i].c_str());
        }
    }
    section_end();
}

fs::path config_path()
{
    return *g.game_dir / L"mod_loader_config.ini";
}

std::string shown_name(const mgr::ModEntry& m)
{
    // The app's own merged mod reads better by what it is than by its folder name.
    const bool ours = _stricmp(m.name.c_str(), mgr::k_merged_name) == 0 && merge_state() != mgr::MergedState::None;
    return ours ? std::string(tx("Birleştirilmiş modlar", "Combined mods")) : m.name;
}

void update_conflicts()
{
    const auto fill = [](const std::vector<mgr::ModEntry>& mods, mgr::Conflicts& conflicts, std::map<std::string, size_t>& counts, std::set<std::string>& combined) {
        conflicts = mgr::find_conflicts(mods);
        combined = mgr::take_combined(*g.game_dir, mods, conflicts);
        combined.merge(mgr::take_randomized(mods, conflicts));
        counts.clear();
        for (const auto& [rel, holders] : conflicts) {
            for (const auto& name : holders) {
                ++counts[name];
            }
        }
    };
    fill(g.mods, g.conflicts, g.conflict_count, g.combined);
    fill(g.coop_mods, g.coop_conflicts, g.coop_conflict_count, g.coop_combined);
}

void rescan_mods()
{
    if (!g.game_dir) {
        return;
    }
    g.stamps[0] = stamp(*g.game_dir / L"mods");
    g.stamps[1] = stamp(config_path());
    g.stamps[2] = stamp(*g.game_dir / L"mod_loader_log.txt");
    g.ini = read_ini(config_path());
    g.log = mgr::read_session_log(*g.game_dir);
    g.mods = mgr::scan_mods(*g.game_dir, g.ini, g.log);
    ++g.scans;
    for (const auto& m : g.mods) {
        ui::need_glyphs(m.name);
    }
    g.coop_mods = mgr::scan_mods(*g.game_dir, coop_ini(g.ini), g.log);
    update_conflicts();
    g.disabled_files.clear();
    g_file_lists.clear();
    g.part_lines.clear();
    g.dll_versions.clear();
    g.load_help.clear();
    previous_forget();
    for (const auto* list : { &g.mods, &g.coop_mods }) {
        for (const auto& m : *list) {
            if (m.last == mgr::LastSession::Failed && !g.load_help.count({ m.kind, m.name })) {
                g.load_help[{ m.kind, m.name }] = mgr::load_help(m, *g.game_dir);
            }
        }
    }
    for (const auto& m : g.mods) {
        if (auto off = mgr::disabled_files(m); !off.empty()) {
            g.disabled_files[m.name] = std::move(off);
        }
        if (m.kind != mgr::ModKind::Files) {
            if (const auto v = mgr::read_file_version(m.path); v && v->version) {
                std::string text = mgr::version_string(v->version); // 1.2.0.0 -> 1.2
                for (int cut = 0; cut < 2 && text.ends_with(".0"); ++cut) {
                    text.resize(text.size() - 2);
                }
                g.dll_versions[m.name] = text;
            }
            continue;
        }
        if (!mgr::part_slots(m).empty()) { // skin mods: one line per replaced part for the detail panel
            std::vector<std::string> names; // models the name table does not know are left out
            std::error_code ec;
            for (fs::directory_iterator it(m.path / L"parts", ec), end; !ec && it != end; it.increment(ec)) {
                if (auto name = mgr::equipment_name(it->path()); !name.empty()) {
                    names.push_back(std::move(name));
                }
            }
            std::sort(names.begin(), names.end());
            names.erase(std::unique(names.begin(), names.end()), names.end()); // male and female files share a name
            if (!names.empty()) {
                g.part_lines[m.name] = std::move(names);
            }
        }
    }
    // Log tab: last session only.
    std::ifstream in(*g.game_dir / L"mod_loader_log.txt", std::ios::binary);
    std::string text((std::istreambuf_iterator<char>(in)), {});
    const size_t last = text.rfind("SESSION\t");
    g.log_text = text.substr(last == std::string::npos ? 0 : last);
    std::erase(g.log_text, '\r');
    build_log_lines();
    randomizer_rescan();
}

void rescan_mods_if_changed()
{
    // shortcut: only top-level changes in mods\ are noticed; files edited deep inside a mod need a restart.
    if (g.game_dir && (stamp(*g.game_dir / L"mods") != g.stamps[0] || stamp(config_path()) != g.stamps[1]
                          || stamp(*g.game_dir / L"mod_loader_log.txt") != g.stamps[2])) {
        rescan_mods();
    }
}

