// Mod scanning (mods\, config, last session log) and the per-mod file list of the detail panel.
#include "lang.h"
#include "app_state.h"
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
    fs::path dir = m.path;
    if (m.kind == mgr::ModKind::Dll) {
        out.push_back(u8(m.path.filename().native()));
        dir = mods / m.path.stem(); // a DLL's own folder
    }
    std::error_code ec;
    for (fs::recursive_directory_iterator f(dir, fs::directory_options::skip_permission_denied, ec), end; !ec && f != end; f.increment(ec)) {
        if (f->is_regular_file(ec)) {
            out.push_back(u8(f->path().lexically_relative(mods).native()));
        }
    }
    std::sort(out.begin() + (m.kind == mgr::ModKind::Dll), out.end());
    return g_file_lists[key] = std::move(out);
}

// Animated collapsible body. section_begin(header_id, open) after a TreeNodeEx (use ImGuiTreeNodeFlags_NoTreePushOnOpen) and
// section_end() after the content when it returned true. The reveal is time-based (the unroll.h clock): the progress p
// moves linearly with the clock, so the first and last rows land together. Not reentrant: sections are never nested.
struct {
    ImVec2 start;
    int vtx = 0;
    ImGuiID id = 0;
    float e = 1.0f, h = 0.0f;
    bool animating = false;
} g_sec;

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
    ImGui::Indent();
    return true;
}

void section_end()
{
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
    ImGui::PushFont(ui::small_font());
    ImGui::PushStyleColor(ImGuiCol_Text, ImGui::ColorConvertU32ToFloat4(ui::col::text2));
    const size_t n = m.kind == mgr::ModKind::Files ? m.file_count : mod_files(m).size();
    const bool open = ImGui::TreeNodeEx("files", ImGuiTreeNodeFlags_SpanAvailWidth | ImGuiTreeNodeFlags_NoTreePushOnOpen, tx("Dosyalar (%zu)", "Files (%zu)"), n);
    const ImGuiID id = ImGui::GetItemID();
    ImGui::PopStyleColor();
    ImGui::PopFont();
    if (!section_begin(id, open)) {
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
    g.conflicts = mgr::find_conflicts(g.mods);
    g.conflict_count.clear();
    for (const auto& [rel, holders] : g.conflicts) {
        for (const auto& name : holders) {
            ++g.conflict_count[name];
        }
    }
    g.coop_mods = mgr::scan_mods(*g.game_dir, coop_ini(g.ini), g.log);
    g.coop_conflict_count.clear();
    g.coop_conflicts = mgr::find_conflicts(g.coop_mods);
    for (const auto& [rel, holders] : g.coop_conflicts) {
        for (const auto& name : holders) {
            ++g.coop_conflict_count[name];
        }
    }
    g.disabled_files.clear();
    g_file_lists.clear();
    g.part_lines.clear();
    for (const auto& m : g.mods) {
        if (auto off = mgr::disabled_files(m); !off.empty()) {
            g.disabled_files[m.name] = std::move(off);
        }
        if (m.kind != mgr::ModKind::Files) {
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
}

void rescan_mods_if_changed()
{
    // shortcut: only top-level changes in mods\ are noticed; files edited deep inside a mod need a restart.
    if (g.game_dir && (stamp(*g.game_dir / L"mods") != g.stamps[0] || stamp(config_path()) != g.stamps[1]
                          || stamp(*g.game_dir / L"mod_loader_log.txt") != g.stamps[2])) {
        rescan_mods();
    }
}

