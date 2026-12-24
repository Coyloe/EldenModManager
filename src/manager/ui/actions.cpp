#include "manager/core/coop_update.h"
#include "manager/core/originals.h"
#include "manager/core/previous.h"
#include "manager/core/regulation.h"
#include "manager/core/randomizer.h"
#include "manager/core/report.h"
#include "manager/core/update_risk.h"
#include "manager/core/updates.h"
// Install mods (picker, drag-and-drop), loader install, game launch, mods\ folder, log tab, drop overlay, modals.
#include "manager/lang.h"
#include "manager/core/coop.h"
#include "app_state.h"
#include "host.h"
#include "theme.h"
#include "unroll.h"
#include "integrity.h" // build-time fingerprints of dinput8.dll and eac_off_stub.exe

#include <atomic>
#include <chrono>
#include <cmath>
#include <fstream>
#include <memory>
#include <mutex>
#include <thread>
#include <imgui.h>
#include <shellapi.h>
#include <shlobj.h>
#include <shobjidl.h>

namespace {

bool g_ask_foreign = false; // the loader card asks; the modal lives in the main window's ID stack

void install_loader()
{
    if (std::string bad = mgr::fingerprint_problem(g.exe_dir / L"dinput8.dll", k_loader_sha256); !bad.empty()) {
        g.message = bad; // nothing is copied into the game folder
        return;
    }
    const fs::path dll = *g.game_dir / L"dinput8.dll";
    if (g.loader == mgr::LoaderState::Foreign) { // keep the other mod's file
        std::error_code ec;
        fs::path kept = fs::path(dll) += L".bak";
        for (int n = 2; fs::exists(kept, ec); ++n) { // an earlier .bak is not written over
            kept = fs::path(dll) += L".bak" + std::to_wstring(n);
        }
        fs::copy_file(dll, kept, ec);
        if (ec) {
            g.message = tx("Diğer dinput8.dll yedeklenemedi; loader kurulmadı.", "Could not back up the other dinput8.dll; the loader was not installed.");
            return;
        }
    }
    g.message = mgr::install_loader(*g.game_dir, g.exe_dir / L"dinput8.dll") ? tx("Loader kuruldu.", "Loader installed.") : tx("Loader kurulamadı (dosya kilitli veya yazma izni yok).", "Could not install the loader (file locked or no write permission).");
    g.loader = mgr::loader_state(*g.game_dir, g.bundled_version);
}

void center_popup()
{
    ImGui::SetNextWindowPos(ImGui::GetMainViewport()->GetCenter(), ImGuiCond_Appearing, ImVec2(0.5f, 0.5f));
}

void popup_title(const std::string& text)
{
    ImGui::PushFont(ui::title_font());
    const bool wrap = ui::push_dialog_wrap(); // mod names can be long
    ImGui::TextUnformatted(text.c_str());
    if (wrap) {
        ImGui::PopTextWrapPos();
    }
    ImGui::PopFont();
}

// Installs run on a worker thread: unpacking a big archive used to freeze the window until it was done.
struct InstallItem {
    fs::path path;
    bool ready = false; // plan already made (an overwrite the user confirmed)
    mgr::InstallPlan plan;
    std::set<size_t> options; // chosen from plan.options
    int nexus_mod = 0;        // downloaded by nexus_view.cpp: what Nexus says it is
    std::string nexus_version;
    bool downloaded = false;  // the file is ours to delete
    bool save_only = false;   // the user wants a character: mods in the package are left alone
};
struct InstallDone {
    fs::path path;
    bool downloaded = false;
    mgr::InstallPlan plan;
    std::string text;
    int state = 0; // 0 refused, 1 installed, 2 failed, 3 asks before overwriting, 4 asks which option
};
struct InstallJob {
    std::vector<InstallItem> items;
    fs::path game, previews, originals;
    std::atomic<size_t> done{ 0 };
    std::atomic<bool> finished{ false };
    std::mutex m;
    std::string current;
    std::chrono::steady_clock::time_point item_start;
    std::vector<InstallDone> results;
    std::thread th;
    ~InstallJob()
    {
        if (th.joinable()) {
            th.join();
        }
    }
};
std::unique_ptr<InstallJob> g_job;
std::vector<InstallItem> g_queue;
std::string g_report;
float g_install_vis = 0, g_install_frac = 0;
bool g_celebrate = false; // the last job installed something
std::string g_install_label, g_install_count;

void install_worker(InstallJob* j)
{
    for (auto& it : j->items) {
        {
            std::lock_guard<std::mutex> lock(j->m);
            j->current = it.ready ? it.plan.name : u8(it.path.filename().native());
            j->item_start = std::chrono::steady_clock::now();
        }
        InstallDone d;
        d.path = it.path;
        d.plan = it.ready ? it.plan : it.options.empty() ? mgr::plan_install(j->game, it.path) : mgr::choose_options(j->game, it.plan, it.options);
        d.downloaded = it.downloaded;
        if (it.save_only) {
            mgr::keep_only_saves(d.plan);
        }
        if (it.nexus_mod) {
            d.plan.nexus_mod = it.nexus_mod;
            d.plan.nexus_version = it.nexus_version;
        }
        if (!d.plan.originals.empty()) { // the game's own files of other versions: nothing is installed
            const mgr::OriginalsAdded kept = mgr::add_originals(j->originals, d.plan.originals);
            mgr::discard_install(d.plan);
            d.text = !kept.error.empty() ? kept.error + " "
                : std::to_string(kept.added + kept.known) + tx_n(kept.added + kept.known, " orijinal oyun dosyası saklandı. ", " original game file is kept. ", " original game files are kept. ")
                    + tx("Eski sürüm için yapılmış modlar artık \"Modları birleştir\" ile güncellenir. ", "\"Combine mods\" can now bring mods made for older versions up to date. ");
        } else if (!d.plan.error.empty()) {
            d.text = u8(it.path.filename().native()) + ": " + d.plan.error + " ";
        } else if (!d.plan.options.empty()) {
            d.state = 4;
        } else if ((d.plan.exists || !d.plan.programs.empty() || d.plan.own_regulation || !d.plan.clash_mods.empty()) && !it.ready) {
            d.state = 3;
        } else {
            d.state = mgr::run_install(j->game, d.plan, j->previews) ? 1 : 2;
        }
        const bool shown = d.state == 0 && d.plan.unknown && d.plan.saves.empty(); // the user may want to look into it
        if (d.downloaded && !shown && (d.state < 3 || !d.plan.temp.empty())) { // unpacked or done with; else the next start clears it
            std::error_code ec;
            fs::remove(d.path, ec);
        }
        {
            std::lock_guard<std::mutex> lock(j->m);
            j->results.push_back(std::move(d));
        }
        ++j->done;
    }
    j->finished = true;
}

void kick_install()
{
    if (g_job || g_queue.empty() || !g.game_dir) {
        return;
    }
    g_job = std::make_unique<InstallJob>();
    g_job->items = std::move(g_queue);
    g_queue.clear();
    g_job->game = *g.game_dir;
    g_job->previews = g.previews_dir;
    g_job->originals = g.originals_dir;
    g_install_frac = 0;
    g_job->th = std::thread(install_worker, g_job.get());
}

void queue_install(std::vector<InstallItem> items)
{
    for (auto& it : items) {
        g_queue.push_back(std::move(it));
    }
    kick_install();
}

// Called before the rescan: g.mods still holds what was there until now.
void note_versions(const mgr::InstallPlan& p)
{
    const auto one = [&](mgr::ModKind kind, const std::string& name) {
        const auto old = std::find_if(g.mods.begin(), g.mods.end(), [&](const mgr::ModEntry& m) { return m.kind == kind && m.name == name; });
        if (old != g.mods.end()) {
            const std::string was = mod_version(*old);
            const auto kept = mgr::previous_version(*g.game_dir, kind, name);
            if (kept && kept->version.empty() && !was.empty() && !(p.nexus_mod && mgr::same_version(was, p.nexus_version))) {
                mgr::set_previous_version(*g.game_dir, kind, name, was);
            }
        }
        updates_installed(kind, name, p.nexus_mod, p.nexus_version);
    };
    one(p.kind, p.name);
    if (!p.files_name.empty()) {
        one(mgr::ModKind::Files, p.files_name);
    }
}

void poll_install()
{
    if (!g_job || !g_job->finished) {
        return;
    }
    g_job->th.join();
    bool rescan_other = false;
    g_celebrate = false;
    for (auto& d : g_job->results) {
        const auto& p = d.plan;
        g_celebrate = g_celebrate || d.state == 1;
        if (d.state == 0 && !p.saves.empty()) {
            g.imports.push_back({ p.saves, p }); // not a mod, but a character can be taken from it
        } else if (d.state == 0 && p.unknown) {
            g.unknown.push_back({ d.path, p, d.downloaded }); // explained in a window
        } else if (d.state == 0) {
            g_report += d.text;
        } else if (d.state == 3) {
            g.pending.push_back(p); // asked in a modal
        } else if (d.state == 4) {
            g.choosing.push_back({ d.path, p });
        } else if (d.state == 1 && p.game_folder) { // programs and proxy DLLs live beside eldenring.exe: that tab lists them
            g_report += p.name + tx(" oyun klasörüne kuruldu (Harici Modlar sekmesinde). ", " was installed into the game folder (see the External Mods tab). ");
            g.tab = TabOther;
            rescan_other = true;
        } else {
            const std::string name = p.files_name.empty() ? p.name : p.name + tx(" ve ", " and ") + p.files_name;
            g_report += d.state == 1 ? name + tx(" kuruldu. ", " installed. ") : p.name + tx(" kurulamadı (dosya kilitli veya yazma izni yok). ", " could not be installed (file locked or no write permission). ");
            if (d.state == 1) {
                note_versions(p);
                g_report += p.note.empty() ? "" : p.note + " ";
                if (!p.made_for.empty()) {
                    g_report += tx("Oyun verisi ", "It was made for game data ") + data_version_name(p.made_for) + tx(" için yapılmış: \"Modları birleştir\" ile güncelle. ", ": bring it up to date with \"Combine mods\". ");
                }
            }
            if (d.state == 1 && p.randomizer) { // the program is opened from its details: show them
                g.tab = TabMods;
                g.selected = p.name;
                g.selected_kind = p.kind;
                if (mgr::randomizer_run_id(*g.game_dir / L"mods" / wide(p.name)).empty()) {
                    g_report += tx("Programı ayrıntılarından aç ve karıştır; sonucu kendiliğinden yüklenir. ", "Open its program from its details and randomize; the result is loaded by itself. ");
                }
            }
            if (d.state == 1 && !p.skipped.empty()) {
                std::string names;
                for (size_t i = 0; i < p.skipped.size() && i < 4; ++i) {
                    names += (i ? ", " : "") + p.skipped[i];
                }
                g_report += tx("Pakette olup kullanılmayanlar: ", "In the package but not used: ") + names + (p.skipped.size() > 4 ? "… " : ". ");
            }
        }
    }
    g_job.reset();
    if (rescan_other) {
        rescan_external();
    }
    rescan_mods();
    kick_install();
    if (!g_job) {
        g.message = g_report;
        g_report.clear();
    }
}

} // namespace

