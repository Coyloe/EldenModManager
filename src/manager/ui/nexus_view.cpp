// "Mod Manager Download" on nexusmods.com: the link comes here, the file is downloaded with the user's own API key and goes
// through the same install as a dropped file. Nothing is downloaded before the user says so in the window.
// Not in the Nexus edition (EMM_OFFLINE), see offline_views.cpp.
#include "manager/lang.h"
#include "app_state.h"
#include "host.h"
#include "manager/core/coop_update.h"
#include "manager/core/disk.h"
#include "manager/core/nexus.h"
#include "settings.h"
#include "theme.h"

#include <deque>
#include <future>
#include <imgui.h>
#include <shellapi.h>

namespace {

enum class Stage { None, NoKey, Asking, Ready, Downloading, Failed };
struct Work { // shared with the worker thread; read by the window only when job is done
    std::optional<mgr::NexusFile> file;
    std::string error;
    fs::path to;
    mgr::NexusPart part; // what an earlier download of the file left
    mgr::NexusProgress progress;
};
struct Need { // something its page lists, and how the user stands with it
    mgr::NexusNeed what;
    ui::Tone tone = ui::Tone::Grey;
    std::string status;
    std::wstring page; // to open, "" when there is none
};
struct Needs { // asked for beside the file's details; read by the window only when job is done
    std::optional<std::vector<mgr::NexusNeed>> list; // nullopt: Nexus did not say
};
struct Scan { // the same
    mgr::NexusScan says = mgr::NexusScan::Unknown;
};
struct Download {
    Stage stage = Stage::None;
    mgr::NxmLink link;
    std::shared_ptr<Work> work;
    std::future<void> job;
    std::string error;
    std::shared_ptr<Needs> needs;
    std::future<void> needs_job;
    std::optional<std::vector<Need>> rows; // of needs->list, once it is there
    std::shared_ptr<Scan> scan;
    std::future<void> scan_job;
    std::string space;                     // what the disk lacks, looked at once a second
    bool space_sure = false;
    double space_at = -10;
} g_now;
std::deque<mgr::NxmLink> g_waiting;
std::vector<std::future<void>> g_stopped; // cancelled downloads finishing on their own
std::shared_ptr<Work> g_running;          // the last download, for shutdown

std::future<std::string> g_check; // the key being tried
std::string g_try, g_key_status;
bool g_key_bad = false;
int g_show_card = 0; // frames left: Settings opens at the Nexus card (the cards above know their heights only after the first ones)
int g_has_key = -1; // -1: not looked yet

fs::path key_file()
{
    return g.previews_dir.empty() ? fs::path() : g.previews_dir.parent_path() / L"nexus_key.bin";
}

bool has_key()
{
    if (g_has_key < 0) {
        std::string key = key_file().empty() ? "" : mgr::load_nexus_key(key_file());
        g_has_key = !key.empty();
        SecureZeroMemory(key.data(), key.size());
    }
    return g_has_key == 1;
}

bool done(const std::future<void>& job)
{
    return job.valid() && job.wait_for(std::chrono::seconds(0)) == std::future_status::ready;
}

void ask_nexus()
{
    g_now.stage = Stage::Asking;
    g_now.work = std::make_shared<Work>();
    g_now.job = std::async(std::launch::async, [w = g_now.work, link = g_now.link, file = key_file()] {
        std::string key = mgr::load_nexus_key(file);
        w->file = mgr::fetch_nexus_file(link, key, w->error);
        SecureZeroMemory(key.data(), key.size());
    });
    g_now.needs = std::make_shared<Needs>();
    g_now.needs_job = std::async(std::launch::async, [n = g_now.needs, link = g_now.link, file = key_file()] {
        std::string key = mgr::load_nexus_key(file);
        n->list = mgr::fetch_nexus_needs(link, key);
        SecureZeroMemory(key.data(), key.size());
    });
    g_now.scan = std::make_shared<Scan>();
    g_now.scan_job = std::async(std::launch::async, [s = g_now.scan, link = g_now.link] { s->says = mgr::fetch_nexus_scan(link.mod, link.file); });
}

void start_download()
{
    g_now.stage = Stage::Downloading;
    fs::path name = fs::path(wide(g_now.work->file->file_name)).filename(); // only a name, whatever the answer says
    g_now.work->to = mgr::new_install_temp() / (name.empty() ? fs::path(L"mod.zip") : name);
    g_now.work->part = mgr::nexus_part(mgr::nexus_parts_dir(), g_now.link.mod, g_now.link.file, *g_now.work->file);
    g_now.work->progress.bytes = g_now.work->part.have;
    g_running = g_now.work;
    g_now.job = std::async(std::launch::async, [w = g_now.work, link = g_now.link, file = key_file()] {
        w->error = mgr::download_nexus_file(w->part, w->to, w->progress, [&](std::string& error) {
            std::string key = mgr::load_nexus_key(file);
            auto fresh = mgr::fetch_nexus_file(link, key, error);
            SecureZeroMemory(key.data(), key.size());
            return fresh;
        });
    });
}

// "3.20 GB / 10.3 GB"
std::string part_text(uint64_t have, uint64_t size) { return mgr::size_text(have) + (size ? " / " + mgr::size_text(size) : ""); }

void close_download()
{
    if (g_now.work) {
        g_now.work->progress.cancel = true;
    }
    for (std::future<void>* job : { &g_now.job, &g_now.needs_job, &g_now.scan_job }) {
        if (job->valid()) {
            g_stopped.push_back(std::move(*job)); // a future waits for its thread when it goes: not in the middle of a frame
        }
    }
    g_now = {};
}

void open_page(const std::wstring& url) { ShellExecuteW(g.hwnd, L"open", url.c_str(), nullptr, nullptr, SW_SHOWNORMAL); }

Need judge(const mgr::NexusNeed& n, const std::vector<InstalledMod>& have)
{
    Need out { n };
    const auto is = [&](int mod) { return std::find(n.mods.begin(), n.mods.end(), mod) != n.mods.end(); };
    const auto holds = [](const std::string& text, const char* part) { return fold(text).find(wide(part)) != std::wstring::npos; };
    out.page = !n.mods.empty() ? mgr::nexus_page(n.mods[0]) : wide(n.url);
    if (n.dlc) {
        out.status = tx("Oyunun ek paketi (DLC)", "An expansion of the game (DLC)");
        return out;
    }
    if (is(117)) { // Elden Mod Loader
        out.tone = ui::Tone::Green;
        out.status = tx("Gerekmez: modları bu program kendisi yüklüyor", "Not needed: this program loads mods itself");
        return out;
    }
    if (is(90)) { // Anti-cheat toggler and offline launcher
        out.tone = ui::Tone::Green;
        out.status = tx("Gerekmez: EAC'yi bu program kendisi kapatıyor", "Not needed: this program turns EAC off itself");
        return out;
    }
    if (holds(n.url, "soulsmods/modengine2") || holds(n.url, "garyttierney/me3") || holds(n.name, "mod engine") || holds(n.name, "modengine")) {
        out.tone = ui::Tone::Green;
        out.status = tx("Çoğunlukla gerekmez: modları bu program kendisi yüklüyor", "Usually not needed: this program loads mods itself");
        return out;
    }
    for (const InstalledMod& m : have) {
        if ((m.nexus && is(m.nexus)) || mgr::same_mod_name(m.name, n.name)) {
            out.tone = m.on ? ui::Tone::Green : ui::Tone::Orange;
            out.status = m.on ? tx("Kurulu", "Installed") : tx("Kurulu ama kapalı", "Installed, but turned off");
            return out;
        }
    }
    if (!n.mods.empty()) {
        out.tone = ui::Tone::Orange;
        out.status = tx("Modlarım'da yok", "Not in My Mods");
    } else if (!n.url.empty()) {
        const size_t from = n.url.find("//") + 2;
        out.status = tx("Nexus dışında: ", "Outside Nexus: ") + n.url.substr(from, n.url.find_first_of("/?#", from) - from);
    }
    return out;
}

bool quarantined() { return g_now.scan && !(g_now.scan_job.valid() && !done(g_now.scan_job)) && g_now.scan->says == mgr::NexusScan::Quarantined; }

// Nexus' own virus check of the file: one line, more only when it found something.
void draw_scan()
{
    if (g_now.scan_job.valid() && !done(g_now.scan_job)) {
        ui::dot(ui::Tone::Grey);
        ImGui::SameLine();
        ui::text2(tx("Nexus'un virüs taramasına bakılıyor…", "Reading Nexus' virus check…"));
        return;
    }
    ui::Tone tone = ui::Tone::Grey;
    const char* text = tx("Nexus'un virüs taraması okunamadı.", "Could not read Nexus' virus check.");
    switch (g_now.scan ? g_now.scan->says : mgr::NexusScan::Unknown) {
    case mgr::NexusScan::Clean:
        tone = ui::Tone::Green;
        text = tx("Nexus bu dosyayı virüse karşı taradı, bir şey bulmadı.", "Nexus checked this file for viruses and found nothing.");
        break;
    case mgr::NexusScan::Waiting:
        tone = ui::Tone::Orange;
        text = tx("Nexus bu dosyayı henüz virüse karşı taramadı.", "Nexus has not checked this file for viruses yet.");
        break;
    case mgr::NexusScan::Incomplete:
        tone = ui::Tone::Orange;
        text = tx("Nexus bu dosyayı virüse karşı tam tarayamadı; çok büyük olabilir.", "Nexus could not fully check this file for viruses; it may be too big for that.");
        break;
    case mgr::NexusScan::Quarantined:
        tone = ui::Tone::Red;
        text = tx("Nexus bu dosyayı karantinaya aldı: virüs taraması şüpheli bir şey buldu. Kurma; sayfasında başka bir sürüm var mı diye bak.",
            "Nexus has quarantined this file: its virus check found something suspicious. Do not install it; look for another version on its page.");
        break;
    case mgr::NexusScan::Unknown: break;
    }
    ui::dot(tone);
    ImGui::SameLine();
    ImGui::PushStyleColor(ImGuiCol_Text, ImGui::ColorConvertU32ToFloat4(tone == ui::Tone::Red ? ui::col::red : ui::col::text2));
    ImGui::TextUnformatted(text);
    ImGui::PopStyleColor();
}

// What the page of the mod lists, under its details. Only a hint: nothing here keeps the user from downloading.
void draw_needs(float w)
{
    if (g_now.needs_job.valid() && !done(g_now.needs_job)) {
        ui::text2(tx("Başka bir şey gerekiyor mu diye bakılıyor…", "Checking whether it needs anything else…"));
        return;
    }
    const std::wstring own = mgr::nexus_page(g_now.link.mod);
    if (!g_now.needs || !g_now.needs->list) {
        ui::text2(tx("Başka bir mod gerekip gerekmediği okunamadı. Sayfasındaki \"Requirements\" bölümüne bak.", "Could not read whether it needs other mods. See \"Requirements\" on its page."));
        if (ui::button(tx("Sayfayı aç", "Open page"))) {
            open_page(own);
        }
        return;
    }
    if (!g_now.rows) {
        auto have = installed_mods();
        const auto coop = mgr::coop_installed_version(*g.game_dir); // beside the game, not in the list
        if (coop.dll_time) {
            have.push_back({ "Seamless Co-op", coop.tag, 510 });
        }
        g_now.rows.emplace();
        for (const mgr::NexusNeed& n : *g_now.needs->list) {
            ui::need_glyphs(n.name);
            ui::need_glyphs(n.note);
            ui::need_glyphs(n.file);
            g_now.rows->push_back(judge(n, have));
        }
    }
    if (g_now.rows->empty()) {
        ui::text2(tx("Sayfasında gereken başka bir mod yazmıyor.", "Its page lists no other mods it needs."));
        return;
    }
    const float u = ImGui::GetFontSize() / 17.0f;
    ui::text2(tx("Sayfasında gerekli ya da önerilen olarak yazanlar:", "Its page lists these as needed or recommended:"));
    ImGui::SetNextWindowSizeConstraints(ImVec2(w, 0), ImVec2(w, 230 * u));
    ImGui::BeginChild("needs", ImVec2(w, 0), ImGuiChildFlags_AutoResizeY);
    const float inner = ImGui::GetContentRegionAvail().x - (ImGui::GetScrollMaxY() > 0 ? 6 * u : 0); // the buttons keep off the scroll bar
    const char* const go = tx("Sayfayı aç", "Open page");
    const float button_w = ImGui::CalcTextSize(go).x + 2 * ImGui::GetStyle().FramePadding.x;
    for (size_t i = 0; i < g_now.rows->size(); ++i) {
        const Need& n = (*g_now.rows)[i];
        ImGui::PushID((int)i);
        const float x = ImGui::GetCursorPosX(), y = ImGui::GetCursorPosY();
        ImGui::BeginGroup();
        ui::dot(n.tone);
        ImGui::SameLine();
        const float text_x = ImGui::GetCursorPosX(), text_w = inner - (text_x - x) - button_w - 12 * u;
        ImGui::BeginGroup();
        ui::text_clipped(n.what.name, text_w);
        ImGui::PushFont(ui::small_font());
        ImGui::PushTextWrapPos(text_x + text_w);
        if (!n.status.empty()) {
            ImGui::PushStyleColor(ImGuiCol_Text, ImGui::ColorConvertU32ToFloat4(n.tone == ui::Tone::Grey ? ui::col::text2 : ui::tone_color(n.tone)));
            ImGui::TextUnformatted(n.status.c_str());
            ImGui::PopStyleColor();
        }
        if (!n.what.file.empty()) {
            ui::text2((tx("Dosya: ", "File: ") + n.what.file).c_str());
        }
        if (!n.what.note.empty()) {
            ui::text2((quote_open() + n.what.note + quote_close()).c_str());
        }
        ImGui::PopTextWrapPos();
        ImGui::PopFont();
        ImGui::EndGroup();
        ImGui::EndGroup();
        const float below = ImGui::GetCursorPosY();
        if (!n.page.empty()) {
            ImGui::SetCursorPos(ImVec2(x + inner - button_w, y));
            if (ui::button(go)) {
                open_page(n.page);
            }
            ImGui::SetCursorPos(ImVec2(x, std::max(below, ImGui::GetCursorPosY())));
        }
        ImGui::PopID();
    }
    ImGui::EndChild();
}

} // namespace

