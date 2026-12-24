// "Mod ekle" and its menu, which also offers the mods waiting in the Downloads folder, and the window that explains a
// package no mod was recognized in.
#include "manager/lang.h"
#include "app_state.h"
#include "manager/core/coop_update.h"
#include "manager/core/disk.h"
#include "manager/core/downloads.h"
#include "theme.h"
#include "unroll.h"

#include <chrono>
#include <future>
#include <imgui.h>
#include <shellapi.h>
#include <shlobj.h>

namespace {

constexpr size_t k_offered = 5;    // rows of the menu
constexpr double k_look_again = 3; // seconds

struct Search {
    std::atomic<bool> stop { false };
    std::future<std::vector<mgr::Downloaded>> job;
    std::vector<mgr::Downloaded> found;
    double looked = -k_look_again;
} s_search;

fs::path downloads_folder()
{
    PWSTR p = nullptr;
    fs::path out;
    if (SUCCEEDED(SHGetKnownFolderPath(FOLDERID_Downloads, KF_FLAG_DONT_VERIFY, nullptr, &p))) {
        out = p;
    }
    CoTaskMemFree(p);
    return out;
}

// On a worker, while the menu is open or about to be: the archives are looked into.
void look_for_downloads(bool wanted)
{
    if (s_search.job.valid() && s_search.job.wait_for(std::chrono::seconds(0)) == std::future_status::ready) {
        s_search.found = s_search.job.get();
        for (const auto& d : s_search.found) {
            ui::need_glyphs(d.name.name);
        }
    }
    if (!wanted || s_search.job.valid() || s_search.stop || !g.game_dir || ImGui::GetTime() - s_search.looked < k_look_again) {
        return;
    }
    s_search.looked = ImGui::GetTime();
    std::vector<mgr::NexusName> have;
    for (const auto& m : installed_mods()) {
        have.push_back({ m.name, m.nexus, m.version });
    }
    s_search.job = std::async(std::launch::async, [have, game = *g.game_dir, folder = downloads_folder()]() mutable {
        have.push_back({ "Seamless Co-op", 510, mgr::coop_installed_version(game).tag }); // beside the game, not in the list
        return folder.empty() ? std::vector<mgr::Downloaded> {} : mgr::find_downloads(folder, k_offered, have, s_search.stop);
    });
}

std::string day_text(fs::file_time_type when)
{
    const auto t = std::chrono::clock_cast<std::chrono::system_clock>(when);
    const auto day = [](std::chrono::system_clock::time_point at) { // in the user's time zone
        const time_t s = std::chrono::system_clock::to_time_t(at);
        tm local {};
        localtime_s(&local, &s);
        return local;
    };
    const tm d = day(t), now = day(std::chrono::system_clock::now()), before = day(std::chrono::system_clock::now() - std::chrono::hours(24));
    if (d.tm_year == now.tm_year && d.tm_yday == now.tm_yday) {
        return tx("bugün", "today");
    }
    if (d.tm_year == before.tm_year && d.tm_yday == before.tm_yday) {
        return tx("dün", "yesterday");
    }
    char text[24];
    snprintf(text, sizeof(text), "%04d-%02d-%02d", d.tm_year + 1900, d.tm_mon + 1, d.tm_mday);
    return text;
}

bool draw_download(const mgr::Downloaded& d, float width)
{
    const std::string& v = d.name.version;
    const std::string version = v.empty() ? "" : (isdigit((unsigned char)v[0]) ? "v" + v : v) + "  ·  ";
    return draw_menu_row(d.name.name, version + mgr::size_text(d.size) + "  ·  " + day_text(d.when), u8(d.file.filename().native()), width);
}

} // namespace

bool draw_menu_row(const std::string& name, const std::string& under, const std::string& hint, float width)
{
    const float u = ImGui::GetFontSize() / 17.0f, pad = 8 * u;
    const ImVec2 at = ImGui::GetCursorPos();
    ImFont* const sf = ui::small_font();
    const float line = ImGui::GetTextLineHeight(), h = std::floor(line + sf->FontSize + 2 * pad);
    const bool clicked = ImGui::Selectable("##download", false, 0, ImVec2(width, h));
    ui::item_tooltip(hint.c_str());
    const ImVec2 after = ImGui::GetCursorPos();
    ImGui::SetCursorPos(ImVec2(at.x + pad, at.y + pad - u));
    ImGui::TextUnformatted(ui::cut(name, width - 2 * pad).c_str());
    ImGui::PushFont(sf);
    ImGui::SetCursorPos(ImVec2(at.x + pad, at.y + pad + line + u));
    ui::text2(ui::cut(under, width - 2 * pad).c_str());
    ImGui::PopFont();
    ImGui::SetCursorPos(after);
    return clicked;
}