std::vector<fs::path> pick_paths(bool folders, const wchar_t* title, bool saves)
{
    std::vector<fs::path> out;
    IFileOpenDialog* dlg = nullptr;
    if (FAILED(CoCreateInstance(CLSID_FileOpenDialog, nullptr, CLSCTX_ALL, IID_PPV_ARGS(&dlg)))) {
        return out;
    }
    DWORD opts = 0;
    dlg->GetOptions(&opts);
    dlg->SetOptions(opts | (saves ? 0 : FOS_ALLOWMULTISELECT) | (folders ? FOS_PICKFOLDERS : 0));
    dlg->SetTitle(title);
    if (!folders) {
        const COMDLG_FILTERSPEC mods[] = { { L"Mod (.dll, .exe, .zip, .7z, .rar, .bin)", L"*.dll;*.exe;*.zip;*.7z;*.rar;*.bin;*.sl2;*.co2" } };
        const COMDLG_FILTERSPEC save_files[] = { { tx(L"Kayıt dosyası ya da arşivi (.sl2, .co2, .zip, .7z, .rar)", L"Save file or its archive (.sl2, .co2, .zip, .7z, .rar)"), L"*.sl2;*.co2;*.zip;*.7z;*.rar" } };
        dlg->SetFileTypes(1, saves ? save_files : mods);
    }
    IShellItemArray* items = nullptr;
    if (SUCCEEDED(dlg->Show(g.hwnd)) && SUCCEEDED(dlg->GetResults(&items))) {
        DWORD n = 0;
        items->GetCount(&n);
        for (DWORD i = 0; i < n; ++i) {
            IShellItem* item = nullptr;
            PWSTR path = nullptr;
            if (SUCCEEDED(items->GetItemAt(i, &item)) && SUCCEEDED(item->GetDisplayName(SIGDN_FILESYSPATH, &path))) {
                out.emplace_back(path);
                CoTaskMemFree(path);
            }
            if (item) {
                item->Release();
            }
        }
        items->Release();
    }
    dlg->Release();
    return out;
}

static void install_items(std::vector<InstallItem> items)
{
    if (!g.game_dir) {
        g.message = tx("Önce oyun klasörünü seç.", "Choose the game folder first.");
        return;
    }
    if (g.running) {
        g.message = tx("Oyun açıkken mod kurulamaz.", "Mods cannot be installed while the game is running.");
        return;
    }
    if (mod_restore_running()) {
        g.message = tx("Mod yedeği geri yüklenirken mod kurulamaz.", "Mods cannot be installed while a mod backup is being restored.");
        return;
    }
    if (!items[0].save_only) {
        g.tab = TabMods; // a game-folder install switches to "Harici Modlar" when it finishes
    }
    queue_install(std::move(items));
}

static void add_paths(const std::vector<fs::path>& paths, bool save_only)
{
    std::vector<InstallItem> items;
    for (const auto& path : paths) {
        if (is_save_file(path)) { // no mod: its characters are offered
            g.imports.push_back({ { path }, {} });
            continue;
        }
        items.push_back({ path, false, {}, {} });
        items.back().save_only = save_only;
    }
    if (!items.empty()) {
        install_items(std::move(items));
    }
}

void install_paths(const std::vector<fs::path>& paths) { add_paths(paths, false); }
void import_paths(const std::vector<fs::path>& paths) { add_paths(paths, true); }

void install_nexus_file(const fs::path& file, int mod, const std::string& version)
{
    install_items({ { file, false, {}, {}, mod, version, true } });
}

