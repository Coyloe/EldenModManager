// Frame layout: header (brand, page titles) / page (title, four status cards, content) / footer (game state, Add, Launch).
#define IMGUI_DEFINE_MATH_OPERATORS
#include "manager/lang.h"
#include "app_state.h"
#include "host.h"
#include "model_gpu.h"
#include "shell.h"
#include "theme.h"
#include "integrity.h" // build-time fingerprints of dinput8.dll and eac_off_stub.exe
#include "manager/core/coop_update.h" // sha256_file
#include "manager/core/originals.h"
#include "manager/core/updates.h" // parse_github_repo

#include <algorithm>
#include <cfloat>
#include <cmath>
#include <cstdio>
#include <atomic>
#include <fstream>
#include <mutex>
#include <sstream>
#include <optional>
#include <thread>
#include <imgui.h>

AppState g;

// Upper case with Turkish i/ı: the display serif draws lower case as small capitals, so "EAC kapalı" would mix sizes,
// and a small capital "i" loses its dot. For Turkish text only, never for mod or item names.
std::string upper_tr(const std::string& s)
{
    std::wstring w = wide(s);
    for (auto& c : w) {
        c = lang::english ? c : c == L'i' ? L'İ' : c == L'ı' ? L'I' : c;
    }
    CharUpperBuffW(w.data(), (DWORD)w.size());
    return u8(w);
}

