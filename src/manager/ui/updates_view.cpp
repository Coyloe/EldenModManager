// A mod's version and its page: a Nexus Mods page or a GitHub repository, linked by hand or by installing a Nexus download.
// The newest version is compared with the one the user has, on a worker thread: when the manager starts (a link not checked
// for 12 hours) and on demand. The Nexus edition (EMM_OFFLINE) keeps and opens the links but never goes online.
#include "manager/lang.h"
#include "app_state.h"
#include "manager/core/nexus.h"
#include "manager/core/previous.h"
#include "manager/core/updates.h"
#include "theme.h"

#include <ctime>
#include <future>
#include <imgui.h>
#include <mutex>
#include <set>
#include <shellapi.h>

namespace {

mgr::Sources g_src;
bool g_loaded = false;
#ifndef EMM_OFFLINE
std::mutex g_mutex;
struct Reply {
    std::string key, repo, tag, error;
};
std::vector<Reply> g_replies;
std::vector<std::future<void>> g_jobs;
struct Changes { // what the author wrote about the versions newer than the user's
    std::future<std::optional<std::vector<mgr::NexusChange>>> job;
    std::optional<std::vector<mgr::NexusChange>> notes; // nullopt: Nexus did not say
    int drawn = -2; // the last frame it was on screen
};
std::map<std::string, Changes> g_changes; // "nexus:1836 1.1.1 1.1.2": the page, the user's version, the newest
#endif
std::set<std::string> g_busy;
std::map<std::string, std::string> g_status; // key -> the last thing to tell about it
std::map<std::string, bool> g_status_bad;
constexpr char k_unknown_version[] = "?"; // gone back to a version nobody named: any known one is newer
std::string g_ver_key; // the mod the "Installed version" box was filled for

fs::path sources_file()
{
    return g.library_file.empty() ? fs::path() : g.library_file.parent_path() / L"sources.txt";
}

void save_links()
{
    if (const fs::path f = sources_file(); !f.empty()) {
        mgr::save_sources(f, g_src);
    }
}

#ifdef EMM_OFFLINE
void start_check(const std::string&) { }
#else
// GitHub is asked once per mod, Nexus once for all of them together.
void start_checks(const std::vector<std::string>& keys)
{
    std::map<int, std::vector<std::string>> nexus;
    for (const std::string& key : keys) {
        const auto it = g_src.find(key);
        if (it == g_src.end() || !g_busy.insert(key).second) {
            continue;
        }
        g_status[key] = tx("Kontrol ediliyor…", "Checking…");
        g_status_bad[key] = false;
        if (const int mod = mgr::nexus_mod_of(it->second.repo)) {
            nexus[mod].push_back(key);
            continue;
        }
        g_jobs.push_back(std::async(std::launch::async, [key, repo = it->second.repo] {
            Reply r { key, repo, "", "" };
            r.tag = mgr::fetch_latest_tag(repo, r.error);
            std::lock_guard<std::mutex> lock(g_mutex);
            g_replies.push_back(std::move(r));
        }));
    }
    if (nexus.empty()) {
        return;
    }
    g_jobs.push_back(std::async(std::launch::async, [nexus] {
        std::vector<int> mods;
        for (const auto& [mod, linked] : nexus) {
            mods.push_back(mod);
        }
        std::string error;
        const auto versions = mgr::fetch_nexus_versions(mods, error);
        std::lock_guard<std::mutex> lock(g_mutex);
        for (const auto& [mod, linked] : nexus) {
            const auto v = versions.find(mod);
            for (const std::string& key : linked) {
                g_replies.push_back({ key, "nexus:" + std::to_string(mod), v == versions.end() ? "" : v->second,
                    v != versions.end() ? "" : !error.empty() ? error : tx("Bu mod Nexus'ta bulunamadı.", "This mod was not found on Nexus.") });
            }
        }
    }));
}

void start_check(const std::string& key) { start_checks({ key }); }

void apply_reply(const Reply& r)
{
    g_busy.erase(r.key);
    const auto it = g_src.find(r.key);
    if (it == g_src.end()) {
        return; // unlinked while it ran
    }
    if (it->second.repo != r.repo) { // linked to another repository while it ran: ask about that one
        start_check(r.key);
        return;
    }
    auto& s = it->second;
    if (r.tag.empty()) {
        g_status[r.key] = r.error;
        g_status_bad[r.key] = true;
        return;
    }
    s.latest = r.tag;
    s.checked = (long long)std::time(nullptr);
    g_status_bad[r.key] = false;
    if (s.known.empty()) { // first check: the version the user has is not known, so today's newest counts
        s.known = r.tag;
        g_status[r.key] = tx("Bağlandı. Kurulu sürüm ", "Linked. Installed version assumed to be ") + r.tag + tx(" olarak kabul edildi; farklıysa aşağıdan düzelt.", "; if it is different, fix it below.");
    } else if (mgr::update_available(s)) {
        g_status[r.key] = tx("Yeni sürüm var: ", "New version available: ") + r.tag;
    } else {
        g_status[r.key] = tx("Güncel.", "Up to date.");
    }
    save_links();
}
#endif

std::string with_v(const std::string& version) // "1.2" -> "v1.2"
{
    return !version.empty() && isdigit((unsigned char)version[0]) ? "v" + version : version;
}

mgr::ModSource* source_of(const mgr::ModEntry& m)
{
    const auto it = g_src.find(mgr::source_key(m.kind, m.name));
    return it == g_src.end() ? nullptr : &it->second;
}

} // namespace