void draw_install_progress()
{
    poll_install();
    const float dt = ImGui::GetIO().DeltaTime;
    static bool was_on = false;
    static double done_at = -10;
    const double clock = ImGui::GetTime();
    if (was_on && !g_job) {
        done_at = g_celebrate ? clock : -10; // finished: the card stays a moment and celebrates
    }
    was_on = g_job != nullptr;
    const float done_age = ui::animations ? (float)(clock - done_at) : 99.0f;
    const bool celebrating = !g_job && done_age < 1.25f;
    const bool on = g_job != nullptr || celebrating;
    float sub = 0;
    if (g_job) {
        std::lock_guard<std::mutex> lock(g_job->m);
        g_install_label = g_job->current;
        const float el = std::chrono::duration<float>(std::chrono::steady_clock::now() - g_job->item_start).count();
        sub = 0.9f * (1.0f - std::exp(-el / 2.5f)); // unpacking has no exact total: creeps toward the end of this item
        const size_t n = g_job->items.size(), d = g_job->done;
        g_install_count = std::to_string(std::min(d + 1, n)) + " / " + std::to_string(n);
        const float target = (d + sub) / (float)n;
        g_install_frac += (std::max(target, g_install_frac) - g_install_frac) * std::min(1.0f, dt * 8.0f);
    } else {
        g_install_frac += (1.0f - g_install_frac) * std::min(1.0f, dt * 12.0f);
    }
    g_install_vis += ((on ? 1.0f : 0.0f) - g_install_vis) * std::min(1.0f, dt * (on ? 14.0f : 7.0f));
    if (g_install_vis < 0.01f) {
        return;
    }
    const float u = ImGui::GetFontSize() / 17.0f;
    const ImVec2 disp = ImGui::GetIO().DisplaySize;
    const float w = 420 * u, h = 100 * u;
    const float rise = (1.0f - g_install_vis) * 14 * u;
    const ImVec2 p0((disp.x - w) * 0.5f, disp.y - 150 * u + rise), p1(p0.x + w, p0.y + h);
    ImDrawList* dl = ImGui::GetForegroundDrawList();
    const float a = g_install_vis;
    ui::glow(dl, p0, p1, ui::col::accent, 0.35f * a, 0);
    ui::frame_box(dl, p0, p1, a, 0.6f);
    const float pad = 20 * u;
    ImFont* tf = ui::title_font();
    dl->AddText(tf, tf->FontSize * 0.8f, ImVec2(p0.x + pad, p0.y + 12 * u), ui::with_alpha(celebrating ? ui::col::accent_hot : ui::col::text, a),
        celebrating ? tx("Kuruldu", "Installed") : tx("Kuruluyor…", "Installing…"));
    if (celebrating) { // a ring spreads from a check mark that draws itself in
        const ImVec2 c(p1.x - pad - 10 * u, p0.y + 28 * u);
        const float t = std::clamp(done_age / 0.55f, 0.0f, 1.0f), out = 1.0f - std::pow(1.0f - t, 3.0f);
        dl->AddCircle(c, 10 * u + 22 * u * out, ui::with_alpha(ui::col::accent_hot, 0.8f * (1 - t)), 32, std::max(1.0f, 2 * u * (1 - t)));
        const float k = std::clamp(done_age / 0.28f, 0.0f, 1.0f);
        const ImVec2 a0(c.x - 7 * u, c.y), a1(c.x - 2 * u, c.y + 5 * u), a2(c.x + 8 * u, c.y - 6 * u);
        const float s1 = std::min(k * 2, 1.0f), s2 = std::max(k * 2 - 1, 0.0f);
        const ImVec2 m1(a0.x + (a1.x - a0.x) * s1, a0.y + (a1.y - a0.y) * s1), m2(a1.x + (a2.x - a1.x) * s2, a1.y + (a2.y - a1.y) * s2);
        dl->AddLine(a0, m1, ui::with_alpha(ui::col::accent_hot, a), 2.4f * u);
        if (s2 > 0) {
            dl->AddLine(a1, m2, ui::with_alpha(ui::col::accent_hot, a), 2.4f * u);
        }
        ui::glow(dl, p0, p1, ui::col::accent_hot, 0.5f * (1 - t), 0); // one swell of light round the card
    } else {
        const ImVec2 cs = ImGui::CalcTextSize(g_install_count.c_str());
        dl->AddText(ImVec2(p1.x - pad - cs.x, p0.y + 16 * u), ui::with_alpha(ui::col::text2, a), g_install_count.c_str());
    }
    // The mod's name, cut to the card's width.
    std::string kept = g_install_label, name = kept;
    while (!kept.empty() && ImGui::CalcTextSize(name.c_str()).x > w - 2 * pad) {
        while (kept.size() > 1 && (kept.back() & 0xC0) == 0x80) { // a whole letter at a time, not one of its bytes
            kept.pop_back();
        }
        kept.pop_back();
        name = kept + "…";
    }
    dl->AddText(ImVec2(p0.x + pad, p0.y + 44 * u), ui::with_alpha(ui::col::text2, a),
        celebrating ? (g_install_count.find('/') == std::string::npos ? std::string(tx("Hazır", "Ready")) : g_install_count.substr(g_install_count.find('/') + 2) + tx_n((size_t)atoi(g_install_count.substr(g_install_count.find('/') + 2).c_str()), " mod hazır", " mod ready", " mods ready")).c_str() : name.c_str());
    // Bar: a gold fill with a slow light travelling across it, so it never looks stuck.
    const float bh = 6 * u, by = p1.y - pad + 2 * u - bh;
    const ImVec2 b0(p0.x + pad, by), b1(p1.x - pad, by + bh);
    dl->AddRectFilled(b0, b1, ui::with_alpha(ui::col::frame, 0.28f * a));
    const float fx = b0.x + (b1.x - b0.x) * std::clamp(g_install_frac, 0.0f, 1.0f);
    if (fx - b0.x > bh) {
        ui::gradient_rect(dl, b0, ImVec2(fx, b1.y), ui::with_alpha(ui::col::accent_hot, a), ui::with_alpha(ui::col::accent_press, a), 0);
        dl->PushClipRect(b0, ImVec2(fx, b1.y), true);
        const float t = std::fmod((float)ImGui::GetTime() * 0.7f, 1.6f) - 0.3f;
        const float sx = b0.x + (fx - b0.x) * t, sw = 46 * u;
        const ImU32 clear = IM_COL32(255, 244, 205, 0), lit = ui::with_alpha(IM_COL32(255, 244, 205, 255), 0.55f * a);
        dl->AddRectFilledMultiColor(ImVec2(sx - sw, b0.y), ImVec2(sx, b1.y), clear, lit, lit, clear);
        dl->AddRectFilledMultiColor(ImVec2(sx, b0.y), ImVec2(sx + sw, b1.y), lit, clear, clear, lit);
        dl->PopClipRect();
    }
}

void open_mods_folder()
{
    const fs::path mods = *g.game_dir / L"mods";
    std::error_code ec;
    fs::create_directories(mods, ec);
    ShellExecuteW(g.hwnd, L"open", mods.c_str(), nullptr, nullptr, SW_SHOWNORMAL);
}