namespace {

bool is_game_dir(const fs::path& dir)
{
    std::error_code ec;
    return fs::exists(dir / L"eldenring.exe", ec);
}

// What the once-a-second check learns from the system: is the game running, the exe's version, the loader and EAC
// state. Reading these touches the disk and the process list (about 10 ms), so a worker does it and the frame only
// applies the finished answer; a frame never waits on it.
struct Probe {
    bool running = false, has_version = false;
    std::string game_version, exe_version;
    decltype(g.loader) loader {};
    decltype(g.eac) eac {};
};

// Is the loader in the game folder byte for byte the one this manager ships? Hashed again only when the file changed.
bool loader_is_genuine(const fs::path& dll)
{
    static std::mutex m; // the quiet worker and the window thread both probe
    static fs::path seen;
    static std::filesystem::file_time_type seen_time;
    static uintmax_t seen_size = 0;
    static bool genuine = false;
    std::error_code ec;
    const auto time = fs::last_write_time(dll, ec);
    const auto size = fs::file_size(dll, ec);
    if (ec) {
        return false;
    }
    std::lock_guard lock(m);
    if (seen != dll || seen_time != time || seen_size != size) {
        seen = dll;
        seen_time = time;
        seen_size = size;
        genuine = mgr::sha256_file(dll) == k_loader_sha256;
    }
    return genuine;
}

Probe probe_system(const std::optional<fs::path>& dir, uint64_t bundled)
{
    Probe p;
    p.running = mgr::is_game_running();
    if (!dir) {
        return p;
    }
    if (auto v = mgr::read_file_version(*dir / L"eldenring.exe"); v && v->version) {
        p.has_version = true;
        p.game_version = mgr::game_version(v->version);
        p.exe_version = mgr::version_string(v->version);
    }
    p.loader = mgr::loader_state(*dir, bundled);
    if (p.loader == mgr::LoaderState::Installed && bundled && !loader_is_genuine(*dir / L"dinput8.dll")) {
        p.loader = mgr::LoaderState::Outdated;
    }
    p.eac = mgr::eac_state(*dir);
    return p;
}

void apply_probe(const Probe& p)
{
    if (g.running && !p.running && host_in_tray()) { // the game closed: the window comes back from the tray
        host_from_tray();
    }
    g.running = p.running;
    if (!g.game_dir) {
        return;
    }
    // A failed read (exe being replaced by a Steam update) keeps the last good value.
    if (p.has_version) {
        g.game_version = p.game_version;
        g.game_exe_version = p.exe_version;
    }
    g.loader = p.loader;
    g.eac = p.eac;
}

std::mutex g_probe_mutex;
std::optional<Probe> g_probe_ready;
std::atomic<bool> g_probe_busy { false };

void refresh(bool now = false)
{
    if (now) {
        apply_probe(probe_system(g.game_dir, g.bundled_version));
    } else {
        std::optional<Probe> done;
        {
            std::lock_guard lock(g_probe_mutex);
            done.swap(g_probe_ready);
        }
        if (done) {
            apply_probe(*done);
        }
        if (!g_probe_busy.exchange(true)) {
            std::thread([dir = g.game_dir, bundled = g.bundled_version] {
                Probe p = probe_system(dir, bundled);
                std::lock_guard lock(g_probe_mutex);
                g_probe_ready = std::move(p);
                g_probe_busy = false;
            }).detach();
        }
    }
    if (!g.game_dir) {
        return;
    }
    rescan_mods_if_changed();
    if (g.tab == TabOther) {
        rescan_external(); // shortcut: full rescan each second while visible; the folder holds ~20 files
    }
    if (g.tab == TabSaves) {
        rescan_saves(); // a few folders and small info.ini files
    }
}

// Nothing is wrong: the loader waits under another name while EAC is on, or was put away by the Anti-cheat Toggler.
bool loader_put_away()
{
    std::error_code ec;
    return fs::exists(*g.game_dir / L"_dinput8.dll", ec) || (g.eac.state == mgr::EacState::On && fs::exists(*g.game_dir / L"dinput8.dll.disabled", ec));
}

// Why the loader is off: the Anti-cheat Toggler renamed it, or EAC is on.
std::string missing_detail(const std::string& bundled)
{
    std::error_code ec;
    if (fs::exists(*g.game_dir / L"_dinput8.dll", ec)) {
        return tx("Anti-cheat Toggler kapatmış (_dinput8.dll)", "Turned off by Anti-cheat Toggler (_dinput8.dll)");
    }
    if (g.eac.state == mgr::EacState::On && fs::exists(*g.game_dir / L"dinput8.dll.disabled", ec)) {
        return tx("EAC açık olduğu için kapalı", "Off because EAC is on");
    }
    return tx("Modlar yüklenmez  ·  paket: ", "Mods will not load  ·  bundled: ") + bundled;
}

// One slot of the status strip: a small tracked label, the value with its state diamond, a quiet detail line.
void slot_text(const char* label, ui::Tone tone, const std::string& value, const std::string& detail, float width)
{
    ImFont* sf = ui::small_font();
    ui::tracked_text(ImGui::GetWindowDrawList(), sf, sf->FontSize * 0.88f, ImGui::GetCursorScreenPos(), ui::col::text2, upper_tr(label).c_str(), 1.6f);
    ImGui::Dummy(ImVec2(width, sf->FontSize * 1.15f));
    ImGui::PushFont(ui::value_font());
    ui::dot(tone);
    ImGui::SameLine();
    ImGui::TextUnformatted(value.c_str());
    ImGui::PopFont();
    ImGui::PushFont(ui::small_font());
    ui::text2_clipped(detail, width);
    ImGui::PopFont();
}

// The four states of the game as one engraved strip: hairlines above and below, four slots divided by thin gold-grey
// rules; no boxes. The state's colour lives only in its diamond and value.
void draw_status_cards()
{
    const float u = ImGui::GetFontSize() / 17.0f;
    const ImVec2 p0 = ImGui::GetCursorScreenPos();
    const float w = ImGui::GetContentRegionAvail().x;
    const float slot = w / 4.0f, h = ImGui::GetFrameHeight() * 2.9f, pad = 18 * u;
    ImDrawList* dl = ImGui::GetWindowDrawList();
    const ImU32 line = ui::with_alpha(ui::col::frame, 0.6f);
    dl->AddRectFilledMultiColor(p0, ImVec2(p0.x + w * 0.5f, p0.y + 1), 0, line, line, 0);
    dl->AddRectFilledMultiColor(ImVec2(p0.x + w * 0.5f, p0.y), ImVec2(p0.x + w, p0.y + 1), line, 0, 0, line);
    dl->AddRectFilledMultiColor(ImVec2(p0.x, p0.y + h), ImVec2(p0.x + w * 0.5f, p0.y + h + 1), 0, line, line, 0);
    dl->AddRectFilledMultiColor(ImVec2(p0.x + w * 0.5f, p0.y + h), ImVec2(p0.x + w, p0.y + h + 1), line, 0, 0, line);
    for (int i = 1; i < 4; ++i) {
        dl->AddLine(ImVec2(p0.x + slot * i, p0.y + 10 * u), ImVec2(p0.x + slot * i, p0.y + h - 10 * u), ui::with_alpha(ui::col::frame, 0.35f));
    }
    auto at = [&](int i) {
        ImGui::SetCursorScreenPos(ImVec2(p0.x + slot * i + pad, p0.y + 13 * u));
        ImGui::PushID(i);
        ImGui::PushStyleVar(ImGuiStyleVar_Alpha, ImGui::GetStyle().Alpha * ui::reveal(i));
        ImGui::BeginGroup();
    };
    auto done = [&] {
        ImGui::EndGroup();
        ImGui::PopStyleVar();
        ImGui::PopID();
    };
    const float tw = slot - pad * 2;
    const auto hovered = [&](int i) {
        return ImGui::IsMouseHoveringRect(ImVec2(p0.x + slot * i, p0.y), ImVec2(p0.x + slot * (i + 1), p0.y + h));
    };

    const ui::Tone game_tone = g.running ? ui::Tone::Green : ui::Tone::Grey;
    at(0);
    slot_text(tx("Oyun", "Game"), game_tone, g.running ? tx("Çalışıyor", "Running") : tx("Kapalı", "Closed"),
        (g.game_version.empty() ? std::string(tx("Sürüm bilinmiyor", "Version unknown")) : tx("Sürüm ", "Version ") + g.game_version) + (g.running ? tx("  ·  değişiklikler kilitli", "  ·  changes locked") : ""), tw);
    done();
    if (!g.game_exe_version.empty() && hovered(0)) {
        ui::tooltip((tx("Oyunun gösterdiği sürüm ", "Version shown by the game ") + g.game_version + "  ·  eldenring.exe " + g.game_exe_version).c_str());
    }

    const ui::Tone loader_tone = g.loader == mgr::LoaderState::Installed ? ui::Tone::Green
        : g.loader == mgr::LoaderState::Outdated                         ? ui::Tone::Orange
                                                                         : ui::Tone::Red;
    at(1);
    const auto v = mgr::read_file_version(*g.game_dir / L"dinput8.dll");
    const std::string installed = v ? mgr::version_string(v->version) : "";
    const std::string bundled = g.bundled_version ? mgr::version_string(g.bundled_version) : tx("yok", "none");
    switch (g.loader) {
    case mgr::LoaderState::Installed: slot_text(tx("Loader"), ui::Tone::Green, tx("Kurulu", "Installed"), installed, tw); break;
    case mgr::LoaderState::Outdated: slot_text(tx("Loader"), ui::Tone::Orange, tx("Eski", "Outdated"), installed + tx("  ·  yeni: ", "  ·  new: ") + bundled, tw); break;
    case mgr::LoaderState::Missing: {
        const bool off = loader_put_away();
        slot_text(tx("Loader"), off ? ui::Tone::Grey : ui::Tone::Red, off ? tx("Kapalı", "Off") : tx("Kurulu değil", "Not installed"), missing_detail(bundled), tw);
        break;
    }
    case mgr::LoaderState::Foreign: slot_text(tx("Loader"), ui::Tone::Red, tx("Başka bir dinput8.dll", "Another dinput8.dll"), tx("Başka bir modun dosyası", "File from another mod"), tw); break;
    }
    done();
    if (loader_action_shown()) {
        // The action sits at the slot's right, centred on the label's line: the value line below stays clear.
        ImGui::SetCursorScreenPos(ImVec2(p0.x + slot * 2 - pad, p0.y + 13 * u + ui::small_font()->FontSize * 0.44f));
        ImGui::PushID(1);
        draw_loader_action();
        ImGui::PopID();
    }

    const ui::Tone eac_tone = g.eac.state == mgr::EacState::On ? ui::Tone::Green
        : g.eac.state == mgr::EacState::Broken                 ? ui::Tone::Red
                                                               : ui::Tone::Grey;
    at(2);
    switch (g.eac.state) {
    case mgr::EacState::On:
        if (loader_active_with_eac()) {
            slot_text(tx("Anti-cheat"), ui::Tone::Red, tx("EAC açık", "EAC on"), tx("Ama loader hâlâ açık: kapat", "But the loader is still on"), tw);
            break;
        }
        slot_text(tx("Anti-cheat"), ui::Tone::Green, tx("EAC açık", "EAC on"), tx("Çevrimiçi oynanır, modlar yüklenmez", "Online play works, mods do not load"), tw); break;
    case mgr::EacState::Off: slot_text(tx("Anti-cheat"), ui::Tone::Grey, tx("EAC kapalı", "EAC off"), tx("Çevrimdışı oynanır, modlar açılabilir", "Offline play, mods can be turned on"), tw); break;
    case mgr::EacState::Broken: slot_text(tx("Anti-cheat"), ui::Tone::Red, tx("Bozuk", "Broken"), tx("Ayrıntı için üzerine gel", "Hover for details"), tw); break;
    }
    done();
    (void)eac_tone;
    if (g.eac.state == mgr::EacState::Broken && hovered(2)) {
        ui::tooltip(g.eac.detail.c_str());
    }
    ImGui::SetCursorScreenPos(ImVec2(p0.x + slot * 3 - pad - ImGui::GetFrameHeight() * 1.55f, p0.y + 13 * u)); // switch at the slot's right
    draw_eac_toggle();

    at(3);
    const ui::Tone session_tone = g.log.crash || (g.log.present && !g.log.failed.empty()) ? ui::Tone::Red
        : g.log.present && !g.log.hook_failed.empty()                                     ? ui::Tone::Orange
        : g.log.present                                                                   ? ui::Tone::Green
                                                                                          : ui::Tone::Grey;
    (void)session_tone;
    if (g.log.crash) {
        const auto& c = *g.log.crash;
        slot_text(tx("Son oturum", "Last session"), ui::Tone::Red, tx("Oyun çöktü", "Game crashed"),
            c.mod.empty() ? tx("Bir moda bağlanamadı  ·  ayrıntı için üzerine gel", "Not linked to a mod  ·  hover for details") : tx("Muhtemel sebep: ", "Likely cause: ") + c.mod, tw);
        done();
        if (hovered(3)) {
            ui::tooltip((g.log.started + "\n" + mgr::crash_code_text(c.code) + "  ·  " + c.module + "\n"
                + (c.mod.empty() ? tx("Oyun çöktü; bir moda bağlanamadı (oyunun kendisi ya da DLL olmayan bir mod olabilir).\n", "The game crashed; it could not be linked to a mod (it may be the game itself or a non-DLL mod).\n")
                                 : tx("Çökme ", "The crash happened in the code of ") + c.mod + tx(" DLL modunun kodunda ya da onun çağrısı sırasında oldu.\n", " (a DLL mod), or during a call it made.\n"))
                + tx("DLL olmayan modlar kod çalıştırmadığı için sebep olarak gösterilemez.", "Non-DLL mods run no code, so they cannot be named as the cause.")).c_str());
        }
    } else if (g.log.present && !g.log.hook_failed.empty()) {
        slot_text(tx("Son oturum", "Last session"), ui::Tone::Orange, tx("Dosya modları çalışmamış olabilir", "File mods may not have worked"), tx("Oyun güncellenmiş olabilir  ·  Günlük sekmesine bak", "The game may have been updated  ·  see the Log tab"), tw);
        done();
    } else if (g.log.present) {
        const size_t loaded = mgr::loaded_mods(g.log, g.ini).size();
        const std::string counts = std::to_string(loaded) + tx_n(loaded, " mod yüklendi, ", " mod loaded, ", " mods loaded, ")
            + std::to_string(g.log.failed.size()) + tx_n(g.log.failed.size(), " hata", " error", " errors");
        slot_text(tx("Son oturum", "Last session"), g.log.failed.empty() ? ui::Tone::Green : ui::Tone::Red, g.log.started, counts, tw);
        done();
    } else {
        slot_text(tx("Son oturum", "Last session"), ui::Tone::Grey, tx("Henüz yok", "None yet"), tx("Oyun bu loader ile hiç açılmadı", "The game has never been started with this loader"), tw);
        done();
    }
    ImGui::SetCursorScreenPos(ImVec2(p0.x, p0.y + h + 1));
    ImGui::Dummy(ImVec2(w, 0));
}

// Page head: the page name large in the serif, a quiet subtitle, then a 1px gold rule fading out across 60% of the
// page; Yenile and the folder on the right.
void draw_page_title(const char* name, const std::string& subtitle, bool actions)
{
    const float u = ImGui::GetFontSize() / 17.0f;
    const ImVec2 p = ImGui::GetCursorPos();
    // The open page is already named by the lit title above, so the head is only its one-line subtitle.
    (void)name;
    const float th = ImGui::GetFrameHeight();
    ImGui::PushFont(ui::small_font());
    ImGui::SetCursorPosY(p.y + (th - ImGui::GetTextLineHeight()) * 0.5f);
    ui::text2(subtitle.c_str());
    ImGui::PopFont();
    ImGui::SetCursorPosY(p.y + th + 2 * u);
    const ImVec2 after = ImGui::GetCursorPos();
    if (actions) {
        const ImGuiStyle& st = ImGui::GetStyle();
        const float folder_w = ImGui::CalcTextSize(tx("Mod klasörünü aç", "Open mod folder")).x + st.FramePadding.x * 2;
        const float refresh_w = ImGui::CalcTextSize(tx("Yenile", "Refresh")).x + st.FramePadding.x * 2;
        const bool hunt = g.tab == TabMods;
        const float hunt_w = hunt ? ImGui::CalcTextSize(tx("Çökmeyi bul", "Find crash")).x + st.FramePadding.x * 2 + st.ItemSpacing.x : 0.0f;
        const float merge_w = hunt ? ImGui::CalcTextSize(tx("Modları birleştir", "Combine mods")).x + st.FramePadding.x * 2 + st.ItemSpacing.x : 0.0f;
        const float y = p.y + (th - ImGui::GetFrameHeight()) * 0.5f;
        ImGui::SetCursorPos(ImVec2(ImGui::GetWindowContentRegionMax().x - folder_w - refresh_w - hunt_w - merge_w - st.ItemSpacing.x, y));
        if (hunt) {
            // always here: a button that appears only once two such mods are on looks like a missing feature
            if (ui::button(tx("Modları birleştir", "Combine mods"), g.game_dir.has_value())) {
                open_merge_window();
            }
            ImGui::SameLine();
            ImGui::SetCursorPosY(y);
            if (ui::button(tx("Çökmeyi bul", "Find crash"), !g.running)) {
                crash_hunt_start();
            }
            ui::item_tooltip(tx("Oyunu çökerten modu bulur: modların yarısını kapatıp dener, her turda sonucu sorar.", "Finds the mod that crashes the game: it turns half the mods off, you test, and it asks the result each round."));
            ImGui::SameLine();
            ImGui::SetCursorPosY(y);
        }
        if (ui::button(tx("Yenile", "Refresh"))) { // mods copied into mods\ by hand, inside an existing folder, change no stamp we watch
            refresh_clicked();
        }
        if (ImGui::IsItemHovered(ImGuiHoveredFlags_ForTooltip)) {
            ui::tooltip(tx("Mod klasörünü yeniden tarar (elle eklenen ya da silinen modlar için).", "Scans the mod folder again (for mods added or deleted by hand)."));
        }
        ImGui::SameLine();
        ImGui::SetCursorPosY(y);
        if (ui::button(tx("Mod klasörünü aç", "Open mod folder"))) {
            open_mods_folder();
        }
    }
    ImGui::SetCursorPos(after);
    ImGui::Dummy(ImVec2(0, 0));
}

// Toast, bottom-right, over the page's own bottom buttons and the footer, never on them: drifts in from the right (280 ms), stays 5 s (hover pauses the
// clock, a thin gold bar shows what is left), fades out over 200 ms. Click it or its X to close at once.
void draw_toast()
{
    static std::string shown;
    static float age = 0, out = -1; // seconds shown; seconds since closing began (-1: not closing)
    if (g.message.empty()) {
        shown.clear();
        return;
    }
    if (g.message != shown) { // a new message restarts the toast
        shown = g.message;
        age = 0;
        out = -1;
    }
    const float u = ImGui::GetFontSize() / 17.0f;
    const float dt = ImGui::GetIO().DeltaTime;
    const bool moves = ui::animations;
    const float in_t = moves ? std::min(1.0f, age / 0.28f) : 1.0f;
    const float slide = 1.0f - std::pow(1.0f - in_t, 3.0f); // ease-out-cubic: a drift, no bounce
    const float out_k = out < 0 ? 1.0f : moves ? std::max(0.0f, 1.0f - out / 0.2f) : 0.0f;
    const float alpha = std::min(in_t * 2.0f, 1.0f) * out_k;

    const float w = 380 * u, margin = 48 * u, pad = 16 * u; // inside the right panel's frame
    const ImVec2 disp = ImGui::GetIO().DisplaySize;
    ImGui::SetNextWindowPos(ImVec2(disp.x - margin + (1.0f - slide) * (w + margin), std::floor(disp.y - footer_height() - 14 * u - g.toast_lift)), ImGuiCond_Always, ImVec2(1, 1));
    ImGui::SetNextWindowSize(ImVec2(w, 0));
    ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(pad + 6 * u, pad));
    ImGui::PushStyleVar(ImGuiStyleVar_WindowBorderSize, 0);
    ImGui::PushStyleVar(ImGuiStyleVar_Alpha, alpha);
    ImGui::PushStyleColor(ImGuiCol_WindowBg, ImVec4(0, 0, 0, 0));
    ImGui::Begin("##toast", nullptr, ImGuiWindowFlags_NoDecoration | ImGuiWindowFlags_NoMove | ImGuiWindowFlags_NoSavedSettings
        | ImGuiWindowFlags_NoFocusOnAppearing | ImGuiWindowFlags_NoNav | ImGuiWindowFlags_AlwaysAutoResize);
    const ImVec2 p0 = ImGui::GetWindowPos(), p1 = p0 + ImGui::GetWindowSize();
    const float r = 10 * u;
    ImDrawList* dl = ImGui::GetWindowDrawList();
    ui::glow(dl, p0, p1, IM_COL32(0, 0, 0, 255), 1.6f * alpha, 0);
    dl->AddRectFilled(p0, p1, ui::with_alpha(ui::col::card, alpha)); // the panel's own fill lets a little through
    ui::frame_box(dl, p0, p1, alpha, 0.55f); // the same engraved panel as the page, warmed
    ui::diamond(dl, ImVec2(p0.x + 12 * u, p0.y + pad + ImGui::GetFontSize() * 0.5f), 3.5f * u, ui::with_alpha(ui::col::accent_hot, alpha));