// The downloads that stopped halfway, in the "Add mod" menu. True when one was clicked: the menu closes for its window.
bool draw_unfinished_downloads(float width)
{
    static std::vector<mgr::NexusPart> parts;
    static double looked = -10;
    static int seen = -2; // the last frame this was drawn: an opened menu looks at once
    if (ImGui::GetFrameCount() > seen + 1 || ImGui::GetTime() - looked > 3) {
        parts = mgr::nexus_parts(mgr::nexus_parts_dir());
        looked = ImGui::GetTime();
        for (const mgr::NexusPart& p : parts) {
            ui::need_glyphs(p.file.title);
        }
    }
    seen = ImGui::GetFrameCount();
    if (parts.empty()) {
        return false;
    }
    const float u = ImGui::GetFontSize() / 17.0f;
    ImGui::Separator();
    ImGui::PushFont(ui::small_font());
    ui::text2(tx("Yarım kalan indirmeler", "Unfinished downloads"));
    ImGui::PopFont();
    ImGui::PushStyleVar(ImGuiStyleVar_ItemSpacing, ImVec2(8 * u, 2 * u));
    bool clicked = false;
    const char* const drop = tx("Sil", "Delete");
    const float drop_w = ImGui::CalcTextSize(drop).x + 2 * ImGui::GetStyle().FramePadding.x;
    for (size_t i = 0; i < parts.size() && !clicked; ++i) {
        const mgr::NexusPart& p = parts[i];
        ImGui::PushID((int)i);
        const ImVec2 at = ImGui::GetCursorPos();
        clicked = draw_menu_row(p.file.title.empty() ? p.file.file_name : p.file.title, part_text(p.have, p.file.size), u8(wide(p.file.file_name)), width - drop_w - 8 * u);
        if (clicked) {
            g_waiting.push_front({ "eldenring", p.mod, p.id });
        }
        const float next = ImGui::GetCursorPosY(), h = next - at.y - ImGui::GetStyle().ItemSpacing.y;
        ImGui::SetCursorPos(ImVec2(at.x + width - drop_w, at.y + (h - ImGui::GetFrameHeight()) * 0.5f)); // on the menu's right edge
        const bool gone = ui::button(drop) && mgr::drop_nexus_part(p);
        ImGui::SetCursorPosY(next);
        ImGui::PopID();
        if (gone) {
            parts.erase(parts.begin() + i);
            break;
        }
    }
    ImGui::PopStyleVar();
    return clicked;
}