// "Oyunu Başlat" waits for Steam when it is closed (the game cannot start without it) and reports a game that quits
// within seconds instead of failing silently (spec/SPEC-delta-v4.md §0).
namespace {
enum class Launch { Idle, Preparing, WaitSteam, Started } g_launch = Launch::Idle;
double g_launch_at = 0;
bool g_launch_coop = false; // this launch goes through Seamless Co-op's launcher
HANDLE g_launch_process = nullptr;
std::string g_backup_note;
constexpr double k_steam_timeout = 240, k_steam_fallback = 40, k_steam_settle = 3, k_early_exit = 15, k_game_wait = 90;

// ImGui's clock stands still while the window is minimized; a launch goes on.
double clock_now()
{
    return std::chrono::duration<double>(std::chrono::steady_clock::now().time_since_epoch()).count();
}

// How long an ended process had run, in seconds.
double lifetime(HANDLE process)
{
    FILETIME born {}, died {}, a, b;
    GetProcessTimes(process, &born, &died, &a, &b);
    const auto t = [](const FILETIME& f) { return (double)(((uint64_t)f.dwHighDateTime << 32) | f.dwLowDateTime) / 1e7; };
    return t(died) - t(born);
}

void set_message(const std::string& m)
{
    g.message = g_backup_note.empty() ? m : m + "  " + g_backup_note;
}

// "Oyun açılınca" in "Ayarlar", once the game is known to be up.
void leave_for_game()
{
    if (crash_hunt_active()) { // the hunt asks about the round when the game closes: the window stays
        return;
    }
    if (g.after_launch == 3) {
        host_to_tray();
    } else if (g.after_launch == 1) {
        ShowWindow(g.hwnd, SW_MINIMIZE);
    } else if (g.after_launch == 2 && g_backup_note.empty()) { // a failed backup's warning must stay readable
        PostMessageW(g.hwnd, WM_CLOSE, 0, 0); // like the title bar's X, so cleanup runs
    }
}

// A short trace of every launch attempt (%APPDATA%\EldenModManager\launch_log.txt), for when Steam or the game does not come up.
void launch_trace(const std::string& line)
{
    if (g.library_file.empty()) {
        return;
    }
    SYSTEMTIME t;
    GetLocalTime(&t);
    char stamp[24];
    snprintf(stamp, sizeof stamp, "%02u:%02u:%02u  ", t.wHour, t.wMinute, t.wSecond);
    std::ofstream(g.library_file.parent_path() / L"launch_log.txt", std::ios::app) << stamp << line << "\n";
}

void start_game()
{
    const bool coop = g_launch_coop;
    const bool eac = !coop && g.eac.state == mgr::EacState::On; // the co-op launcher goes around EAC itself
    g_launch_process = nullptr;
    if (eac && mgr::loader_active_under_eac(*g.game_dir)) { // never the loader under EAC
        const std::string error = mgr::turn_loader_off(*g.game_dir);
        g.loader = mgr::loader_state(*g.game_dir, g.bundled_version);
        if (!error.empty()) {
            launch_trace("not started: the loader could not be turned off for EAC");
            set_message(tx("Oyun başlatılmadı: EAC açık ama loader kapatılamadı. ", "Game not started: EAC is on but the loader could not be turned off. ") + error);
            g_launch = Launch::Idle;
            return;
        }
    }
    // The EAC and co-op launchers exit by design: there is no process to watch.
    const bool started = coop ? mgr::launch_coop(*g.game_dir) : mgr::launch_game(*g.game_dir, eac ? nullptr : &g_launch_process);
    launch_trace(std::string("start game: ") + (started ? "ok" : "FAILED, error " + std::to_string(GetLastError())) + (eac ? " (EAC on)" : "") + (coop ? " (co-op)" : ""));
    if (!started) {
        set_message(tx("Oyun başlatılamadı.", "Could not start the game."));
        g_launch = Launch::Idle;
        return;
    }
    set_message(coop ? tx("Seamless Co-op başlatıldı.", "Seamless Co-op started.")
        : eac ? tx("EAC ile başlatıldı: çevrimiçi, modlar yüklenmez.", "Started with EAC: online, mods will not load.")
        : g.loader == mgr::LoaderState::Installed ? tx("Oyun başlatıldı (EAC yok, çevrimiçi oynanmaz).", "Game started (no EAC, you cannot play online).")
                                                  : tx("Oyun başlatıldı, ama loader kurulu değil: modlar yüklenmez.", "Game started, but the loader is not installed: mods will not load."));
    g_launch = Launch::Started;
    g_launch_at = clock_now();
}

void note(const std::string& said)
{
    if (!said.empty()) {
        g_backup_note += (g_backup_note.empty() ? "" : "  ") + said;
    }
}

// The mods are ready: the game, or Steam first.
void go_on_starting()
{
    launch_trace(std::string("click: steam installed=") + (mgr::steam_installed() ? "1" : "0") + " running=" + (mgr::steam_running() ? "1" : "0")
        + " process=" + (mgr::steam_process_up() ? "1" : "0") + " game=" + u8(g.game_dir->native()));
    if (mgr::steam_running()) {
        start_game();
    } else if (!mgr::steam_installed()) {
        set_message(tx("Steam bulunamadı. Elden Ring Steam ile çalışır; Steam'i kurup giriş yap.", "Steam was not found. Elden Ring runs through Steam; install Steam and sign in."));
    } else {
        mgr::open_steam();
        g_launch = Launch::WaitSteam;
        g_launch_at = clock_now();
        set_message(tx("Steam açılıyor; giriş yapılınca oyun kendiliğinden başlayacak.", "Opening Steam; the game will start by itself once you sign in."));
    }
}

// Making the combined mods ready mostly takes no time: only a longer wait is shown.
bool long_preparing() { return g_launch == Launch::Preparing && clock_now() - g_launch_at > 0.2; }

void poll_launch()
{
    const double now = clock_now();
    if (g_launch == Launch::Preparing) {
        if (std::string said; merge_launch_ready(said)) {
            note(said);
            g_launch = Launch::Idle;
            go_on_starting();
        } else if (long_preparing()) {
            g.message = tx("Birleştirilmiş modlar yeniden hazırlanıyor; oyun sonra kendiliğinden başlayacak.", "The combined mods are being made again; the game will start by itself afterwards.");
        }
        return;
    }
    if (g_launch == Launch::WaitSteam && mods_busy()) {
        return; // the game starts once the mods are written
    }
    if (g_launch == Launch::WaitSteam) {
        static double ready_at = 0; // Steam reports a user a moment before its API answers games
        if (!mgr::steam_running()) {
            ready_at = 0;
        } else if (!ready_at) {
            ready_at = now;
        } else if (now - ready_at >= k_steam_settle) {
            ready_at = 0;
            start_game();
            return;
        }
        const bool up = mgr::steam_process_up();
        if (up && now - g_launch_at > k_steam_fallback) { // Steam runs but its sign-in is not seen: the game waits for Steam itself
            ready_at = 0;
            start_game();
            return;
        }
        static double said_at = 0, traced_at = 0;
        if (now - traced_at > 5.0) {
            traced_at = now;
            launch_trace(std::string("waiting: process=") + (up ? "1" : "0") + " signed-in=" + (mgr::steam_running() ? "1" : "0"));
        }
        if (now - said_at > 1.0) { // tell what is being waited for
            said_at = now;
            g.message = !up ? tx("Steam açılıyor…", "Opening Steam…") : tx("Steam açıldı, giriş bekleniyor… (oyun kendiliğinden başlayacak)", "Steam is open, waiting for sign-in… (the game will start by itself)");
        }
        if (now - g_launch_at > k_steam_timeout) {
            g_launch = Launch::Idle;
            ready_at = 0;
            set_message(tx("Steam açılamadı. Steam'i açıp giriş yap, sonra tekrar Oyunu Başlat'a bas.", "Could not open Steam. Open Steam and sign in, then press Start Game again."));
        }
    } else if (g_launch == Launch::Started) {
        DWORD code = 0;
        const double age = now - g_launch_at;
        if (g_launch_process && WaitForSingleObject(g_launch_process, 0) == WAIT_OBJECT_0) {
            GetExitCodeProcess(g_launch_process, &code);
            if (lifetime(g_launch_process) < k_early_exit) { // else it was played, and noticed late (the PC slept)
                set_message(tx("Oyun hemen kapandı (çıkış kodu ", "The game closed right away (exit code ") + std::to_string(code)
                    + tx("). Steam açık ve giriş yapılmış mı? Bir daha dene; olmazsa Günlük sekmesine bak.", "). Is Steam open and signed in? Try again; if it still fails, check the Log tab."));
            }
        } else if (age < k_early_exit || (!g_launch_process && !g.running && age < k_game_wait)) {
            return; // with EAC there is no process to watch: wait until the game itself shows up
        } else if (g.running && age < k_game_wait) { // older: the window sat minimized, the moment has passed
            leave_for_game();
        }
        if (g_launch_process) {
            CloseHandle(g_launch_process);
            g_launch_process = nullptr;
        }
        g_launch = Launch::Idle;
    }
}
} // namespace

void launch_poll()
{
    poll_launch();
}

// Closing asks the game first (WM_CLOSE, like Alt+F4); a game still open after k_close_wait can be ended by force.
static double g_close_at = 0;
static constexpr double k_close_wait = 10;

const char* launch_label(const char* idle)
{
    if (g.running) {
        return g_close_at && ImGui::GetTime() - g_close_at > k_close_wait ? tx("Zorla kapat", "Force close") : tx("Oyunu Kapat", "Close Game");
    }
    return g_launch == Launch::WaitSteam ? tx("Steam bekleniyor…", "Waiting for Steam…")
        : long_preparing()               ? tx("Modlar hazırlanıyor…", "Preparing mods…")
        : idle                           ? idle
                                         : tx("Oyunu Başlat", "Start Game");
}

bool launch_waiting()
{
    return g_launch == Launch::WaitSteam || g_launch == Launch::Preparing;
}

bool mods_busy()
{
    return g_job != nullptr || mod_restore_running() || g_launch == Launch::Preparing;
}

static std::optional<mgr::UpdateRisk> g_update_risk; // what the "game was updated" question shows
static bool g_ask_update = false, g_update_accepted = false;

static void begin_launch()
{
    if (mods_busy()) {
        g.message = tx("Modlar yazılırken oyun başlatılamaz; bitmesini bekle.", "The game cannot start while mods are being written; wait for it to finish.");
        return;
    }
    if (coop_updating()) { // its files are half old, half new until it is done
        g.message = tx("Seamless Co-op güncellenirken oyun başlatılamaz; bitmesini bekle.", "The game cannot start while Seamless Co-op is being updated; wait for it to finish.");
        return;
    }
    if (!g_update_accepted && !crash_hunt_active() && (g_launch_coop || g.eac.state != mgr::EacState::On)
        && (g.loader == mgr::LoaderState::Installed || g.loader == mgr::LoaderState::Outdated)) {
        g_update_risk = mgr::update_risk(*g.game_dir, g_launch_coop ? g.coop_mods : g.mods, g.log.game_version, g.game_exe_version, g.originals_dir);
        if (g_update_risk) {
            g_ask_update = true; // the answer comes back here with g_update_accepted
            return;
        }
    }
    g_backup_note = auto_backup_before_launch(); // a failed backup does not stop the launch
    // A crash search switches mods on and off: rebuilding the merged mod under it would change what is being tested.
    if (crash_hunt_active() || (!g_launch_coop && g.eac.state == mgr::EacState::On)) { // with EAC no mod loads
        go_on_starting();
        return;
    }
    note(randomizer_before_launch(g_launch_coop)); // first: its result is merged too
    merge_launch_begin();
    g_launch = Launch::Preparing; // poll_launch goes on from here
    g_launch_at = clock_now();
}

void launch_clicked()
{
    g_launch_coop = false;
    begin_launch();
}

void launch_coop_clicked()
{
    g_launch_coop = true;
    begin_launch();
}

void draw_launch_button()
{
    poll_launch();
    if (g.running) {
        const bool force = g_close_at && ImGui::GetTime() - g_close_at > k_close_wait;
        if (ui::danger_button(launch_label())) {
            mgr::close_game(force);
            g.message = force ? tx("Oyun zorla kapatıldı; kaydedilmemiş ilerleme kaybolmuş olabilir.", "The game was force closed; unsaved progress may be lost.") : tx("Oyun kapatılıyor…", "Closing the game…");
            g_close_at = ImGui::GetTime();
        }
        return;
    }
    g_close_at = 0;
    if (ui::primary_button(launch_label(), !launch_waiting() && !coop_updating())) {
        launch_clicked();
    }
}