    const float xs = 9 * u; // close X, top-right
    const ImVec2 xc(p1.x - pad - xs * 0.5f, p0.y + pad + ImGui::GetFontSize() * 0.5f);
    ImGui::PushTextWrapPos(ImGui::GetCursorPosX() + w - pad * 2 - 6 * u - xs * 2.5f);
    ImGui::TextUnformatted(g.message.c_str());
    ImGui::PopTextWrapPos();
    const bool hovered = ImGui::IsWindowHovered();
    const ImU32 xcol = hovered ? ui::col::text : ui::col::text2;
    dl->AddLine(xc - ImVec2(xs, xs) * 0.5f, xc + ImVec2(xs, xs) * 0.5f, xcol, 1.5f * u);
    dl->AddLine(xc + ImVec2(-xs, xs) * 0.5f, xc + ImVec2(xs, -xs) * 0.5f, xcol, 1.5f * u);

    const float life = 5.0f;
    const float left = std::clamp(1.0f - (age - 0.28f) / life, 0.0f, 1.0f);
    const float bar_w = (p1.x - p0.x - r * 2) * left;
    dl->AddRectFilled(ImVec2(p0.x + r, p1.y - 4 * u), ImVec2(p0.x + r + bar_w, p1.y - 3 * u),
        ui::with_alpha(ui::col::accent, 0.6f * alpha));
    if (hovered) {
        ImGui::SetMouseCursor(ImGuiMouseCursor_Hand);
    }
    if (hovered && ImGui::IsMouseClicked(ImGuiMouseButton_Left) && out < 0) {
        out = 0;
    }
    ImGui::End();
    ImGui::PopStyleColor();
    ImGui::PopStyleVar(3);