bool nexus_link(const std::wstring& url)
{
    if (!mgr::is_nxm(url)) {
        return true;
    }
    const auto link = mgr::parse_nxm(u8(url));
    if (!link) {
        g.message = tx("Nexus bağlantısı anlaşılamadı.", "The Nexus link could not be read.");
    } else if (link->game != "eldenring") {
        if (mgr::nxm_pass_on(url)) {
            return false;
        }
        g.message = tx("Bu bağlantı başka bir oyun için; Elden Mod Manager yalnızca Elden Ring modlarını kurar.", "This link is for another game; Elden Mod Manager only installs Elden Ring mods.");
    } else if (g_waiting.size() < 20) {
        g_waiting.push_back(*link);
    }
    return true;
}

void nexus_poll()
{
    std::erase_if(g_stopped, [](const std::future<void>& f) { return done(f); });
    if (g_check.valid() && g_check.wait_for(std::chrono::seconds(0)) == std::future_status::ready) {
        const std::string error = g_check.get();
        g_key_bad = true;
        if (!error.empty()) {
            g_key_status = error;
        } else if (key_file().empty() || !mgr::save_nexus_key(key_file(), g_try)) {
            g_key_status = tx("Anahtar kaydedilemedi.", "The key could not be saved.");
        } else {
            g_key_bad = false;
            g_has_key = 1;
            g_key_status = tx("Anahtar çalışıyor ve kaydedildi.", "The key works and is saved.");
        }
        SecureZeroMemory(g_try.data(), g_try.size());
        g_try.clear();
    }
    if (g_now.stage == Stage::None && !g_waiting.empty() && g.game_dir && !mods_busy() && !ImGui::IsPopupOpen("", ImGuiPopupFlags_AnyPopupId | ImGuiPopupFlags_AnyPopupLevel)) {
        g_now.link = g_waiting.front();
        g_waiting.pop_front();
        if (has_key()) {
            ask_nexus();
        } else {
            g_now.stage = Stage::NoKey;
        }
        ImGui::OpenPopup("nexus_download");
    }
    if (g_now.stage == Stage::Asking && done(g_now.job)) {
        g_now.job.get();
        g_now.error = g_now.work->error;
        g_now.stage = g_now.work->file ? Stage::Ready : Stage::Failed;
        if (g_now.work->file) {
            g_now.work->part = mgr::nexus_part(mgr::nexus_parts_dir(), g_now.link.mod, g_now.link.file, *g_now.work->file);
        } else {
            for (const mgr::NexusPart& p : mgr::nexus_parts(mgr::nexus_parts_dir())) {
                if (p.mod == g_now.link.mod && p.id == g_now.link.file) {
                    g_now.work->part = p;
                }
            }
        }
    } else if (g_now.stage == Stage::Downloading && done(g_now.job) && (!g_now.work->error.empty() || (!g.running && !mods_busy()))) { // else the window waits
        g_now.job.get();
        g_now.error = g_now.work->error;
        if (!g_now.error.empty()) {
            g_now.stage = Stage::Failed;
            g_now.work->part = mgr::nexus_part(mgr::nexus_parts_dir(), g_now.link.mod, g_now.link.file, *g_now.work->file);
        } else {
            const Work& w = *g_now.work;
            install_nexus_file(w.to, g_now.link.mod, w.file->version);
            close_download();
        }
    }
}