std::string mod_version(const mgr::ModEntry& m)
{
    if (const mgr::ModSource* s = source_of(m); s && !s->known.empty() && s->known != k_unknown_version) {
        return with_v(s->known);
    }
    const auto it = g.dll_versions.find(m.name);
    return m.kind == mgr::ModKind::Dll && it != g.dll_versions.end() ? with_v(it->second) : "";
}

bool mod_has_page(const mgr::ModEntry& m) { return source_of(m) != nullptr; }

int mod_nexus_page(const mgr::ModEntry& m)
{
    const mgr::ModSource* const s = source_of(m);
    return s ? mgr::nexus_mod_of(s->repo) : 0;
}

std::vector<InstalledMod> installed_mods()
{
    std::vector<InstalledMod> out;
    for (const auto& m : g.mods) {
        const mgr::ModSource* const s = source_of(m);
        out.push_back({ m.name, s && s->known != k_unknown_version ? s->known : "", s ? mgr::nexus_mod_of(s->repo) : 0, m.enabled });
    }
    return out;
}

void open_mod_page(const mgr::ModEntry& m, bool files)
{
    if (const mgr::ModSource* s = source_of(m)) {
        ShellExecuteW(g.hwnd, L"open", mgr::mod_link_page(s->repo, files && mgr::update_available(*s)).c_str(), nullptr, nullptr, SW_SHOWNORMAL);
    }
}

// A Nexus download was installed: the mod is linked to its page, with this file's version.
void updates_installed(mgr::ModKind kind, const std::string& name, int nexus_mod, const std::string& version)
{
    if (!nexus_mod) {
        return;
    }
    const std::string key = mgr::source_key(kind, name), repo = "nexus:" + std::to_string(nexus_mod);
    mgr::ModSource& s = g_src[key];
    if (!s.repo.empty() && !mgr::nexus_mod_of(s.repo)) {
        return; // the user chose to follow its GitHub page
    }
    if (s.repo != repo) {
        s = {};
        s.repo = repo;
    }
    s.known = version;
    g_ver_key.clear();
    save_links();
    start_check(key);
}

// Gone back to a kept version ("" when it is not known).
void updates_swap_version(const mgr::ModEntry& m, const std::string& now)
{
    const std::string key = mgr::source_key(m.kind, m.name);
    if (mgr::ModSource* s = source_of(m)) {
        s->known = now.empty() ? k_unknown_version : now;
        g_status.erase(key);
        g_ver_key.clear();
        save_links();
    }
}

void updates_poll()
{
    if (!g_loaded) {
        g_loaded = true;
        if (const fs::path f = sources_file(); !f.empty()) {
            g_src = mgr::load_sources(f);
        }
#ifndef EMM_OFFLINE
        const long long now = (long long)std::time(nullptr);
        std::vector<std::string> old;
        for (const auto& [key, s] : g_src) {
            if (now - s.checked > 12 * 3600) {
                old.push_back(key);
            }
        }
        start_checks(old);
#endif
    }
#ifndef EMM_OFFLINE
    std::vector<Reply> done;
    {
        std::lock_guard<std::mutex> lock(g_mutex);
        done.swap(g_replies);
    }
    for (const auto& r : done) {
        apply_reply(r);
    }
    g_jobs.erase(std::remove_if(g_jobs.begin(), g_jobs.end(),
                     [](std::future<void>& f) { return f.wait_for(std::chrono::seconds(0)) == std::future_status::ready; }),
        g_jobs.end());
#endif
}

bool mod_has_update(const mgr::ModEntry& m)
{
#ifdef EMM_OFFLINE
    (void)m; // what another edition learned earlier may be long out of date
    return false;
#else
    const mgr::ModSource* s = source_of(m);
    return s && mgr::update_available(*s);
#endif
}