    if (!hovered || age < 0.28f) {
        age += dt;
    }
    if (out < 0 && age > 0.28f + life) {
        out = 0;
    }
    if (out >= 0) {
        out += dt;
        if (out_k <= 0.0f) {
            g.message.clear();
        }
    }
}

void draw_no_game()
{
    ImGui::Dummy(ImVec2(0, ImGui::GetFrameHeight()));
    ui::begin_card("no_game", ImVec2(0, 0), true);
    ImGui::TextUnformatted(tx("ELDEN RING bulunamadı", "ELDEN RING not found"));
    ui::text2(tx("Steam kütüphanelerinde eldenring.exe yok. Oyunun Game klasörünü seç.", "eldenring.exe was not found in your Steam libraries. Choose the game's Game folder."));
    if (ui::primary_button(tx("Klasör seç", "Choose folder"))) {
        choose_game_dir();
    }
    ui::end_card();
}

} // namespace

void save_settings()
{
    std::ostringstream o;
    o << "[manager]\ngame_dir = " << (g.game_dir ? u8(g.game_dir->native()) : "")
                              << "\nauto_backup = " << (g.auto_backup ? 1 : 0)
                              << "\ndetail_width = " << (int)g.detail_width
                              << "\ntext_size = " << g.text_size
                              << "\nafter_launch = " << g.after_launch
                              << "\nconfirm_delete = " << (g.confirm_delete ? 1 : 0)
                              << "\nbackup_keep = " << g.backup_keep
                              << "\nupdate_repo = " << g.update_repo
                              << "\ncoop_check = " << (g.coop_check ? 1 : 0)
                              << "\nguide_done = " << (g.guide_done ? 1 : 0)
                              << "\nanimations = " << (ui::animations ? 1 : 0)
                              << "\nlanguage = " << lang::code() << "\n";
    if (!g.eac_off_mods.empty()) { // "a|b": '|' is never in a file name
        o << "eac_off_mods = ";
        for (size_t i = 0; i < g.eac_off_mods.size(); ++i) {
            o << (i ? "|" : "") << g.eac_off_mods[i];
        }
        o << "\n";
    }
    mgr::write_text(g.settings, o.str());
}