void draw_nexus_dialog()
{
    ImGui::SetNextWindowPos(ImGui::GetMainViewport()->GetCenter(), ImGuiCond_Always, ImVec2(0.5f, 0.5f)); // its height changes with the step
    ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ui::dialog_padding());
    if (ImGui::BeginPopupModal("nexus_download", nullptr, ImGuiWindowFlags_AlwaysAutoResize | ImGuiWindowFlags_NoTitleBar)) {
        const float w = ImGui::GetFontSize() * 30, left = ImGui::GetCursorPosX();
        ui::title(tx("Nexus'tan indir", "Download from Nexus"), left + w);
        ImGui::PushTextWrapPos(left + w);
        ImGui::Dummy(ImVec2(w, 0));
        const mgr::NexusFile* file = g_now.work && (g_now.stage == Stage::Ready || g_now.stage == Stage::Downloading) ? &*g_now.work->file : nullptr;
        if (file) {
            ImGui::TextUnformatted((file->title.empty() ? file->file_name : file->title).c_str());
            std::string line = file->version.empty() ? "" : tx("Sürüm ", "Version ") + file->version;
            line += file->size ? (line.empty() ? "" : "  ·  ") + mgr::size_text(file->size) : "";
            ui::text2(line.c_str());
            draw_scan();
        }
        const uint64_t kept = g_now.work && g_now.stage != Stage::Downloading ? g_now.work->part.have : 0;
        bool close = g_now.stage == Stage::None;
        const char* cancel = tx("Vazgeç", "Cancel");
        switch (g_now.stage) {
        case Stage::NoKey:
            ImGui::TextUnformatted(tx("Nexus'tan doğrudan indirmek için önce kendi API anahtarını girmen gerekiyor. Ayarlar'daki Nexus Mods bölümünden ekle, sonra sitede düğmeye yeniden bas.",
                "To download straight from Nexus, first enter your own API key. Add it under Nexus Mods in Settings, then press the button on the site again."));
            break;
        case Stage::Asking:
            ui::text2(tx("Dosya bilgisi alınıyor…", "Getting the file's details…"));
            break;
        case Stage::Ready:
            ImGui::Dummy(ImVec2(0, 2));
            draw_needs(w);
            if (ImGui::GetTime() - g_now.space_at > 1) {
                g_now.space_at = ImGui::GetTime();
                g_now.space = mgr::download_space_error(mgr::install_temp_root(), *g.game_dir, file->size, kept, g_now.space_sure);
            }
            if (kept) {
                ImGui::TextUnformatted((mgr::size_text(kept) + tx(" daha önce indi; oradan devam eder.", " of it is here from before; the download goes on from there.")).c_str());
            }
            if (!g_now.space.empty()) {
                ImGui::PushStyleColor(ImGuiCol_Text, ImGui::ColorConvertU32ToFloat4(g_now.space_sure ? ui::col::red : ui::col::orange));
                ImGui::TextUnformatted(g_now.space.c_str());
                ImGui::PopStyleColor();
            }
            if (g.running) {
                ui::text2(tx("Oyun açıkken mod kurulamaz; önce oyunu kapat.", "Mods cannot be installed while the game is running; close it first."));
            }
            break;
        case Stage::Downloading: {
            const uint64_t got = g_now.work->progress.bytes;
            ui::progress_bar(file->size ? std::min(1.0f, (float)((double)got / (double)file->size)) : 0.0f);
            ui::text2(part_text(got, file->size).c_str());
            if (g_now.work->progress.lost) {
                ImGui::PushStyleColor(ImGuiCol_Text, ImGui::ColorConvertU32ToFloat4(ui::col::orange));
                ImGui::TextUnformatted(tx("Bağlantı koptu. Kendiliğinden yeniden deneniyor…", "The connection was lost. Trying again by itself…"));
                ImGui::PopStyleColor();
            } else if (file->size >= mgr::k_nexus_part_kept) {
                ui::text2(got < mgr::k_nexus_part_kept ? tx("Şimdi durdurursan bir dahaki sefere baştan başlar.", "If you stop now, it starts over next time.")
                                                       : tx("Durdurursan bir hafta boyunca \"Mod ekle\"den devam edebilirsin.", "If you stop, you can go on from \"Add mod\" for a week."));
            }
            cancel = tx("Durdur", "Stop");
            if (g.running) {
                ui::text2(tx("Oyun kapanınca kurulacak.", "It will be installed when the game is closed."));
            }
            break;
        }
        case Stage::Failed:
            ImGui::PushStyleColor(ImGuiCol_Text, ImGui::ColorConvertU32ToFloat4(ui::col::red));
            ImGui::TextUnformatted(quarantined() ? tx("Nexus bu dosyayı karantinaya aldı: virüs taraması şüpheli bir şey buldu. Bu yüzden indirilemiyor.", "Nexus has quarantined this file: its virus check found something suspicious. That is why it cannot be downloaded.")
                                                 : g_now.error.c_str());
            ImGui::PopStyleColor();
            if (kept) {
                ui::text2((tx("İnen kısım duruyor (", "What has arrived is kept (") + part_text(kept, g_now.work->part.file.size) + tx("); indirme oradan devam eder.", "); the download goes on from there.")).c_str());
            }
            cancel = tx("Kapat", "Close");
            break;
        case Stage::None: break;
        }
        ImGui::PopTextWrapPos();
        ImGui::Dummy(ImVec2(0, 4));
        if (g_now.stage == Stage::NoKey) {
            if (ui::primary_button(tx("Ayarlar'ı aç", "Open Settings"))) {
                g.tab = TabSettings;
                g_show_card = 6;
                close = true;
            }
            ImGui::SameLine();
        } else if (g_now.stage == Stage::Ready) {
            const bool can = !g.running && !(g_now.space_sure && !g_now.space.empty());
            if (quarantined() ? ui::danger_button(tx("Yine de indir", "Download anyway"), can)
                              : ui::primary_button(kept ? tx("Devam et ve kur", "Continue and install") : tx("İndir ve kur", "Download and install"), can)) {
                start_download();
            }
            ImGui::SameLine();
        } else if (g_now.stage == Stage::Failed) {
            if (g_now.work && g_now.work->file) { // the download itself broke off
                if (ui::primary_button(kept ? tx("Devam et", "Continue") : tx("Yeniden dene", "Try again"))) {
                    start_download();
                }
                ImGui::SameLine();
            }
            if (ui::button(tx("Modun sayfasını aç", "Open the mod's page"))) { // its button gives a new link
                open_page(mgr::nexus_page(g_now.link.mod, true));
            }
            ImGui::SameLine();
        }
        if (ui::cancel_button(cancel) || close) {
            close_download();
            ImGui::CloseCurrentPopup();
        }
        ImGui::EndPopup();
    }
    ImGui::PopStyleVar();
}