void loader_action_clicked()
{
    if (loader_active_with_eac()) {
        const std::string error = mgr::turn_loader_off(*g.game_dir);
        g.message = error.empty() ? tx("Loader kapatıldı: EAC açıkken modlar yüklenmez.", "Loader turned off: mods do not load while EAC is on.") : error;
        g.loader = mgr::loader_state(*g.game_dir, g.bundled_version);
    } else if (g.loader == mgr::LoaderState::Foreign) {
        g_ask_foreign = true;
    } else {
        install_loader();
    }
}

bool loader_active_with_eac()
{
    return g.eac.state == mgr::EacState::On && (g.loader == mgr::LoaderState::Installed || g.loader == mgr::LoaderState::Outdated);
}

bool loader_action_shown()
{
    return loader_active_with_eac() || (g.loader != mgr::LoaderState::Installed && g.bundled_version && g.eac.state != mgr::EacState::On);
}

void draw_loader_action()
{
    if (!loader_action_shown()) {
        return;
    }
    const char* label = loader_active_with_eac() ? tx("Kapat", "Turn off") : g.loader == mgr::LoaderState::Outdated ? tx("Güncelle", "Update") : g.loader == mgr::LoaderState::Foreign ? tx("Yine de kur", "Install anyway") : tx("Kur", "Install");
    ImGui::PushFont(ui::small_font());
    // Compact, so it fits the label's line. The cursor marks the slot's right edge and that line's middle.
    ImGui::PushStyleVar(ImGuiStyleVar_FramePadding, ImVec2(ImGui::GetStyle().FramePadding.x, 2.0f * ImGui::GetFontSize() / 14.0f));
    ImGui::SetCursorPosX(ImGui::GetCursorPosX() - ImGui::CalcTextSize(label).x - ImGui::GetStyle().FramePadding.x * 2);
    ImGui::SetCursorPosY(ImGui::GetCursorPosY() - ImGui::GetFrameHeight() * 0.5f);
    if (ui::button(label, !g.running)) {
        loader_action_clicked();
    }
    ImGui::PopStyleVar();
    ImGui::PopFont();
}

void reveal_path(const fs::path& p)
{
    ShellExecuteW(g.hwnd, L"open", L"explorer.exe", (L"/select,\"" + p.native() + L"\"").c_str(), nullptr, SW_SHOWNORMAL);
}

namespace {

std::vector<std::string> split_tabs(const std::string& line)
{
    std::vector<std::string> parts;
    size_t start = 0;
    for (size_t t; (t = line.find('\t', start)) != std::string::npos; start = t + 1) {
        parts.push_back(line.substr(start, t - start));
    }
    parts.push_back(line.substr(start));
    return parts;
}

bool starts(const std::string& s, const char* prefix)
{
    return s.rfind(prefix, 0) == 0;
}

// The enabled file mod that serves this game path (first in priority order).
std::string serving(const std::string& rel)
{
    for (const auto& m : g.mods) {
        std::error_code ec;
        if (m.kind == mgr::ModKind::Files && m.enabled && fs::is_regular_file(m.path / wide(rel), ec)) {
            return m.name;
        }
    }
    return "";
}

// "Hook X at 0x..: MH_OK" / "Hook X: MH_OK" -> "X kuruldu"
LogLine hook_line(const std::string& line)
{
    const size_t colon = line.rfind(": ");
    std::string name = line.substr(5, (colon == std::string::npos ? line.size() : colon) - 5);
    name = name.substr(0, name.find(" at "));
    const std::string status = colon == std::string::npos ? "" : line.substr(colon + 2);
    const bool ok = status == "MH_OK";
    return { tx("YAMA", "PATCH"), ok ? name + tx(" yaması kuruldu", " patch installed") : name + tx(" yaması kurulamadı (", " patch failed (") + status + ")", line, ok ? ui::col::green : ui::col::red };
}

LogLine explain(const std::string& line)
{
    const auto p = split_tabs(line);
    auto at = [&](size_t i) { return i < p.size() ? p[i] : std::string(); };
    if (p[0] == "SESSION") return { tx("OTURUM", "SESSION"), tx("Oyun açıldı  ·  ", "Game started  ·  ") + at(1) + tx("  ·  loader ") + at(2) + (at(3).empty() ? "" : tx("  ·  oyun ", "  ·  game ") + at(3)), line, ui::col::gold };
    if (p[0] == "LOADED") return { tx("YÜKLENDİ", "LOADED"), at(1) + tx("  ·  DLL mod çalışıyor", "  ·  DLL mod running"), line, ui::col::green };
    if (p[0] == "FAILED") return { tx("HATA", "ERROR"), at(1) + tx(" yüklenemedi  ·  Windows hata kodu ", " failed to load  ·  Windows error code ") + at(2), line, ui::col::red };
    if (p[0] == "FILES") return { tx("MOD"), at(1) + "  ·  " + at(2) + tx_n((size_t)atoi(at(2).c_str()), " dosya oyuna verilecek", " file passed to the game", " files passed to the game"), line, ui::col::green };
    if (p[0] == "DISABLED") return { tx("KAPALI", "OFF"), at(1) + tx("  ·  kapalı olduğu için yüklenmedi", "  ·  not loaded because it is off"), line, ui::col::text2 };
    if (p[0] == "HOOKFAIL") {
        return { tx("UYARI", "WARNING"), at(2) == "pattern not found" ? at(1) + tx(" oyunda bulunamadı (oyun güncellendi mi?): o dosyalar değiştirilemez", " was not found in the game (was the game updated?): those files cannot be replaced")
                                                       : at(1) + tx(" yaması kurulamadı (", " patch failed (") + at(2) + ")",
            line, ui::col::orange };
    }
    if (p[0] == "CRASH") {
        return { tx("ÇÖKME", "CRASH"), tx("Oyun çöktü  ·  ", "Game crashed  ·  ") + mgr::crash_code_text(at(3)) + "  ·  " + at(2) + (at(1) == "-" || at(1).empty() ? "" : tx("  ·  sebep olabilecek mod: ", "  ·  mod that may be the cause: ") + at(1)),
            line, ui::col::red };
    }
    if (starts(line, "Override ")) {
        const std::string rel = line.substr(9), by = serving(rel);
        return { tx("DOSYA", "FILE"), rel + (by.empty() ? "" : "  ←  " + by), line, ui::col::accent };
    }
    if (starts(line, "Sound override ")) return { tx("SES", "SOUND"), line.substr(15), line, ui::col::accent };
    if (starts(line, "Hook ")) return hook_line(line);
    if (starts(line, "Enable hooks: ")) {
        const bool ok = line.ends_with("MH_OK");
        return { tx("YAMA", "PATCH"), ok ? tx("Bütün yamalar etkin", "All patches active") : tx("Yamalar etkinleştirilemedi (", "Could not activate the patches (") + line.substr(14) + ")", line, ok ? ui::col::green : ui::col::red };
    }
    if (starts(line, "Crash detector on")) return { tx("BİLGİ", "INFO"), tx("Çökme izleme açık: oyun çökerse sebebi buraya yazılır", "Crash detection on: if the game crashes, the reason is written here"), line, ui::col::info };
    if (starts(line, "Crash detector off")) return { tx("UYARI", "WARNING"), tx("Çökme izleme kapalı: günlük dosyasına yazılamıyor", "Crash detection off: the log file cannot be written"), line, ui::col::orange };
    if (starts(line, "Found ") && line.ends_with(" DLL mods")) {
        return { tx("BİLGİ", "INFO"), line.substr(6, line.size() - 15) + tx_n((size_t)atoi(line.substr(6).c_str()), " DLL mod bulundu", " DLL mod found", " DLL mods found"), line, ui::col::info };
    }
    if (starts(line, "Co-op mod list")) return { tx("BİLGİ", "INFO"), tx("Co-op oturumu: co-op mod listesi kullanıldı", "Co-op session: the co-op mod list was used"), line, ui::col::info };
    if (starts(line, "No file mods found")) return { tx("BİLGİ", "INFO"), tx("Açık (DLL olmayan) mod yok; dosya kancaları kurulmadı", "No file (non-DLL) mods are on; file hooks were not installed"), line, ui::col::info };
    if (starts(line, "Folder unreadable: ")) return { tx("UYARI", "WARNING"), tx("Klasör okunamadı: ", "Could not read the folder: ") + line.substr(19), line, ui::col::orange };
    if (line == "Logos skipped") return { tx("BİLGİ", "INFO"), tx("Açılış logoları geçildi", "Intro logos skipped"), line, ui::col::info };
    if (starts(line, "regulation.bin is too big") || starts(line, "[load_after]")) return { tx("UYARI", "WARNING"), line, line, ui::col::orange };
    return { tx("BİLGİ", "INFO"), line, line, ui::col::info };
}

} // namespace