void draw_empty_state(const char* title, const std::string& sentence, const std::vector<EmptyRow>& rows, bool mark, float below)
{
    const float line = ImGui::GetTextLineHeightWithSpacing();
    const float mark_h = ImGui::GetFontSize() * 3.2f, mark_room = mark_h + line * 0.3f + ImGui::GetStyle().ItemSpacing.y * 2;
    // Wrapped lines make the block taller than a line count says: use the height the last frame drew.
    ImGuiStorage* const storage = ImGui::GetStateStorage();
    const ImGuiID height_key = ImGui::GetID(title);
    const float text_h = storage->GetFloat(height_key, line * (rows.empty() ? 2.5f : 3.1f + (float)rows.size()));
    mark = mark && text_h + mark_room <= ImGui::GetContentRegionAvail().y - below; // a short panel keeps the text and drops the mark
    const float block_h = text_h + (mark ? mark_room : 0.0f);
    const float block_w = ImGui::GetContentRegionAvail().x;
    const float x0 = ImGui::GetCursorPosX();
    // Whole pixels: a fraction would round differently from line to line and make the text tremble.
    ImGui::SetCursorPosY(std::floor(ImGui::GetCursorPosY() + std::max(0.0f, (ImGui::GetContentRegionAvail().y - below - block_h) * 0.5f)));
    if (mark) {
        ImGui::SetCursorPosX(x0 + std::floor((block_w - mark_h) * 0.5f));
        ui::app_mark(mark_h, 0.4f);
        ImGui::Dummy(ImVec2(0, line * 0.3f));
    }
    const float top = ImGui::GetCursorPosY();
    // Broken into lines by hand: ImGui's own wrapping is left-aligned, which sits lopsided under a centred heading.
    const auto broken = [](const std::string& s, float width) {
        std::vector<std::string> lines(1);
        if (lang::chinese) { // no spaces to break at: ImGui knows where a line may end
            ImFont* const f = ImGui::GetFont();
            lines.clear();
            for (const char *at = s.c_str(), *const end = at + s.size(); at < end;) {
                const char* const cut = std::max(f->CalcWordWrapPositionA(ImGui::GetFontSize() / f->FontSize, at, end, width), at + 1);
                lines.emplace_back(at, cut);
                for (at = cut; at < end && *at == ' ';) {
                    ++at;
                }
            }
            return lines;
        }
        for (size_t at = 0; at < s.size();) {
            const size_t space = s.find(' ', at);
            const std::string word = s.substr(at, space == std::string::npos ? std::string::npos : space - at);
            at = space == std::string::npos ? s.size() : space + 1;
            if (!lines.back().empty() && ImGui::CalcTextSize((lines.back() + " " + word).c_str()).x > width) {
                lines.push_back(word);
            } else {
                lines.back() += (lines.back().empty() ? "" : " ") + word;
            }
            // A word wider than the panel (a long path) goes on in the next line, cut between characters.
            while (width > 0 && ImGui::CalcTextSize(lines.back().c_str()).x > width) {
                std::string& full = lines.back();
                size_t cut = 0;
                for (size_t next = 1; next < full.size(); ++next) {
                    if ((full[next] & 0xC0) == 0x80) {
                        continue;
                    }
                    if (ImGui::CalcTextSize(full.c_str(), full.c_str() + next).x > width) {
                        break;
                    }
                    cut = next;
                }
                if (!cut) {
                    break;
                }
                std::string rest = full.substr(cut);
                full.resize(cut);
                lines.push_back(std::move(rest));
            }
        }
        return lines;
    };
    const auto centre = [&](float width) { ImGui::SetCursorPosX(x0 + std::max(0.f, std::floor((block_w - width) * 0.5f))); };
    ImGui::PushFont(ui::title_font());
    for (const std::string& l : broken(title, block_w)) {
        centre(ImGui::CalcTextSize(l.c_str()).x);
        ImGui::TextUnformatted(l.c_str());
    }
    ImGui::PopFont();
    const ImVec2 gap = ImGui::GetStyle().ItemSpacing;
    ImGui::PushStyleVar(ImGuiStyleVar_ItemSpacing, ImVec2(gap.x, gap.y * 0.4f)); // the lines of one text stay together
    for (const std::string& l : broken(sentence, block_w)) {
        centre(ImGui::CalcTextSize(l.c_str()).x);
        ui::text2(l.c_str());
    }
    if (!rows.empty()) {
        ImGui::Dummy(ImVec2(0, line * 0.6f + gap.y * 0.6f));
    }
    const float gem = ImGui::GetTextLineHeight() * 0.42f + gap.x; // as ui::dot draws it
    for (size_t i = 0; i < rows.size(); ++i) {
        if (i) {
            ImGui::Dummy(ImVec2(0, gap.y * 0.2f));
        }
        const std::vector<std::string> lines = broken(rows[i].text, block_w - gem * 2);
        for (size_t k = 0; k < lines.size(); ++k) {
            centre(ImGui::CalcTextSize(lines[k].c_str()).x + (k ? 0.0f : gem));
            if (!k) {
                ui::dot(rows[i].tone);
                ImGui::SameLine();
            }
            ImGui::TextUnformatted(lines[k].c_str());
        }
    }
    storage->SetFloat(height_key, ImGui::GetCursorPosY() - top - ImGui::GetStyle().ItemSpacing.y);
    ImGui::PopStyleVar();
}

