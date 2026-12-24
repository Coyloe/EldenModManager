#include "manager/lang.h"
#include "manager/core/updates.h"
#include "manager/core/nexus.h"

#include <algorithm>
#include <cctype>
#include <cstring>
#include <fstream>
#include <sstream>
#include <windows.h>
#ifndef EMM_OFFLINE
#include <winhttp.h>
#endif

namespace mgr {

std::string source_key(ModKind kind, const std::string& name)
{
    std::string k = (kind == ModKind::Dll ? "d:" : "f:") + name;
    std::transform(k.begin(), k.end(), k.begin(), [](unsigned char c) { return (char)std::tolower(c); });
    return k;
}

static bool name_char(char c)
{
    return std::isalnum((unsigned char)c) || c == '-' || c == '_' || c == '.';
}

std::string parse_github_repo(const std::string& text)
{
    std::string s = text;
    const auto trim = [](std::string& x) {
        while (!x.empty() && std::isspace((unsigned char)x.back())) x.pop_back();
        while (!x.empty() && std::isspace((unsigned char)x.front())) x.erase(x.begin());
    };
    trim(s);
    for (const char* p : { "https://", "http://" }) {
        if (s.rfind(p, 0) == 0) {
            s.erase(0, strlen(p));
        }
    }
    for (const char* p : { "www.github.com/", "github.com/" }) {
        if (s.rfind(p, 0) == 0) {
            s.erase(0, strlen(p));
        }
    }
    const size_t a = s.find('/');
    if (a == std::string::npos || a == 0) {
        return "";
    }
    const std::string owner = s.substr(0, a);
    size_t b = s.find_first_of("/?#", a + 1);
    std::string repo = s.substr(a + 1, b == std::string::npos ? std::string::npos : b - a - 1);
    if (repo.size() > 4 && repo.compare(repo.size() - 4, 4, ".git") == 0) {
        repo.resize(repo.size() - 4);
    }
    const auto ok = [](const std::string& x) { return !x.empty() && x.size() <= 100 && std::all_of(x.begin(), x.end(), name_char); };
    const bool owner_ok = !owner.empty() && owner.size() <= 39 && std::all_of(owner.begin(), owner.end(), [](char c) { return std::isalnum((unsigned char)c) || c == '-'; });
    return owner_ok && ok(repo) ? owner + "/" + repo : "";
}

std::string parse_mod_link(const std::string& text)
{
    const int mod = parse_nexus_page(text);
    return mod ? "nexus:" + std::to_string(mod) : parse_github_repo(text);
}

int nexus_mod_of(const std::string& repo)
{
    return repo.rfind("nexus:", 0) == 0 ? atoi(repo.c_str() + 6) : 0;
}

std::wstring mod_link_page(const std::string& repo, bool download)
{
    const int mod = nexus_mod_of(repo);
    return mod ? nexus_page(mod, download) : L"https://github.com/" + std::wstring(repo.begin(), repo.end()) + L"/releases/latest";
}

std::string parse_latest_tag(std::string_view json)
{
    const size_t k = json.find("\"tag_name\"");
    if (k == std::string_view::npos) {
        return "";
    }
    size_t i = json.find(':', k);
    if (i == std::string_view::npos) {
        return "";
    }
    i = json.find('"', i);
    if (i == std::string_view::npos) {
        return "";
    }
    std::string out;
    for (++i; i < json.size() && json[i] != '"'; ++i) {
        if (json[i] == '\\' && i + 1 < json.size()) {
            ++i;
        }
        out += json[i];
    }
    return out.size() <= 80 ? out : "";
}

static std::string normalized(const std::string& v)
{
    size_t a = 0, b = v.size();
    while (a < b && std::isspace((unsigned char)v[a])) ++a;
    while (b > a && std::isspace((unsigned char)v[b - 1])) --b;
    if (a < b && (v[a] == 'v' || v[a] == 'V') && a + 1 < b && std::isdigit((unsigned char)v[a + 1])) {
        ++a;
    }
    std::string s = v.substr(a, b - a);
    std::transform(s.begin(), s.end(), s.begin(), [](unsigned char c) { return (char)std::tolower(c); });
    return s;
}

bool same_version(const std::string& a, const std::string& b)
{
    return normalized(a) == normalized(b);
}

static std::vector<long long> numbers(const std::string& v)
{
    std::vector<long long> out;
    size_t i = 0;
    while (i < v.size() && !std::isdigit((unsigned char)v[i])) {
        ++i;
    }
    while (i < v.size()) {
        if (!std::isdigit((unsigned char)v[i])) {
            if (v[i] != '.') {
                break;
            }
            ++i;
            continue;
        }
        long long n = 0;
        while (i < v.size() && std::isdigit((unsigned char)v[i])) {
            n = n * 10 + (v[i++] - '0');
            if (n > 1000000000) {
                n = 1000000000;
            }
        }
        out.push_back(n);
    }
    return out;
}

bool tag_is_newer(const std::string& tag, const std::string& current)
{
    const auto a = numbers(tag), b = numbers(current);
    if (a.empty()) {
        return false;
    }
    for (size_t i = 0; i < std::max(a.size(), b.size()); ++i) {
        const long long x = i < a.size() ? a[i] : 0, y = i < b.size() ? b[i] : 0;
        if (x != y) {
            return x > y;
        }
    }
    return false;
}

std::string version_variant(const std::string& version)
{
    std::string v = normalized(version);
    v.resize(std::min(v.find_first_of("0123456789"), v.size()));
    while (!v.empty() && !std::isalpha((unsigned char)v.back())) {
        v.pop_back();
    }
    for (const char* usual : { "v", "ver", "version", "r", "rev", "build", "alpha", "beta", "rc", "pre", "test", "release", "final", "update", "patch", "hotfix" }) {
        if (v == usual) {
            return "";
        }
    }
    return v;
}

bool update_available(const ModSource& s)
{
    if (s.latest.empty() || s.known.empty() || !nexus_mod_of(s.repo)) {
        return !s.latest.empty() && !s.known.empty() && !same_version(s.latest, s.known);
    }
    // A Nexus page has one version for all its files, and a file may be ahead of it: only a higher number counts there.
    // With variants it names them all, "Sandbox-3.10.2---Progression-3.7.2": then the user's one counts.
    const std::string page = normalized(s.latest), variant = version_variant(s.known);
    const size_t at = variant.empty() ? std::string::npos : page.find(variant);
    return tag_is_newer(at == std::string::npos ? page : page.substr(at), s.known);
}

Sources load_sources(const fs::path& file)
{
    Sources out;
    std::ifstream in(file, std::ios::binary);
    for (std::string line; std::getline(in, line);) {
        if (!line.empty() && line.back() == '\r') {
            line.pop_back();
        }
        std::vector<std::string> f;
        std::stringstream ss(line);
        for (std::string part; std::getline(ss, part, '\t');) {
            f.push_back(part);
        }
        if (f.size() < 5 || f[0].empty() || f[1].empty()) {
            continue;
        }
        ModSource s;
        s.repo = f[1];
        s.known = f[2];
        s.latest = f[3];
        s.checked = atoll(f[4].c_str());
        out[f[0]] = s;
    }
    return out;
}

bool save_sources(const fs::path& file, const Sources& s)
{
    std::error_code ec;
    fs::create_directories(file.parent_path(), ec);
    std::ostringstream o;
    for (const auto& [k, v] : s) {
        o << k << '\t' << v.repo << '\t' << v.known << '\t' << v.latest << '\t' << v.checked << '\n';
    }
    return write_text(file, o.str());
}

void rename_source(Sources& s, ModKind kind, const std::string& old_name, const std::string& new_name)
{
    const std::string from = source_key(kind, old_name), to = source_key(kind, new_name);
    if (from == to) {
        return;
    }
    s.erase(to); // left over from an earlier mod with that name
    if (auto link = s.extract(from)) {
        link.key() = to;
        s.insert(std::move(link));
    }
}

#ifndef EMM_OFFLINE
std::string fetch_latest_tag(const std::string& repo, std::string& error)
{
    error.clear();
    if (parse_github_repo(repo) != repo) {
        error = tx("Geçersiz GitHub bağlantısı.", "Invalid GitHub link.");
        return "";
    }
    HINTERNET ses = WinHttpOpen(L"EldenModManager", WINHTTP_ACCESS_TYPE_AUTOMATIC_PROXY, nullptr, nullptr, 0);
    if (!ses) {
        error = tx("İnternet bağlantısı kurulamadı.", "Could not connect to the internet.");
        return "";
    }
    WinHttpSetTimeouts(ses, 6000, 6000, 8000, 8000);
    std::string result;
    HINTERNET con = WinHttpConnect(ses, L"api.github.com", INTERNET_DEFAULT_HTTPS_PORT, 0);
    HINTERNET req = nullptr;
    if (con) {
        const std::wstring path = L"/repos/" + std::wstring(repo.begin(), repo.end()) + L"/releases/latest";
        req = WinHttpOpenRequest(con, L"GET", path.c_str(), nullptr, WINHTTP_NO_REFERER, WINHTTP_DEFAULT_ACCEPT_TYPES, WINHTTP_FLAG_SECURE);
    }
    bool sent = req && WinHttpSendRequest(req, L"Accept: application/vnd.github+json\r\n", (DWORD)-1L, nullptr, 0, 0, 0)
        && WinHttpReceiveResponse(req, nullptr);
    if (!sent) {
        error = tx("GitHub'a ulaşılamadı. İnternet bağlantını kontrol et.", "Could not reach GitHub. Check your internet connection.");
    } else {
        DWORD status = 0, len = sizeof(status);
        WinHttpQueryHeaders(req, WINHTTP_QUERY_STATUS_CODE | WINHTTP_QUERY_FLAG_NUMBER, nullptr, &status, &len, nullptr);
        if (status == 404) {
            error = tx("Bu depoda yayınlanmış bir sürüm (release) yok.", "This repository has no published release.");
        } else if (status == 403 || status == 429) {
            error = tx("GitHub istek sınırına ulaşıldı. Biraz sonra tekrar dene.", "GitHub request limit reached. Try again in a while.");
        } else if (status != 200) {
            error = tx("GitHub beklenmeyen bir yanıt verdi (", "GitHub gave an unexpected answer (") + std::to_string(status) + ").";
        } else {
            std::string body;
            for (DWORD n = 0; body.size() < (256u << 10) && WinHttpQueryDataAvailable(req, &n) && n;) {
                std::string chunk(n, '\0');
                DWORD got = 0;
                if (!WinHttpReadData(req, chunk.data(), n, &got) || !got) {
                    break;
                }
                body.append(chunk, 0, got);
            }
            result = parse_latest_tag(body);
            if (result.empty()) {
                error = tx("Sürüm bilgisi okunamadı.", "Could not read the version information.");
            }
        }
    }
    if (req) WinHttpCloseHandle(req);
    if (con) WinHttpCloseHandle(con);
    WinHttpCloseHandle(ses);
    return result;
}
#endif

} // namespace mgr