void draw_changes(const mgr::ModEntry& m, bool open)
{
#ifdef EMM_OFFLINE
    (void)m;
    (void)open;
#else
    const mgr::ModSource* const s = source_of(m);
    const int mod = s ? mgr::nexus_mod_of(s->repo) : 0;
    if (!mod || !mgr::update_available(*s)) {
        return;
    }
    const std::string key = s->repo + " " + s->known + " " + s->latest;
    Changes& c = g_changes[key];
    const int frame = ImGui::GetFrameCount();
    if (!c.notes && !c.job.valid() && c.drawn < frame - 1) { // when the mod is picked; picked again, only if there was no answer
        c.job = std::async(std::launch::async, [mod, known = s->known] { return mgr::fetch_nexus_changes(mod, known); });
    }
    c.drawn = frame;
    if (c.job.valid() && c.job.wait_for(std::chrono::seconds(0)) == std::future_status::ready) {
        c.notes = c.job.get();
        for (const mgr::NexusChange& v : c.notes ? *c.notes : std::vector<mgr::NexusChange> {}) {
            for (const std::string& line : v.lines) {
                ui::need_glyphs(line);
            }
        }
    }
    ImGui::PushID(m.name.c_str());
    open = ui::section_header("changes", tx("Neler değişti", "What changed"), open);
    ImGui::PopID();
    if (!open) {
        return;
    }
    if (c.job.valid() || !c.notes || c.notes->empty()) {
        ImGui::PushFont(ui::small_font());
        ImGui::PushTextWrapPos(0);
        ui::text2(c.job.valid() ? tx("Yazarın notları alınıyor…", "Getting the author's notes…")
            : !c.notes          ? tx("Yazarın notları okunamadı.", "The author's notes could not be read.")
                                : tx("Yazar bu sürüm için not yazmamış.", "The author wrote no notes for this version."));
        ImGui::PopTextWrapPos();
        ImGui::PopFont();
        return;
    }
    constexpr size_t k_lines = 8, k_letters = 900; // together, so that the rest of the panel stays in sight
    size_t lines = 0, letters = 0, left = 0;
    for (const mgr::NexusChange& v : *c.notes) {
        bool named = false;
        for (const std::string& line : v.lines) {
            if (lines >= k_lines || (lines && letters + line.size() > k_letters)) {
                ++left;
                continue;
            }
            if (!named) {
                named = true;
                ui::text2(with_v(v.version).c_str());
            }
            ui::bullet_text(line.c_str());
            ++lines;
            letters += line.size();
        }
    }
    if (left) {
        ui::text2(("+ " + std::to_string(left) + tx_n(left, " not daha, modun sayfasında", " more on the mod's page", " more on the mod's page")).c_str());
    }
#endif
}