void choose_game_dir()
{
    auto picked = pick_paths(true, tx(L"ELDEN RING\\Game klasörünü seç", L"Choose the ELDEN RING\\Game folder"));
    if (picked.empty()) {
        return;
    }
    fs::path dir = picked[0];
    // Accept the "ELDEN RING" folder too: the exe lives in its Game subfolder.
    if (!is_game_dir(dir) && is_game_dir(dir / L"Game")) {
        dir /= L"Game";
    }
    if (!is_game_dir(dir)) {
        g.message = tx("Seçilen klasörde eldenring.exe yok.", "There is no eldenring.exe in the chosen folder.");
        return;
    }
    g.game_dir = dir;
    g.message.clear();
    save_settings();
    rescan_mods();
    refresh(true);
}

void app_init(HWND hwnd)
{
    g.hwnd = hwnd;
    model_gpu_warm();
    wchar_t buf[MAX_PATH * 2];
    GetModuleFileNameW(nullptr, buf, (DWORD)std::size(buf));
    g.exe_dir = fs::path(buf).parent_path();
    g.settings = g.exe_dir / L"manager.ini";

    auto bundled = mgr::read_file_version(g.exe_dir / L"dinput8.dll");
    g.bundled_version = bundled && bundled->product == L"Elden Mod Loader" ? bundled->version : 0;

    // Saved choice first, then Steam.
    const Ini ini = read_ini(g.settings);
    lang::use(lang::system_code());
    if (const auto* saved = ini_get(ini, "manager", "game_dir"); saved && is_game_dir(wide(*saved))) {
        g.game_dir = fs::path(wide(*saved));
    } else {
        g.game_dir = mgr::find_game_dir();
    }
    if (const auto* v = ini_get(ini, "manager", "auto_backup")) {
        g.auto_backup = *v == "1";
    }
    if (const auto* v = ini_get(ini, "manager", "coop_check")) {
        g.coop_check = *v != "0";
    }
    if (const auto* v = ini_get(ini, "manager", "detail_width")) {
        const int w = atoi(v->c_str());
        g.detail_width = w > 0 ? (float)std::clamp(w, 360, 760) : 0.0f;
    }
    if (const auto* v = ini_get(ini, "manager", "text_size")) {
        const int size = atoi(v->c_str());
        g.text_size = size == 90 || size == 115 ? size : 100;
        set_text_scale(g.text_size / 100.0f);
    }
    if (const auto* v = ini_get(ini, "manager", "after_launch")) {
        g.after_launch = std::clamp(atoi(v->c_str()), 0, 3);
    }
    if (const auto* v = ini_get(ini, "manager", "update_repo")) {
        g.update_repo = mgr::parse_github_repo(*v);
    }
    if (const auto* v = ini_get(ini, "manager", "eac_off_mods")) {
        std::stringstream names(*v);
        for (std::string name; std::getline(names, name, '|');) {
            if (!name.empty()) {
                g.eac_off_mods.push_back(name);
            }
        }
    }
    if (const auto* v = ini_get(ini, "manager", "guide_done")) {
        g.guide_done = *v == "1";
    }
    if (const auto* v = ini_get(ini, "manager", "confirm_delete")) {
        g.confirm_delete = *v != "0";
    }
    if (const auto* v = ini_get(ini, "manager", "backup_keep")) {
        g.backup_keep = std::clamp(atoi(v->c_str()), 3, 20);
    }
    if (const auto* v = ini_get(ini, "manager", "animations")) {
        ui::animations = *v != "0";
    }
    if (const auto* v = ini_get(ini, "manager", "language")) {
        lang::use(*v);
    }
    // %APPDATA% from the environment, so tests can point the manager at a fake one.
    if (DWORD n = GetEnvironmentVariableW(L"APPDATA", buf, (DWORD)std::size(buf)); n && n < std::size(buf)) {
        g.save_root = fs::path(buf) / L"EldenRing";
        g.backups_root = fs::path(buf) / L"EldenModManager" / L"save_backups";
        g.previews_dir = fs::path(buf) / L"EldenModManager" / L"previews";
        g.originals_dir = fs::path(buf) / L"EldenModManager" / L"originals";
        g.library_file = fs::path(buf) / L"EldenModManager" / L"library.ini";
        g.library = mgr::load_library(g.library_file);
    }
    if (g.game_dir) {
        mgr::restore_cut_installs(*g.game_dir);
        std::thread([store = g.originals_dir, file = *g.game_dir / L"regulation.bin"] { mgr::keep_original(store, file); }).detach();
    }
    std::thread(mgr::clean_install_temp).detach(); // may be gigabytes
    rescan_saves();
    rescan_mods();
    refresh(true);
    crash_hunt_resume();
}