void build_log_lines()
{
    g.log_lines.clear();
    size_t start = 0;
    while (start < g.log_text.size()) {
        size_t end = g.log_text.find('\n', start);
        if (end == std::string::npos) {
            end = g.log_text.size();
        }
        const std::string line = g.log_text.substr(start, end - start);
        start = end + 1;
        if (line.empty()) {
            continue;
        }
        if (!g.log_lines.empty() && g.log_lines.back().raw == line) {
            ++g.log_lines.back().repeat; // the game opens some files many times
            continue;
        }
        g.log_lines.push_back(explain(line));
    }
}

// Text for a bug report: versions, the mod list and the last session. The user's own folder names are replaced, so it can be
// pasted to a mod's author without giving the Windows account name away.
std::string build_report()
{
    std::string r = tx("Elden Mod Manager sorun raporu\n", "Elden Mod Manager problem report\n");
    r += std::string("Elden Mod Manager ") + mgr::k_manager_version + "  ·  " + mgr::windows_version() + "\n";
    r += tx("Oyun sürümü: ", "Game version: ") + (g.game_version.empty() ? std::string(tx("bilinmiyor", "unknown")) : g.game_version) + "\n";
    const char* loader[] = { tx("kurulu değil", "not installed"), tx("kurulu", "installed"), tx("eski sürüm", "old version"), tx("başka bir dinput8.dll", "another dinput8.dll") };
    const bool held = g.loader == mgr::LoaderState::Missing && g.eac.state == mgr::EacState::On && g.game_dir && fs::exists(*g.game_dir / L"dinput8.dll.disabled");
    r += std::string(tx("Loader: ")) + (held ? tx("EAC açık olduğu için kapalı", "off because EAC is on") : loader[(int)g.loader]) + (g.bundled_version ? tx("  (pakette ", "  (bundled ") + mgr::version_string(g.bundled_version) + ")" : "") + "\n";
    const char* eac[] = { tx("açık", "on"), tx("kapalı", "off"), tx("bozuk", "broken") };
    r += std::string(tx("Anti-cheat: ")) + eac[(int)g.eac.state] + "\n";
    r += tx("\nModlar (", "\nMods (") + std::to_string(g.mods.size()) + "):\n";
    for (const auto& m : g.mods) {
        const char* last[] = { tx("görülmedi", "not seen"), tx("yüklendi", "loaded"), tx("hata", "error") };
        const std::string version = mod_version(m);
        r += "- " + m.name + (version.empty() ? "" : " " + version) + "  [" + (m.kind == mgr::ModKind::Dll ? "DLL" : tx("dosya modu", "file mod")) + ", " + (m.enabled ? tx("açık", "on") : tx("kapalı", "off"))
            + tx(", son oturum: ", ", last session: ") + last[(int)m.last] + "]";
        if (auto c = g.conflict_count.find(m.name); c != g.conflict_count.end() && m.kind == mgr::ModKind::Files) {
            r += "  " + std::to_string(c->second) + tx_n((size_t)c->second, " dosya çakışıyor", " file conflict", " file conflicts");
        }
        r += "\n";
    }
    rescan_external();
    if (!g.external.empty()) {
        r += tx("\nHarici modlar (", "\nExternal mods (") + std::to_string(g.external.size()) + "):\n";
        for (const auto& m : g.external) {
            r += "- " + m.name + "  [" + (m.enabled ? tx("açık", "on") : tx("kapalı", "off")) + "]\n";
        }
    }
    if (g.log.crash) {
        const auto& c = *g.log.crash;
        r += tx("\nSon çökme: ", "\nLast crash: ") + mgr::crash_code_text(c.code) + "  ·  " + c.module + (c.mod.empty() ? "" : tx("  ·  sebep olabilecek mod: ", "  ·  mod that may be the cause: ") + c.mod) + "\n";
    }
    r += tx("\nSon oturum günlüğü:\n", "\nLast session log:\n") + g.log_text;
    return mgr::hide_user(r);
}

// The report as a zip on the desktop, ready to attach: the text above, the loader's log and its settings. Passwords are in none of them.
static bool share_report(std::string& said)
{
    const auto text_of = [](const fs::path& p) {
        std::ifstream in(p, std::ios::binary);
        return std::string((std::istreambuf_iterator<char>(in)), {});
    };
    const std::string report = build_report();
    ImGui::SetClipboardText(report.c_str());
    std::vector<std::pair<std::wstring, std::string>> files { { L"report.txt", report } };
    if (g.game_dir) {
        for (const wchar_t* name : { L"mod_loader_log.txt", L"mod_loader_config.ini" }) {
            if (std::string text = text_of(*g.game_dir / name); !text.empty()) {
                files.push_back({ name, std::move(text) });
            }
        }
    }
    PWSTR desktop = nullptr;
    fs::path zip;
    if (SUCCEEDED(SHGetKnownFolderPath(FOLDERID_Desktop, 0, nullptr, &desktop))) {
        SYSTEMTIME t;
        GetLocalTime(&t);
        wchar_t name[80];
        swprintf(name, std::size(name), L"Elden Mod Manager report %04d-%02d-%02d %02d%02d%02d.zip", t.wYear, t.wMonth, t.wDay, t.wHour, t.wMinute, t.wSecond);
        zip = fs::path(desktop) / name;
    }
    CoTaskMemFree(desktop);
    if (zip.empty() || !mgr::save_report(zip, files)) {
        said = tx("Dosya yazılamadı; rapor yalnızca panoya kopyalandı", "Could not write the file; the report was only copied to the clipboard");
        return false;
    }
    ShellExecuteW(g.hwnd, L"open", L"explorer.exe", (L"/select,\"" + zip.native() + L"\"").c_str(), nullptr, SW_SHOWNORMAL);
    said = tx("Rapor masaüstüne kaydedildi ve panoya kopyalandı", "Report saved to the desktop and copied to the clipboard");
    return true;
}

