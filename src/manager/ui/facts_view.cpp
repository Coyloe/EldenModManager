// "What it changes": a few lines about the chosen mod in the detail panel, so that it says something without a 3D model too.
#include "manager/lang.h"
#include "app_state.h"
#include "manager/core/disk.h"
#include "manager/core/mod_facts.h"

#include <chrono>
#include <future>
#include <imgui.h>

namespace {

struct Facts {
    std::optional<mgr::ModFacts> now; // stays while the mods are read again, so the lines do not blink
    std::future<mgr::ModFacts> job;   // a big mod has thousands of files: read on a worker
    unsigned scans = 0;
};
std::map<std::string, Facts> g_facts;

const mgr::ModFacts* facts_of(const mgr::ModEntry& m)
{
    Facts& f = g_facts[(m.kind == mgr::ModKind::Dll ? "d:" : "f:") + m.name];
    if (f.job.valid() && f.job.wait_for(std::chrono::seconds(0)) == std::future_status::ready) {
        f.now = f.job.get();
    }
    if (!f.job.valid() && f.scans != g.scans) {
        f.scans = g.scans;
        std::vector<fs::path> parts;
        if (m.kind == mgr::ModKind::Dll) {
            parts = mgr::mod_parts(*g.game_dir, g.ini, m);
            parts.push_back(m.path.parent_path() / m.path.stem()); // a DLL's own folder
        }
        f.job = std::async(std::launch::async, [dir = *g.game_dir, m, parts]() -> mgr::ModFacts {
            try {
                return mgr::mod_facts(dir, m, parts);
            } catch (const std::exception&) {
                return {};
            }
        });
    }
    return f.now ? &*f.now : nullptr;
}

// A gem, a name and its value at the right edge, over a hairline.
void row(const char* name, const std::string& value, ImU32 gem = ui::col::accent, const char* hint = nullptr, ImU32 value_color = ui::col::text2)
{
    const float u = ImGui::GetFontSize() / 17.0f, h = 28 * u, w = ImGui::GetContentRegionAvail().x, indent = 18 * u;
    const ImVec2 p = ImGui::GetCursorScreenPos();
    ImDrawList* const dl = ImGui::GetWindowDrawList();
    const float y = p.y + (h - ImGui::GetTextLineHeight()) * 0.5f, vw = ImGui::CalcTextSize(value.c_str()).x;
    ui::diamond(dl, ImVec2(p.x + 5 * u, p.y + h * 0.5f), 3.5f * u, gem);
    dl->AddText(ImVec2(p.x + indent, y), ui::col::text, ui::cut(name, w - indent - vw - 12 * u).c_str());
    dl->AddText(ImVec2(p.x + w - vw, y), value_color, value.c_str());
    dl->AddLine(ImVec2(p.x, p.y + h), ImVec2(p.x + w, p.y + h), ui::col::hairline);
    ImGui::Dummy(ImVec2(w, h + 1));
    if (hint) {
        ui::item_tooltip(hint);
    }
}

std::string files_text(size_t n)
{
    return std::to_string(n) + tx_n(n, " dosya", " file", " files");
}

} // namespace

void draw_mod_facts(const mgr::ModEntry& m, size_t conflicts, bool combined)
{
    const mgr::ModFacts* const f = facts_of(m);
    if (!f) {
        return;
    }
    const float u = ImGui::GetFontSize() / 17.0f;
    const bool dll = m.kind == mgr::ModKind::Dll;
    ImGui::Dummy(ImVec2(0, 2 * u));
    ImGui::PushFont(ui::small_font());
    ui::text2(dll ? tx("Kısaca", "At a glance") : tx("Neyi değiştiriyor", "What it changes"));
    ImGui::PopFont();
    ImGui::PushStyleVar(ImGuiStyleVar_ItemSpacing, ImVec2(ImGui::GetStyle().ItemSpacing.x, 0));
    if (dll) {
        row(tx("Oyunun içinde çalışır", "Runs inside the game"), "DLL");
    }
    constexpr size_t k_rows = 4; // more would push the rest of the panel out of sight
    const size_t shown = f->pieces.size() > k_rows ? k_rows - 1 : f->pieces.size();
    for (size_t i = 0; i < shown; ++i) {
        row(mgr::piece_name(f->pieces[i].piece), files_text(f->pieces[i].files));
    }
    if (shown < f->pieces.size()) {
        size_t files = 0;
        std::string all;
        for (size_t i = shown; i < f->pieces.size(); ++i) {
            files += f->pieces[i].files;
            all += (all.empty() ? "" : "\n") + std::string(mgr::piece_name(f->pieces[i].piece)) + ": " + files_text(f->pieces[i].files);
        }
        const size_t kinds = f->pieces.size() - shown;
        row((std::to_string(kinds) + tx_n(kinds, " tür daha", " more kind", " more kinds")).c_str(), files_text(files), ui::col::accent, all.c_str());
    }
    row(tx("Boyut", "Size"), mgr::size_text(f->bytes));
    if (!dll && m.enabled) {
        if (combined || !conflicts) {
            row(tx("Çakışma", "Conflicts"), combined ? tx("Birleştirildi", "Combined") : tx("Yok", "None"), ui::col::green);
        } else {
            row(tx("Çakışma", "Conflicts"), files_text(conflicts), ui::col::orange,
                tx("Bu dosyaları başka bir mod da değiştiriyor. Hangileri olduğu Ayrıntılar'da yazar.", "Another mod changes these files too. Details lists them."), ui::col::orange);
        }
    }
    row(tx("Son yüklenme", "Last loaded"), !f->loaded.empty() ? f->loaded : f->sessions >= 30 ? tx("Son 30 açılışta yok", "Not in the last 30 starts") : tx("Henüz değil", "Not yet"));
    ImGui::PopStyleVar();
    ImGui::Dummy(ImVec2(0, 4 * u));
}