void app_background()
{
    refresh();
    launch_poll();
    crash_hunt_poll();
    randomizer_poll();
}

void app_drop(const std::vector<std::wstring>& paths)
{
    g.drag_over = false;
    install_paths(std::vector<fs::path>(paths.begin(), paths.end()));
}

void app_drag_over(bool over)
{
    g.drag_over = over;
}

bool want_search_focus = false;

void set_language(const char* code)
{
    if (strcmp(code, lang::code()) == 0) {
        return;
    }
    lang::use(code);
    save_settings();
    coop_update_forget_status();
    self_update_forget_status();
    updates_forget_status();
    if (g.game_dir) {
        refresh_clicked();
        rescan_external();
        refresh(true);
    }
    g.message.clear();
}

bool mods_held(bool coop)
{
    // The co-op launcher goes around EAC, so there only a loader that is put away stops the mods.
    return g.eac.state == mgr::EacState::On && (!coop || g.loader == mgr::LoaderState::Missing);
}

std::string held_text()
{
    return tx("0 mod etkin  ·  EAC açık", "0 mods active  ·  EAC on");
}

void refresh_clicked()
{
    release_preview();
    coop_reload();
    rescan_mods();
    if (g.tab == TabOther) {
        rescan_external();
    } else if (g.tab == TabSaves) {
        rescan_saves();
    }
    g.message = tx("Liste yenilendi, ", "List refreshed, ") + std::to_string(g.mods.size()) + tx_n(g.mods.size(), " mod bulundu.", " mod found.", " mods found.");
}

// Ctrl+1..7 tabs, Ctrl+F search, F5 refresh. Ignored while a popup is open or text is being typed (except Ctrl+F).
static void handle_shortcuts()
{
    const ImGuiIO& io = ImGui::GetIO();
    if (ImGui::IsPopupOpen(nullptr, ImGuiPopupFlags_AnyPopupId | ImGuiPopupFlags_AnyPopupLevel)) {
        return;
    }
    if (io.KeyCtrl && ImGui::IsKeyPressed(ImGuiKey_F, false) && (g.tab == TabMods || g.tab == TabItems || g.tab == TabCoop)) {
        want_search_focus = true;
    }
    if (io.WantTextInput) {
        return;
    }
    if (ImGui::IsKeyPressed(ImGuiKey_F5, false)) {
        refresh_clicked();
    }
    if (io.KeyCtrl) {
        for (int i = 0; i < 7; ++i) {
            if (ImGui::IsKeyPressed((ImGuiKey)(ImGuiKey_1 + i), false) && g.tab != i) {
                open_tab(i);
            }
        }
    }
}