void draw_log(float height)
{
    static int page = 0; // 0 last session, 1 history
    const float y = ImGui::GetCursorPosY();
    const char* const pages[] = { tx("Son oturum", "Last session"), tx("Geçmiş", "History") };
    ui::segmented("log_page", &page, pages, 2);
    height -= ImGui::GetCursorPosY() - y;
    if (page == 1 && g.game_dir) {
        draw_history(height);
        return;
    }
    ui::begin_card("log", ImVec2(0, height));
    if (g.log_lines.empty()) {
        const float gap = ImGui::GetTextLineHeightWithSpacing() * 0.6f;
        const char* const label = tx("Sorun bildir", "Report a problem");
        draw_empty_state(tx("Henüz günlük yok", "No log yet"), tx("Oyun bu loader ile henüz açılmadı.", "The game has not been started with this loader yet."), {}, true, ImGui::GetFrameHeightWithSpacing() + gap);
        ImGui::Dummy(ImVec2(0, gap));
        ImGui::SetCursorPosX(ImGui::GetCursorPosX() + std::floor((ImGui::GetContentRegionAvail().x - ImGui::CalcTextSize(label).x) * 0.5f - ImGui::GetStyle().FramePadding.x));
        if (ui::button(label)) {
            share_report(g.message);
        }
        ui::item_tooltip(tx("Sürümleri, mod listesini, günlüğü ve loader ayarlarını masaüstünde bir zip dosyasına koyar; mod yapımcısına gönderebilirsin. Windows kullanıcı adın gizlenir, şifreler eklenmez.", "Puts the versions, mod list, log and loader settings into a zip file on your desktop, ready to send to a mod author. Your Windows user name is hidden and no passwords are included."));
        ui::end_card();
        return;
    }
    // Copy feedback stays in this header line: a message card above would push the log and lose its place.
    static double copied_at = -10;
    static const char* copied = "";
    static bool copied_ok = true;
    ImGui::AlignTextToFramePadding();
    if (ImGui::GetTime() - copied_at < 2.0) {
        ImGui::PushStyleColor(ImGuiCol_Text, ImGui::ColorConvertU32ToFloat4(copied_ok ? ui::col::green : ui::col::orange));
        ImGui::TextUnformatted(copied);
        ImGui::PopStyleColor();
    } else {
        ui::text2(tx("Son oturum  ·  satıra tıklayınca o satır kopyalanır", "Last session  ·  click a line to copy it"));
    }
    const char* copy_all = tx("Tümünü kopyala", "Copy all");
    const char* report = tx("Sorun bildir", "Report a problem");
    const float pad2 = ImGui::GetStyle().FramePadding.x * 2;
    ImGui::SameLine(ImGui::GetWindowContentRegionMax().x - ImGui::CalcTextSize(copy_all).x - ImGui::CalcTextSize(report).x - pad2 * 2
        - ImGui::GetStyle().ItemSpacing.x);
    if (ui::button(report)) {
        static std::string said;
        copied_ok = share_report(said);
        copied = said.c_str();
        copied_at = ImGui::GetTime();
    }
    ui::item_tooltip(tx("Sürümleri, mod listesini, günlüğü ve loader ayarlarını masaüstünde bir zip dosyasına koyar; mod yapımcısına gönderebilirsin. Windows kullanıcı adın gizlenir, şifreler eklenmez.", "Puts the versions, mod list, log and loader settings into a zip file on your desktop, ready to send to a mod author. Your Windows user name is hidden and no passwords are included."));
    ImGui::SameLine();
    if (ui::button(copy_all)) {
        ImGui::SetClipboardText(g.log_text.c_str());
        copied_ok = true;
        copied = tx("Günlüğün tamamı panoya kopyalandı", "Whole log copied to the clipboard");
        copied_at = ImGui::GetTime();
    }
    ImGui::Separator();
    ImGui::BeginChild("log_lines");
    float tag_w = 0;
    for (const auto& l : g.log_lines) {
        tag_w = std::fmax(tag_w, ImGui::CalcTextSize(l.tag.c_str()).x);
    }
    tag_w += ImGui::GetFontSize() * 1.2f;
    for (size_t i = 0; i < g.log_lines.size(); ++i) {
        const LogLine& l = g.log_lines[i];
        ImGui::PushID((int)i);
        const ImVec2 at = ImGui::GetCursorPos();
        const std::string shown = l.text + (l.repeat > 1 ? "  ×" + std::to_string(l.repeat) : "");
        const float wrap = ImGui::GetContentRegionAvail().x - tag_w;
        const float h = ImGui::CalcTextSize(shown.c_str(), nullptr, false, wrap).y;
        if (ImGui::Selectable("##line", false, 0, ImVec2(0, h))) {
            ImGui::SetClipboardText(l.raw.c_str());
            copied_ok = true;
            copied = tx("Satır panoya kopyalandı", "Line copied to the clipboard");
            copied_at = ImGui::GetTime();
        }
        if (ImGui::IsItemHovered()) {
            ImGui::GetWindowDrawList()->AddRectFilled(ImGui::GetItemRectMin(), ImGui::GetItemRectMax(), ui::with_alpha(ui::col::text, 0.04f));
        }
        ImGui::SetCursorPos(at);
        ImGui::PushStyleColor(ImGuiCol_Text, ImGui::ColorConvertU32ToFloat4(l.color));
        ImGui::TextUnformatted(l.tag.c_str());
        ImGui::PopStyleColor();
        ImGui::SameLine(at.x + tag_w);
        ImGui::PushTextWrapPos(ImGui::GetCursorPosX() + wrap);
        ImGui::PushStyleColor(ImGuiCol_Text, ImGui::ColorConvertU32ToFloat4(l.tag.empty() || l.color == ui::col::text2 ? ui::col::text2 : ui::col::text));
        ImGui::TextUnformatted(shown.c_str());
        ImGui::PopStyleColor();
        ImGui::PopTextWrapPos();
        ImGui::PopID();
    }
    ImGui::EndChild();
    ui::end_card();
}

void draw_drop_overlay()
{
    if (!g.drag_over) {
        return;
    }
    ImDrawList* dl = ImGui::GetForegroundDrawList();
    const ImVec2 size = ImGui::GetIO().DisplaySize;
    const float inset = ImGui::GetFontSize() * 1.5f;
    dl->AddRectFilled(ImVec2(0, 0), size, ui::with_alpha(ui::col::window, 0.9f));
    const ImU32 edge = g.running ? ui::col::red : ui::col::accent;
    ui::glow(dl, ImVec2(inset, inset), ImVec2(size.x - inset, size.y - inset), edge, 1.0f, 0);
    ui::chamfer_rect(dl, ImVec2(inset, inset), ImVec2(size.x - inset, size.y - inset), inset, 0, edge);
    const char* title = g.running ? tx("Oyun açıkken kurulum yapılamaz", "Cannot install while the game is running") : tx("Bırak, kurulsun", "Drop to install");
    const char* sub = tx(".dll, .exe, .zip, .7z, .rar veya mod klasörü", ".dll, .exe, .zip, .7z, .rar or a mod folder");
    ImFont* tf = ui::title_font();
    const ImVec2 ts = tf->CalcTextSizeA(tf->FontSize, FLT_MAX, 0, title);
    dl->AddText(tf, tf->FontSize, ImVec2((size.x - ts.x) * 0.5f, size.y * 0.5f - ts.y), ui::col::text, title);
    const ImVec2 ss = ImGui::CalcTextSize(sub);
    dl->AddText(ImVec2((size.x - ss.x) * 0.5f, size.y * 0.5f + ss.y * 0.4f), ui::col::text2, sub);
}

// The game was updated since the last session with mods: said before the game starts, not after it crashed.
static void draw_update_warning()
{
    if (g_ask_update) {
        g_ask_update = false;
        ImGui::OpenPopup("game_updated");
    }
    center_popup();
    if (!ImGui::BeginPopupModal("game_updated", nullptr, ImGuiWindowFlags_AlwaysAutoResize | ImGuiWindowFlags_NoTitleBar)) {
        return;
    }
    constexpr size_t k_shown = 8;
    const mgr::UpdateRisk& r = *g_update_risk;
    popup_title(tx("Oyunun sürümü değişti", "The game version changed"));
    ui::text2((tx("Modlarla son oturum: ", "Last session with mods: ") + r.from + tx("  ·  şimdi: ", "  ·  now: ") + r.to).c_str());
    ui::text2(tx("Bu modlar yeni sürümle çalışmayabilir. Oyun açılmazsa ya da çökerse modların yeni sürümüne bak ya da onları kapat.",
        "These mods may not work with it. If the game does not open or crashes, look for a newer version of them or turn them off."));
    const auto rest = [](size_t n) {
        if (n > k_shown) {
            ui::text2(("+ " + std::to_string(n - k_shown)).c_str());
        }
    };
    const bool wrap = ui::push_dialog_wrap();
    if (!r.regulations.empty()) {
        ImGui::Dummy(ImVec2(0, 4));
        ui::text2(tx("Oyun ayarları başka bir sürüm için yapılmış:", "Game values made for another version:"));
        for (size_t i = 0; i < r.regulations.size() && i < k_shown; ++i) {
            ui::bullet_text((r.regulations[i].first + (r.regulations[i].second.empty() ? "" : "  ·  " + data_version_name(r.regulations[i].second))).c_str());
        }
        rest(r.regulations.size());
    }
    if (!r.dlls.empty()) {
        ImGui::Dummy(ImVec2(0, 4));
        ui::text2(tx("DLL modları (güncelleme gerekebilir):", "DLL mods (may need an update):"));
        for (size_t i = 0; i < r.dlls.size() && i < k_shown; ++i) {
            ui::bullet_text(r.dlls[i].c_str());
        }
        rest(r.dlls.size());
    }
    if (wrap) {
        ImGui::PopTextWrapPos();
    }
    ImGui::Dummy(ImVec2(0, 4));
    if (ui::primary_button(tx("Yine de başlat", "Start anyway"))) {
        ImGui::CloseCurrentPopup();
        g_update_accepted = true;
        begin_launch();
        g_update_accepted = false;
    }
    ImGui::SameLine();
    if (!r.regulations.empty()) {
        if (ui::button(tx("Güncelle", "Bring up to date"))) {
            ImGui::CloseCurrentPopup();
            open_merge_window();
        }
        ui::item_tooltip(tx("\"Modları birleştir\" penceresini açar: modun değişiklikleri oyununun sürümüne taşınır.", "Opens \"Combine mods\": the mod's changes are carried over to your game's version."));
        ImGui::SameLine();
    }
    if (ui::cancel_button(tx("Vazgeç", "Cancel"))) {
        ImGui::CloseCurrentPopup();
    }
    ImGui::EndPopup();
}