void draw_update_section(const mgr::ModEntry& m)
{
    const std::string key = mgr::source_key(m.kind, m.name);
    const float u = ImGui::GetFontSize() / 17.0f;
    ImGui::PushID("updates");
    ImGui::PushFont(ui::small_font());
    ui::text2(tx("Sürüm ve sayfa", "Version and page"));
    ImGui::PopFont();
    const auto it = g_src.find(key);
    if (it == g_src.end()) {
        static std::string link_key;
        static char link[200] = "";
        if (link_key != key) { // another mod: its own empty box
            link_key = key;
            link[0] = 0;
        }
        ImGui::SetNextItemWidth(-1);
        ImGui::InputTextWithHint("##link", tx("Nexus ya da GitHub bağlantısı", "Nexus or GitHub link"), link, sizeof(link));
        const std::string repo = mgr::parse_mod_link(link);
#ifdef EMM_OFFLINE
        const char* const go = tx("Bağla", "Link");
        const char* const what = tx("Modun sayfası buradan tek tıkla açılır. Nexus'tan indirilen modlar kurulurken kendiliğinden bağlanır.", "Opens the mod's page from here with one click. Mods downloaded from Nexus are linked when you install them.");
#else
        const char* const go = tx("Bağla ve kontrol et", "Link and check");
        const char* const what = tx("Yeni sürüm çıkınca burada ve listede görünür. Nexus'tan indirilen modlar kurulurken kendiliğinden bağlanır.", "New versions show here and in the list. Mods downloaded from Nexus are linked when you install them.");
#endif
        if (ui::button(go, !repo.empty())) {
            g_src[key].repo = repo;
            save_links();
            start_check(key);
            link[0] = 0;
        }
        if (link[0] && repo.empty()) {
            ImGui::PushStyleColor(ImGuiCol_Text, ImGui::ColorConvertU32ToFloat4(ui::col::orange));
            ImGui::TextWrapped("%s", tx("Elden Ring'in Nexus sayfası ya da GitHub bağlantısı gibi görünmüyor", "This does not look like an Elden Ring page on Nexus or a GitHub link"));
            ImGui::PopStyleColor();
        } else if (!link[0]) {
            ImGui::PushFont(ui::small_font());
            ImGui::PushTextWrapPos(0);
            ui::text2(what);
            ImGui::PopTextWrapPos();
            ImGui::PopFont();
        }
        ImGui::Dummy(ImVec2(0, 2 * u));
        ImGui::PopID();
        return;
    }
    mgr::ModSource& s = it->second;
    const bool busy = g_busy.count(key) > 0;
    const int nexus = mgr::nexus_mod_of(s.repo);
    ImGui::TextUnformatted((nexus ? "Nexus Mods  ·  " + std::to_string(nexus) : "GitHub  ·  " + s.repo).c_str());
    ImGui::PushFont(ui::small_font());
    ui::text2(tx("Kurulu sürüm", "Installed version"));
    ImGui::PopFont();
    static char ver[80] = "";
    if (g_ver_key != key) {
        g_ver_key = key;
        snprintf(ver, sizeof(ver), "%s", s.known == k_unknown_version ? "" : s.known.c_str());
    }
    ImGui::SetNextItemWidth(160 * u);
    if (ImGui::InputText("##ver", ver, sizeof(ver)) && s.known != ver) {
        s.known = ver;
        save_links();
    }
#ifdef EMM_OFFLINE
    const bool update = false;
#else
    ImGui::SameLine();
    ui::text2(s.latest.empty() ? tx("Son sürüm: henüz bilinmiyor", "Latest version: not known yet") : (tx("Son sürüm: ", "Latest version: ") + s.latest).c_str());
    const bool update = mgr::update_available(s);
#endif
    if (const auto st = g_status.find(key); st != g_status.end() && !st->second.empty()) {
        const bool bad = g_status_bad[key];
        ImGui::PushStyleColor(ImGuiCol_Text, ImGui::ColorConvertU32ToFloat4(bad ? ui::col::orange : update ? ui::col::accent : ui::col::text2));
        ImGui::TextWrapped("%s", st->second.c_str());
        ImGui::PopStyleColor();
    } else if (update) {
        ImGui::PushStyleColor(ImGuiCol_Text, ImGui::ColorConvertU32ToFloat4(ui::col::accent));
        ImGui::TextWrapped(tx("Yeni sürüm var: %s", "New version available: %s"), s.latest.c_str());
        ImGui::PopStyleColor();
    }
    // The detail panel is narrow: a button that does not fit beside the last one starts a new row.
    const float right = ImGui::GetCursorScreenPos().x + ImGui::GetContentRegionAvail().x;
    const auto beside = [right](const char* label) {
        const ImGuiStyle& st = ImGui::GetStyle();
        if (ImGui::GetItemRectMax().x + st.ItemSpacing.x + ImGui::CalcTextSize(label).x + st.FramePadding.x * 2 <= right) {
            ImGui::SameLine();
        }
    };
#ifdef EMM_OFFLINE
    (void)busy;
#else
    if (ui::button(tx("Şimdi kontrol et", "Check now"), !busy)) {
        start_check(key);
    }
    beside(update ? tx("İndirme sayfasını aç", "Open download page") : tx("Sayfayı aç", "Open page"));
#endif
    if (ui::button(update ? tx("İndirme sayfasını aç", "Open download page") : tx("Sayfayı aç", "Open page"))) {
        open_mod_page(m);
    }
    if (update) {
        beside(tx("Güncelledim", "I updated it"));
        if (ui::button(tx("Güncelledim", "I updated it"))) {
            s.known = s.latest;
            snprintf(ver, sizeof(ver), "%s", s.known.c_str());
            g_status[key] = tx("Güncel.", "Up to date.");
            save_links();
        }
    }
    beside(tx("Bağlantıyı kaldır", "Remove link"));
    if (ui::button(tx("Bağlantıyı kaldır", "Remove link"))) {
        g_src.erase(key);
        g_status.erase(key);
        g_ver_key.clear();
        save_links();
    }
    ImGui::Dummy(ImVec2(0, 2 * u));
    ImGui::PopID();
}

void updates_rename_mod(const mgr::ModEntry& m, const std::string& new_name)
{
    mgr::rename_source(g_src, m.kind, m.name, new_name);
    g_status.erase(mgr::source_key(m.kind, m.name));
    g_status.erase(mgr::source_key(m.kind, new_name));
    g_ver_key.clear();
    save_links();
}

void updates_remove_mod(const mgr::ModEntry& m)
{
    g_src.erase(mgr::source_key(m.kind, m.name));
    g_status.erase(mgr::source_key(m.kind, m.name));
    g_ver_key.clear();
    save_links();
}

void updates_forget_status()
{
    g_status.clear();
    g_status_bad.clear();
}