void nexus_shutdown()
{
    if (g_running) {
        g_running->progress.cancel = true;
    }
    close_download();
    g_stopped.clear();
}

void draw_settings_nexus()
{
    static char typed[640];
    if (g_show_card > 0) {
        --g_show_card;
        ImGui::SetScrollHereY(0.0f);
    }
    begin_setting("set_nexus", "Nexus Mods",
        tx("Sitedeki \"Mod Manager Download\" düğmesiyle modu doğrudan buraya indirmek için kendi API anahtarını gir. Anahtar bu bilgisayarda şifreli saklanır ve yalnızca Nexus'a gönderilir. Sürüm kontrolü anahtarsız da çalışır.",
            "Enter your own API key to download mods straight into this program with the \"Mod Manager Download\" button on the site. The key is stored encrypted on this computer and is only sent to Nexus. Version checks work without it."));
    const bool busy = g_check.valid();
    if (has_key()) {
        ImGui::AlignTextToFramePadding();
        ImGui::TextUnformatted(tx("API anahtarı kayıtlı.", "An API key is saved."));
        ImGui::SameLine();
        if (ui::button(tx("Anahtarı sil", "Delete key"))) {
            if (mgr::save_nexus_key(key_file(), "")) {
                g_has_key = 0;
                g_key_status = tx("Anahtar silindi.", "The key was deleted.");
                g_key_bad = false;
            }
        }
    } else {
        // The page lists a key for every program registered with Nexus; the one to copy is below them all.
        const char* const steps[] = {
            tx("1.  \"Anahtar sayfasını aç\"a bas ve Nexus'a giriş yap.", "1.  Press \"Open the key page\" and sign in to Nexus."),
            tx("2.  Listedeki programları atla: o anahtarlar başka uygulamalar için.", "2.  Skip the programs in the list: those keys are for other apps."),
            tx("3.  Sayfanın en altına in. Sana gereken \"Personal API Key\". Orada anahtar yoksa bir tane oluştur.", "3.  Scroll to the very bottom. The one you need is \"Personal API Key\". If there is no key yet, create one there."),
            tx("4.  Anahtarı kopyala, aşağıya yapıştır ve Kaydet'e bas.", "4.  Copy the key, paste it below and press Save."),
        };
        ImGui::PushTextWrapPos(0);
        for (const char* const step : steps) {
            ImGui::TextUnformatted(step);
        }
        ImGui::PopTextWrapPos();
        ImGui::Spacing();
        ImGui::SetNextItemWidth(std::min(ImGui::GetContentRegionAvail().x, ImGui::GetFontSize() * 26));
        const bool enter = ImGui::InputTextWithHint("##nexus_key", tx("Kişisel API anahtarı", "Personal API key"), typed, sizeof(typed), ImGuiInputTextFlags_Password | ImGuiInputTextFlags_EnterReturnsTrue);
        if ((ui::button(tx("Kaydet", "Save"), typed[0] && !busy) || enter) && typed[0] && !busy) {
            g_try = typed;
            g_try.erase(0, std::min(g_try.find_first_not_of(" \t\r\n"), g_try.size()));
            g_try.erase(g_try.find_last_not_of(" \t\r\n") + 1);
            SecureZeroMemory(typed, sizeof(typed));
            g_key_status = tx("Kontrol ediliyor…", "Checking…");
            g_key_bad = false;
            g_check = std::async(std::launch::async, [key = g_try] { return mgr::check_nexus_key(key); });
        }
        ImGui::SameLine();
        if (ui::button(tx("Anahtar sayfasını aç", "Open the key page"))) {
            open_page(L"https://www.nexusmods.com/settings/api-keys");
        }
    }
    static int ours = -1;
    static double looked = -10;
    if (ours < 0 || ImGui::GetTime() - looked > 2) { // another program can take the links at any time
        ours = mgr::nxm_is_ours();
        looked = ImGui::GetTime();
    }
    const bool on = ours != 1; // what a click asks for
    if (!g_key_status.empty()) {
        ImGui::PushStyleColor(ImGuiCol_Text, ImGui::ColorConvertU32ToFloat4(g_key_bad ? ui::col::red : ui::col::text2));
        ImGui::TextWrapped("%s", g_key_status.c_str());
        ImGui::PopStyleColor();
    }
    bool turn_on = false;
    if (has_key()) { // the key alone does nothing: the site's button has to open this program
        ImGui::PushStyleColor(ImGuiCol_Text, ImGui::ColorConvertU32ToFloat4(on ? ui::col::orange : ui::col::text2));
        ImGui::TextWrapped("%s", on ? tx("Bir adım kaldı: Nexus'taki \"Mod Manager Download\" düğmesi henüz bu programı açmıyor.", "One step left: the \"Mod Manager Download\" button on Nexus does not open this program yet.")
                                    : tx("Her şey hazır: bir modun sayfasında \"Mod Manager Download\" düğmesine bas, indirme burada açılır.", "All set: press \"Mod Manager Download\" on a mod's page and the download opens here."));
        ImGui::PopStyleColor();
        turn_on = on && ui::button(tx("Bağlantıları etkinleştir", "Turn on the links"));
    }
    ImGui::Spacing();
    if (ui::toggle("nexus_links", !on) || turn_on) {
        const bool ok = on ? mgr::nxm_take() : mgr::nxm_give_back();
        ours = mgr::nxm_is_ours();
        g.message = !ok ? tx("Windows ayarı değiştirilemedi.", "Could not change the Windows setting.")
            : on ? tx("\"Mod Manager Download\" bağlantıları artık burada açılıyor.", "\"Mod Manager Download\" links now open here.")
                 : tx("Bağlantılar önceki programa geri verildi.", "The links went back to the program that had them before.");
    }
    ImGui::SameLine();
    ImGui::AlignTextToFramePadding();
    ImGui::PushTextWrapPos(0);
    ImGui::TextUnformatted(tx("\"Mod Manager Download\" bağlantılarını bu programla aç", "Open \"Mod Manager Download\" links with this program"));
    ImGui::PopTextWrapPos();
    ui::text2(tx("Başka bir mod yöneticisi bu bağlantıları kullanıyorsa hatırlanır; kapatınca ona geri verilir. Diğer oyunların bağlantıları ona iletilir.",
        "If another mod manager has these links now, it is remembered and gets them back when you turn this off. Links for other games are passed on to it."));
    ui::end_card();
}