void draw_modals()
{
    draw_config_editor();
    ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ui::dialog_padding());
    if (const auto chosen = draw_option_chooser()) {
        const PendingChoice c = g.choosing.front();
        g.choosing.erase(g.choosing.begin());
        if (chosen->empty()) {
            mgr::discard_install(c.plan);
        } else {
            queue_install({ { c.path, false, c.plan, *chosen } });
        }
    }
    draw_unknown_package();
    draw_save_import();
    draw_update_warning();
    if (!g.pending.empty() && !ImGui::IsPopupOpen("overwrite") && !ImGui::IsPopupOpen("choose_option")) {
        ImGui::OpenPopup("overwrite");
    }
    center_popup();
    if (ImGui::BeginPopupModal("overwrite", nullptr, ImGuiWindowFlags_AlwaysAutoResize | ImGuiWindowFlags_NoTitleBar)) {
        if (!g.pending.empty()) {
            const mgr::InstallPlan p = g.pending.front();
            const bool risky = !p.programs.empty();
            popup_title(risky ? tx("Güvenlik uyarısı: \"", "Security warning: \"") + p.name + tx("\" program içeriyor", "\" contains programs")
                : p.exists    ? quote_open() + p.name + tx("\" zaten kurulu", "\" is already installed")
                              : quote_open() + p.name + tx("\": kurmadan önce bak", "\": check before installing"));
            if (p.own_regulation) {
                ui::text2(p.clash_joinable // the clashes below say how to use both
                        ? tx("Kendi regulation.bin dosyasını getiriyor: eşya ve düşman değerlerini değiştirir.", "It brings its own regulation.bin: that changes item and enemy values.")
                        : tx("Kendi regulation.bin dosyasını getiriyor: eşya ve düşman değerlerini değiştirir. Böyle iki mod birlikte ancak \"Modları birleştir\" ile çalışır.",
                              "It brings its own regulation.bin: that changes item and enemy values. Two such mods only work together through \"Combine mods\"."));
            }
            if (!p.made_for.empty()) {
                ImGui::PushStyleColor(ImGuiCol_Text, ImGui::ColorConvertU32ToFloat4(ui::col::orange));
                const bool wrap = ui::push_dialog_wrap();
                ImGui::TextUnformatted((tx("Oyun verisi ", "It was made for game data ") + data_version_name(p.made_for) + tx(" için yapılmış, sende ", ", yours is ")
                    + data_version_name(installed_data_version()) + tx(" var.", ".")).c_str());
                if (wrap) {
                    ImGui::PopTextWrapPos();
                }
                ImGui::PopStyleColor();
                ui::text2(tx("Kurduktan sonra \"Modları birleştir\" onu oyununun sürümüne taşır.", "Once it is installed, \"Combine mods\" brings it up to date with your game."));
            }
            if (!p.clash_mods.empty()) {
                std::string names;
                for (const auto& n : p.clash_mods) {
                    const auto m = std::find_if(g.mods.begin(), g.mods.end(), [&](const mgr::ModEntry& e) { return e.name == n; });
                    names += (names.empty() ? "" : ", ") + (m == g.mods.end() ? n : shown_name(*m));
                }
                ImGui::PushStyleColor(ImGuiCol_Text, ImGui::ColorConvertU32ToFloat4(ui::col::orange));
                const bool wrap = ui::push_dialog_wrap();
                ImGui::TextUnformatted((std::to_string(p.clash_files) + tx_n((size_t)p.clash_files, " dosya şu modlarla çakışıyor: ", " file clashes with: ", " files clash with: ") + names).c_str());
                if (wrap) {
                    ImGui::PopTextWrapPos();
                }
                ImGui::PopStyleColor();
                std::string wins = tx("Çakışan dosyada listede önde olan modunki kullanılır.", "For a clashing file, the mod higher in priority wins.");
                if (p.clash_joinable == p.clash_files) {
                    wins += tx_n(p.clash_files, " Kurduktan sonra \"Modları birleştir\" bunları birleştirebilir.", " Once it is installed, \"Combine mods\" can join this file.",
                        " Once it is installed, \"Combine mods\" can join these files.");
                } else if (p.clash_joinable) {
                    const std::string n = std::to_string(p.clash_joinable);
                    wins += tx(" Kurduktan sonra \"Modları birleştir\" bunların ", " Once it is installed, \"Combine mods\" can join ") + n + tx(" tanesini birleştirebilir.", " of these files.");
                }
                ui::text2(wins.c_str());
            }
            if (p.randomizer) {
                ui::text2(tx("Bu bir Randomizer: oyunu karıştıran bir program, bu yüzden içinde program olması normal.", "This is a Randomizer: a program that shuffles the game, so it is normal that it contains programs."));
            } else if (risky) {
                ui::text2(tx("Bir mod genellikle program ya da betik gerektirmez; virüsler de böyle gelir.", "A mod usually needs no program or script; viruses arrive this way too."));
            }
            if (risky) {
                ui::text2(tx("Yalnızca indirdiğin yere güveniyorsan kur. Emin değilsen dosyayı VirusTotal'da kontrol et.", "Install only if you trust where you got it. If unsure, check the file on VirusTotal."));
                ImGui::Dummy(ImVec2(0, 4));
                for (size_t i = 0; i < p.programs.size() && i < 8; ++i) {
                    ImGui::PushID((int)i);
                    if (ui::button(tx("VirusTotal'da bak", "Check on VirusTotal"))) {
                        // Only the file's fingerprint goes into the address; the file itself is not sent.
                        const std::string hash = mgr::sha256_file(p.programs[i]);
                        if (!hash.empty()) {
                            const std::wstring url = L"https://www.virustotal.com/gui/file/" + std::wstring(hash.begin(), hash.end());
                            ShellExecuteW(g.hwnd, L"open", url.c_str(), nullptr, nullptr, SW_SHOWNORMAL);
                        }
                    }
                    ImGui::SameLine();
                    ImGui::TextUnformatted(u8(p.programs[i].filename().native()).c_str());
                    ImGui::PopID();
                }
                if (p.programs.size() > 8) {
                    ui::text2((tx("ve diğer dosyalar: ", "and more files: ") + std::to_string(p.programs.size() - 8)).c_str());
                }
            }
            if (p.exists) {
                if (p.randomizer) {
                    ui::text2(tx("Son karıştırman ve ayarların yerinde kalır.", "Your last result and your settings stay."));
                }
                ui::text2(p.game_folder || p.kind == mgr::ModKind::Dll ? tx("Program dosyaları yenilensin mi? Ayar dosyaların korunur.", "Replace the program files? Your settings files are kept.")
                                        : tx("Yenisi bunun yerine kurulsun mu? Şimdiki sürüm saklanır; mod ayrıntılarındaki \"Önceki sürüm\" ile geri dönersin.", "Install the new one in its place? The version you have now is kept; \"Previous version\" in the mod's details brings it back."));
            }
            ImGui::Dummy(ImVec2(0, 4));
            const char* go = p.exists ? tx("Üzerine yaz", "Overwrite") : tx("Yine de kur", "Install anyway");
            if (risky ? ui::danger_button(go) : ui::primary_button(go)) {
                g.pending.erase(g.pending.begin());
                queue_install({ { {}, true, p, {} } });
                ImGui::CloseCurrentPopup();
            }
            ImGui::SameLine();
            if (ui::cancel_button(tx("Vazgeç", "Cancel"))) {
                mgr::discard_install(p);
                g.pending.erase(g.pending.begin());
                ImGui::CloseCurrentPopup();
            }
        } else {
            ImGui::CloseCurrentPopup();
        }
        ImGui::EndPopup();
    }

    if (g_ask_foreign) {
        ImGui::OpenPopup("foreign");
        g_ask_foreign = false;
    }
    center_popup();
    if (ImGui::BeginPopupModal("foreign", nullptr, ImGuiWindowFlags_AlwaysAutoResize | ImGuiWindowFlags_NoTitleBar)) {
        popup_title(tx("Başka bir dinput8.dll var", "There is another dinput8.dll"));
        ui::text2(tx("Oyun klasöründe başka bir modun dinput8.dll dosyası var.", "The game folder has another mod's dinput8.dll."));
        ui::text2(tx("Üzerine yazılırsa o mod çalışmaz. Eski dosya yanına .bak uzantısıyla saklanır.", "If you overwrite it, that mod will stop working. The old file is kept beside it as a .bak file."));
        ImGui::Dummy(ImVec2(0, 4));
        if (ui::primary_button(tx("Loader'ı kur", "Install loader"))) {
            install_loader();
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