void downloads_shutdown()
{
    s_search.stop = true;
    if (s_search.job.valid()) {
        s_search.job.wait();
    }
}

void draw_add_button()
{
    if (ui::button(tx("Mod ekle", "Add mod"), !g.running)) {
        ImGui::OpenPopup("add_menu");
    }
    const float u = ImGui::GetFontSize() / 17.0f;
    look_for_downloads(!g.running && (ImGui::IsItemHovered() || ImGui::IsPopupOpen("add_menu")));
    // Above the button, its right edge on the button's: it can grow while it is open.
    ImGui::SetNextWindowPos(ImVec2(ImGui::GetItemRectMax().x, ImGui::GetItemRectMin().y - 6 * u), ImGuiCond_Always, ImVec2(1, 1));
    const float w = 300 * u;
    // Its own spacing: the sidebar's tighter style would carry over.
    ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(14 * u, 14 * u));
    ImGui::PushStyleVar(ImGuiStyleVar_ItemSpacing, ImVec2(8 * u, 8 * u));
    if (ui::begin_popup("add_menu")) {
        ImGui::PushStyleVar(ImGuiStyleVar_FramePadding, ImVec2(14 * u, (40 * u - ImGui::GetFontSize()) * 0.5f));
        ui::set_next_button_width(w);
        const bool file = ui::button(tx("Dosya seç…", "Choose file…"));
        ui::set_next_button_width(w);
        const bool folder = ui::button(tx("Klasör seç…", "Choose folder…"));
        ImGui::PopStyleVar();
        ImGui::PushFont(ui::small_font());
        ui::text2(".dll, .exe, .zip, .7z, .rar");
        ui::text2(tx("Ya da pencereye sürükleyip bırak.", "Or drag and drop it onto the window."));
        ImGui::PopFont();
        fs::path chosen;
        const bool unfinished = draw_unfinished_downloads(w);
        if (!s_search.found.empty()) {
            ImGui::Separator();
            ImGui::PushFont(ui::small_font());
            ui::text2(tx("İndirilenler klasöründe", "In your Downloads folder"));
            ImGui::PopFont();
            ImGui::PushStyleVar(ImGuiStyleVar_ItemSpacing, ImVec2(8 * u, 2 * u));
            for (size_t i = 0; i < s_search.found.size(); ++i) {
                ImGui::PushID((int)i);
                if (draw_download(s_search.found[i], w)) {
                    chosen = s_search.found[i].file;
                }
                ImGui::PopID();
            }
            ImGui::PopStyleVar();
        }
        if (file || folder || unfinished) {
            ImGui::CloseCurrentPopup();
        }
        ui::end_popup();
        if (!chosen.empty()) {
            s_search.found.clear(); // looked for again: this one is installed by then
            s_search.looked = -k_look_again;
            install_paths({ chosen });
        } else if (file) {
            install_paths(pick_paths(false, tx(L"Kurulacak modu seç", L"Choose the mod to install")));
        } else if (folder) {
            install_paths(pick_paths(true, tx(L"Kurulacak mod klasörünü seç", L"Choose the mod folder to install")));
        }
    }
    ImGui::PopStyleVar(2);
}

