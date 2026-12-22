// Mod updates: a mod can be linked to a GitHub repository; its newest release is compared with the version the user has.
// Checks run on a worker thread: when the manager starts (a link not checked for 12 hours) and on demand.
#include "lang.h"
#include "app_state.h"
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
std::mutex g_mutex;
struct Reply {
    std::string key, repo, tag, error;
};
std::vector<Reply> g_replies;
std::vector<std::future<void>> g_jobs;
std::set<std::string> g_busy;
std::map<std::string, std::string> g_status; // key -> the last thing to tell about it
std::map<std::string, bool> g_status_bad;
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

void start_check(const std::string& key)
{
    const auto it = g_src.find(key);
    if (it == g_src.end() || g_busy.count(key)) {
        return;
    }
    g_busy.insert(key);
    g_status[key] = tx("Kontrol ediliyor…", "Checking…");
    g_status_bad[key] = false;
    g_jobs.push_back(std::async(std::launch::async, [key, repo = it->second.repo] {
        Reply r { key, repo, "", "" };
        r.tag = mgr::fetch_latest_tag(repo, r.error);
        std::lock_guard<std::mutex> lock(g_mutex);
        g_replies.push_back(std::move(r));
    }));
}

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

} // namespace

void updates_poll()
{
    if (!g_loaded) {
        g_loaded = true;
        if (const fs::path f = sources_file(); !f.empty()) {
            g_src = mgr::load_sources(f);
        }
        const long long now = (long long)std::time(nullptr);
        for (const auto& [key, s] : g_src) {
            if (now - s.checked > 12 * 3600) {
                start_check(key);
            }
        }
    }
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
}

bool mod_has_update(const mgr::ModEntry& m)
{
    const auto it = g_src.find(mgr::source_key(m.kind, m.name));
    return it != g_src.end() && mgr::update_available(it->second);
}

void draw_update_section(const mgr::ModEntry& m)
{
    const std::string key = mgr::source_key(m.kind, m.name);
    const float u = ImGui::GetFontSize() / 17.0f;
    ImGui::PushID("updates");
    ImGui::PushFont(ui::small_font());
    ui::text2(tx("Güncelleme", "Updates"));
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
        ImGui::InputTextWithHint("##link", tx("GitHub bağlantısı (github.com/kullanıcı/mod)", "GitHub link (github.com/user/mod)"), link, sizeof(link));
        const std::string repo = mgr::parse_github_repo(link);
        if (ui::button(tx("Bağla ve kontrol et", "Link and check"), !repo.empty())) {
            g_src[key].repo = repo;
            save_links();
            start_check(key);
            link[0] = 0;
        }
        if (link[0] && repo.empty()) {
            ImGui::PushStyleColor(ImGuiCol_Text, ImGui::ColorConvertU32ToFloat4(ui::col::orange));
            ImGui::TextWrapped("%s", tx("GitHub bağlantısı gibi görünmüyor", "This does not look like a GitHub link"));
            ImGui::PopStyleColor();
        } else if (!link[0]) {
            ImGui::PushFont(ui::small_font());
            ImGui::PushTextWrapPos(0);
            ui::text2(tx("Yeni sürüm çıkınca burada ve listede görünür. Yalnızca GitHub yayınları desteklenir.", "New versions show here and in the list. Only GitHub releases are supported."));
            ImGui::PopTextWrapPos();
            ImGui::PopFont();
        }
        ImGui::Dummy(ImVec2(0, 2 * u));
        ImGui::PopID();
        return;
    }
    mgr::ModSource& s = it->second;
    const bool busy = g_busy.count(key) > 0;
    ImGui::TextUnformatted(s.repo.c_str());
    ImGui::PushFont(ui::small_font());
    ui::text2(tx("Kurulu sürüm", "Installed version"));
    ImGui::PopFont();
    static char ver[80] = "";
    if (g_ver_key != key) {
        g_ver_key = key;
        snprintf(ver, sizeof(ver), "%s", s.known.c_str());
    }
    ImGui::SetNextItemWidth(160 * u);
    if (ImGui::InputText("##ver", ver, sizeof(ver)) && s.known != ver) {
        s.known = ver;
        save_links();
    }
    ImGui::SameLine();
    ui::text2(s.latest.empty() ? tx("Son sürüm: henüz bilinmiyor", "Latest version: not known yet") : (tx("Son sürüm: ", "Latest version: ") + s.latest).c_str());
    const bool update = mgr::update_available(s);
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
    if (ui::button(tx("Şimdi kontrol et", "Check now"), !busy)) {
        start_check(key);
    }
    beside(update ? tx("İndirme sayfasını aç", "Open download page") : tx("Sayfayı aç", "Open page"));
    if (ui::button(update ? tx("İndirme sayfasını aç", "Open download page") : tx("Sayfayı aç", "Open page"))) {
        const std::wstring url = L"https://github.com/" + std::wstring(s.repo.begin(), s.repo.end()) + L"/releases/latest";
        ShellExecuteW(g.hwnd, L"open", url.c_str(), nullptr, nullptr, SW_SHOWNORMAL);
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