void app_frame()
{
    handle_shortcuts();
    const ImGuiIO& io = ImGui::GetIO();
    g.toast_lift = ImGui::GetFrameHeight() + ImGui::GetFontSize() / 17.0f * 26; // a panel's button row, its margin and a gap
    if (ImGui::GetTime() >= g.next_refresh) {
        refresh();
        g.next_refresh = ImGui::GetTime() + 1.0;
    }

    ImGui::SetNextWindowPos(ImVec2(0, 0));
    ImGui::SetNextWindowSize(io.DisplaySize);
    ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(0, 0));
    ImGui::Begin("main", nullptr, ImGuiWindowFlags_NoDecoration | ImGuiWindowFlags_NoMove | ImGuiWindowFlags_NoSavedSettings
        | ImGuiWindowFlags_NoBringToFrontOnFocus);
    ImGui::PopStyleVar();

    const float u = ImGui::GetFontSize() / 17.0f;
    draw_backdrop();
    const float head = draw_header();
    const float foot = footer_height();
    // While mods are being written nothing on the page or the footer takes clicks. It looks the same: the progress card says why.
    const bool busy = mods_busy();
    ImGui::PushStyleVar(ImGuiStyleVar_DisabledAlpha, 1.0f);
    ImGui::BeginDisabled(busy);
    ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(36 * u, 14 * u));
    ImGui::PushStyleColor(ImGuiCol_ChildBg, ImVec4(0, 0, 0, 0));
    ImGui::BeginChild("page", ImVec2(0, ImGui::GetContentRegionAvail().y - foot), ImGuiChildFlags_AlwaysUseWindowPadding, ImGuiWindowFlags_NoScrollbar | ImGuiWindowFlags_NoScrollWithMouse);
    ImGui::PopStyleColor();
    ImGui::PopStyleVar();

    // Page switch: the old page drifts a little way off in the direction the tabs lie and dims out under a veil of the
    // ground colour (110 ms); the new page then slides in from that side and rises, ease-out-quint, while the veil
    // lifts off it faster than it settles (360 ms). The page moves as one piece: it is drawn inside a child that is
    // shifted, so widths do not change on the way.
    static int shown_tab = -1, from_tab = -1;
    static double switched = -10;
    static float side = 1.0f;
    const double now = ImGui::GetTime();
    if (shown_tab != g.tab) {
        if (shown_tab != -1 && ui::animations) {
            from_tab = shown_tab;
            switched = now;
            side = g.tab > shown_tab ? 1.0f : -1.0f;
            ui::reveal_restart();
        }
        shown_tab = g.tab;
    }
    const float since = (float)(now - switched);
    const bool leaving = false;
    float fade = 1.0f, dx = 0.0f, rise = 0.0f;
    if (leaving) {
        const float t = since / 0.11f;
        fade = 1.0f - t;
        dx = -side * 22.0f * t * t;
    } else if (since < 0.30f) {
        const float t = since / 0.30f;
        fade = 1.0f - std::pow(1.0f - t, 3.0f);
        rise = 6.0f * (1.0f - fade);
    }
    const int want_tab = g.tab;
    if (leaving) {
        g.tab = from_tab; // draw the old page while it dims
    }
    const ImVec2 page0 = ImGui::GetWindowPos(), page1 = page0 + ImGui::GetWindowSize();
    ImVec2 room = ImGui::GetContentRegionAvail();
    if (g.tab == TabSettings || (g.tab == TabCoop && coop_wide_page())) {
        room.x += ImGui::GetStyle().ScrollbarSize; // its scrollbar goes into the page margin, so the cards keep both sides
    }
    ImGui::SetCursorPos(ImVec2(ImGui::GetCursorPosX() + std::floor(dx * u), ImGui::GetCursorPosY() + std::floor(rise * u)));
    ImGui::PushStyleColor(ImGuiCol_ChildBg, ImVec4(0, 0, 0, 0));
    ImGui::BeginChild("slide", room, ImGuiChildFlags_None, ImGuiWindowFlags_NoScrollbar | ImGuiWindowFlags_NoScrollWithMouse);
    ImGui::PopStyleColor();

    if (!g.game_dir) {
        draw_page_title(tx("Kurulum", "Setup"), tx("Oyun klasörünü seç", "Choose the game folder"), false);
        draw_no_game();
    } else {
        const char* titles[] = { tx("Modlarım", "My Mods"), tx("Harici Modlar", "External Mods"), tx("Kayıtlar", "Saves"), tx("Eşya Ver", "Give Items"), tx("Co-op"), tx("Günlük", "Log"), tx("Ayarlar", "Settings") };
        int on = 0;
        for (const auto& m : g.mods) {
            on += m.enabled ? 1 : 0;
        }
        const std::string subtitles[] = { mods_held(false) && !g.mods.empty() ? held_text() : std::to_string(g.mods.size()) + tx_n(g.mods.size(), " mod  ·  ", " mod  ·  ", " mods  ·  ") + std::to_string(on) + tx(" açık", " on"),
            tx("Loader dışından kurulan modlar", "Mods installed outside the loader"), tx("Kayıt dosyaları ve yedekler", "Save files and backups"), tx("Açık oyundaki karakterine eşya ver", "Give items to your character in the running game"),
            tx("Co-op modları, şifresi ve ayarları", "Co-op mods, password and settings"), tx("Son oyun oturumunun kaydı", "Record of the last game session"), tx("Görünüm, davranış, yedekler ve profiller", "Appearance, behavior, backups and profiles") };
        const bool settings = g.tab == TabSettings || g.tab == TabCoop; // no mod folder buttons or status cards there
        draw_page_title(titles[g.tab], subtitles[g.tab], !settings);
        if (!settings) {
            draw_status_cards();
            ImGui::Dummy(ImVec2(0, 8 * u));
        }
        const float h = ImGui::GetContentRegionAvail().y;
        switch (g.tab) {
        case TabMods: draw_mods(h); break;
        case TabOther: draw_other_mods(h); break;
        case TabSaves: draw_saves(h); break;
        case TabItems: draw_items(h); break;
        case TabCoop: draw_coop(h); break;
        case TabLog: draw_log(h); break;
        case TabSettings: draw_settings(h); break;
        }
    }
    if (leaving && g.tab == from_tab) {
        g.tab = want_tab;
    }
    ImGui::EndChild(); // slide
    if (fade < 0.999f) { // over the page's cards too (they are child windows), only while it changes
        draw_page_veil(page0, page1, 1.0f - fade);
    }
    ImGui::EndChild();
    draw_footer(foot);
    ImGui::EndDisabled();
    ImGui::PopStyleVar();
    (void)head;

    draw_drop_overlay();
    draw_install_progress();
    randomizer_poll();
    updates_poll();
    self_update_poll();
    nexus_poll();
    draw_nexus_dialog();
    draw_previous_dialog();
    coop_update_poll();
    draw_modals();
    draw_merge_window();
    draw_crash_hunt();
    draw_guide();
    draw_eac_modal();
    ImGui::End();
    draw_toast();
    draw_easter_egg();
    // Opening: the whole window rises out of the dark over 0.7 s, like a menu fading in.
    const float opening = ui::animations ? 1.0f - std::clamp((float)ImGui::GetTime() / 0.7f, 0.0f, 1.0f) : 0.0f;
    if (opening > 0.0f) {
        draw_page_veil(ImVec2(0, 0), io.DisplaySize, opening * opening);
    }
}