void draw_unknown_package()
{
    constexpr size_t k_shown = 8;
    if (!g.unknown.empty() && !ImGui::IsPopupOpen("", ImGuiPopupFlags_AnyPopupId | ImGuiPopupFlags_AnyPopupLevel)) {
        const auto& names = g.unknown.front().plan.contents;
        for (size_t i = 0; i < names.size() && i < k_shown; ++i) {
            ui::need_glyphs(names[i]);
        }
        ui::need_glyphs(u8(g.unknown.front().path.filename().native()));
        ImGui::OpenPopup("unknown_package");
    }
    ImGui::SetNextWindowPos(ImGui::GetMainViewport()->GetCenter(), ImGuiCond_Always, ImVec2(0.5f, 0.5f));
    if (!ImGui::BeginPopupModal("unknown_package", nullptr, ImGuiWindowFlags_AlwaysAutoResize | ImGuiWindowFlags_NoTitleBar)) {
        return;
    }
    if (g.unknown.empty()) {
        ImGui::CloseCurrentPopup();
        ImGui::EndPopup();
        return;
    }
    const UnknownPackage& pack = g.unknown.front();
    const mgr::InstallPlan& p = pack.plan;
    const float w = ImGui::GetFontSize() * 30, left = ImGui::GetCursorPosX();
    ui::title(tx("Bu paket tanınmadı", "This package was not recognized"), left + w);
    ImGui::PushTextWrapPos(left + w);
    ImGui::Dummy(ImVec2(w, 0));
    ui::text2_clipped(u8(pack.path.filename().native()), w);
    ImGui::Dummy(ImVec2(0, 2));
    if (p.looks_like.empty()) {
        ImGui::TextUnformatted(tx("Hiçbir şey kurulmadı. Modlarda .dll, .exe, regulation.bin ya da parts veya chr gibi bir oyun klasörü olur; bu pakette hiçbiri yok.",
            "Nothing was installed. A mod has a .dll, an .exe, regulation.bin or a game folder such as parts or chr; this package has none of them."));
    } else {
        ImGui::TextUnformatted((p.looks_like + tx(" Hiçbir şey kurulmadı.", " Nothing was installed.")).c_str());
    }
    if (!p.contents.empty()) {
        ImGui::Dummy(ImVec2(0, 2));
        ui::text2((tx("Paketin içinde (", "In the package (") + std::to_string(p.content_count) + tx_n(p.content_count, " dosya):", " file):", " files):")).c_str());
        for (size_t i = 0; i < p.contents.size() && i < k_shown; ++i) {
            ui::dot(ui::Tone::Grey);
            ImGui::SameLine();
            ui::text_clipped(p.contents[i], left + w - ImGui::GetCursorPosX());
        }
        if (p.content_count > k_shown) {
            ui::text2(("+ " + std::to_string(p.content_count - k_shown)).c_str());
        }
    }
    if (p.looks_like.empty()) {
        const std::string notes = quote_open() + p.notes + quote_close();
        ImGui::Dummy(ImVec2(0, 2));
        ui::text2((p.nexus_mod && !p.notes.empty() ? tx("Nasıl kurulduğunu modun sayfası (\"Installation\" bölümü) ve paketteki ", "The mod's page (look for \"Installation\") and ") + notes + tx(" anlatır.", " in the package should say how it is installed.")
            : p.nexus_mod        ? std::string(tx("Nasıl kurulduğunu modun sayfası anlatır: açıklamada \"Installation\" bölümüne bak.", "The mod's page should say how it is installed: look for \"Installation\" in its description."))
            : !p.notes.empty()   ? tx("Nasıl kurulduğunu paketteki ", "") + notes + tx(" anlatır.", " in the package should say how it is installed.")
                                 : std::string(tx("Nasıl kurulduğu genellikle paketi indirdiğin sayfada yazar.", "The page you got it from usually says how it is installed."))).c_str());
    }
    if (pack.downloaded) {
        ui::text2(tx("İndirilen paket, bu program yeniden açılana kadar saklanır.", "The downloaded package is kept until this program is opened again."));
    }
    ImGui::PopTextWrapPos();
    ImGui::Dummy(ImVec2(0, 4));
    if (p.nexus_mod) {
        if (ui::primary_button(tx("Modun sayfasını aç", "Open the mod's page"))) {
            ShellExecuteW(g.hwnd, L"open", mgr::nexus_page(p.nexus_mod).c_str(), nullptr, nullptr, SW_SHOWNORMAL);
        }
        ImGui::SameLine();
    }
    if (ui::button(tx("Paketi göster", "Show the package"))) {
        reveal_path(pack.path); // only shown: opening a package that is a program would run it
    }
    ImGui::SameLine();
    if (ui::cancel_button(tx("Kapat", "Close"))) {
        g.unknown.erase(g.unknown.begin());
        ImGui::CloseCurrentPopup();
    }
    ImGui::EndPopup();
}
