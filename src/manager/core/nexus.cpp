#include "manager/core/nexus.h"

#include "manager/lang.h"
#include "manager/core/json.h"
#include "manager/core/updates.h"
#include "manager_version.h"

#include <algorithm>
#include <cctype>
#include <charconv>
#include <fstream>
#include <regex>
#ifndef EMM_OFFLINE
#include <dpapi.h>
#include <winhttp.h>
#endif

namespace mgr {

namespace fs = std::filesystem;

static std::string lower_ascii(std::string s)
{
    std::transform(s.begin(), s.end(), s.begin(), [](unsigned char c) { return (char)std::tolower(c); });
    return s;
}

NexusName parse_nexus_name(const std::string& stem)
{
    NexusName none { stem, 0, "" };
    if (stem.size() > 400) { // no file name is this long
        return none;
    }
    // A second download of the same file: "... (1)".
    static const std::regex again(R"(\s*\(\d{1,3}\)$)");
    const std::string s = std::regex_replace(stem, again, "");
    static const std::regex now(R"(^(.+) (\d{1,7}) (\S+) \d{4}-\d{2}-\d{2}T\d{2}-\d{2}Z(?: \S+)?$)");
    // The number is the first part with two digits or more: "Mod-2-1836-1-1-2-1700000000" is "Mod-2", number 1836.
    static const std::regex old(R"(^(.+?)-(\d{2,7})-(.+)-(\d{10})$)");
    std::smatch m;
    NexusName out;
    if (std::regex_match(s, m, now)) {
        out = { m[1], std::stoi(m[2]), m[3] };
    } else if (std::regex_match(s, m, old)) {
        out = { m[1], std::stoi(m[2]), m[3] };
        std::replace(out.version.begin(), out.version.end(), '-', '.');
    } else {
        return none;
    }
    // "Immersive Lanterns v1.05", "NomadsBurden-0.1.0": the next version is to go over this one, so the name must not change with it.
    const std::string low = lower_ascii(out.name), ver = lower_ascii(out.version);
    for (const std::string& tail : { " v" + ver, "-v" + ver, "_v" + ver, " " + ver, "-" + ver, "_" + ver }) {
        if (low.size() > tail.size() && low.ends_with(tail)) {
            out.name.resize(out.name.size() - tail.size());
            break;
        }
    }
    out.name.erase(out.name.find_last_not_of(" .-_") + 1);
    return out.name.empty() ? none : out;
}

std::string without_version(const std::string& name)
{
    static const std::regex tail(R"(^(.*[^ _-])[ _-]+v?\d{1,9}(?:\.\d{1,9}){1,3}$)", std::regex::icase);
    static const std::regex glued(R"(^(.*(?:[A-Z0-9]v|[a-z0-9]V))\d{1,9}(?:\.\d{1,9}){1,3}$)"); // "ERRv2.3.11.4"; the v of "Rev2.0" is a letter
    std::smatch m;
    if (name.size() > 400) {
        return name;
    }
    if (std::regex_match(name, m, tail)) {
        return m[1].str();
    }
    return std::regex_match(name, m, glued) ? m[1].str().substr(0, m[1].length() - 1) : name;
}

bool same_mod_name(const std::string& a, const std::string& b)
{
    const auto letters = [](std::string s) {
        std::erase_if(s, [](unsigned char c) { return c < 0x80 && !std::isalnum(c); });
        return lower_ascii(s);
    };
    const std::string x = letters(a);
    return !x.empty() && x == letters(b);
}

int parse_nexus_page(const std::string& text)
{
    static const std::regex page(R"(^\s*(?:https?://)?(?:www\.|next\.)?nexusmods\.com/(?:games/)?eldenring/mods/(\d{1,7})(?:[/?#].*)?\s*$)", std::regex::icase);
    std::smatch m;
    return text.size() < 1000 && std::regex_match(text, m, page) ? std::stoi(m[1]) : 0;
}

std::wstring nexus_page(int mod, bool files)
{
    return L"https://www.nexusmods.com/eldenring/mods/" + std::to_wstring(mod) + (files ? L"?tab=files" : L"");
}

std::optional<NxmLink> parse_nxm(const std::string& url)
{
    static const std::regex link(R"(^nxm://([a-z0-9]{1,60})/mods/(\d{1,8})/files/(\d{1,9})/?(?:\?([A-Za-z0-9_\-.~%=&]*))?$)", std::regex::icase);
    std::smatch m;
    if (url.size() > 1000 || !std::regex_match(url, m, link)) {
        return std::nullopt;
    }
    NxmLink out { lower_ascii(m[1]), std::stoi(m[2]), std::stoi(m[3]), "", 0 };
    const std::string query = m[4];
    for (size_t at = 0; at < query.size();) {
        const size_t end = std::min(query.find('&', at), query.size()), eq = query.find('=', at);
        if (eq < end) {
            const std::string name = query.substr(at, eq - at), value = query.substr(eq + 1, end - eq - 1);
            if (name == "key") {
                out.key = value;
            } else if (name == "expires") {
                out.expires = atoll(value.c_str());
            }
        }
        at = end + 1;
    }
    const bool key_ok = std::all_of(out.key.begin(), out.key.end(), [](unsigned char c) { return std::isalnum(c) || c == '-' || c == '_'; });
    return key_ok ? std::optional(out) : std::nullopt;
}

bool is_nxm(const std::wstring& text)
{
    return _wcsnicmp(text.c_str(), L"nxm://", 6) == 0;
}

// The value after "name":, or npos.
static size_t json_value(std::string_view json, std::string_view name)
{
    const std::string quoted = "\"" + std::string(name) + "\"";
    for (size_t at = 0; (at = json.find(quoted, at)) != std::string_view::npos;) {
        at = json.find_first_not_of(" \t\r\n", at + quoted.size());
        if (at != std::string_view::npos && json[at] == ':') { // else it was a value that reads the same
            return json.find_first_not_of(" \t\r\n", at + 1);
        }
    }
    return std::string_view::npos;
}

std::string json_text(std::string_view json, std::string_view name)
{
    size_t i = json_value(json, name);
    if (i == std::string_view::npos || json[i] != '"') {
        return "";
    }
    std::wstring out;
    std::string raw;
    const auto flush = [&] { out += wide(raw), raw.clear(); };
    for (++i; i < json.size() && json[i] != '"'; ++i) {
        if (json[i] != '\\' || i + 1 >= json.size()) {
            raw += json[i];
            continue;
        }
        const char c = json[++i];
        if (c == 'u' && i + 4 < json.size()) {
            flush();
            out += (wchar_t)strtoul(std::string(json.substr(i + 1, 4)).c_str(), nullptr, 16);
            i += 4;
        } else {
            raw += c == 'n' || c == 't' || c == 'r' || c == 'b' || c == 'f' ? ' ' : c;
        }
    }
    flush();
    return u8(out);
}

uint64_t json_number(std::string_view json, std::string_view name)
{
    const size_t i = json_value(json, name);
    return i == std::string_view::npos ? 0 : strtoull(std::string(json.substr(i, 24)).c_str(), nullptr, 10);
}

std::map<int, std::string> parse_nexus_versions(std::string_view json)
{
    std::map<int, std::string> out;
    const size_t nodes = json.find("\"nodes\"");
    for (size_t at = nodes == std::string_view::npos ? json.size() : json.find('{', nodes); at < json.size(); at = json.find('{', at + 1)) {
        size_t end = at; // the object's closing brace, skipping text
        for (bool text = false; ++end < json.size() && (text || json[end] != '}');) {
            if (json[end] == '\\') {
                ++end;
            } else if (json[end] == '"') {
                text = !text;
            }
        }
        const std::string_view one = json.substr(at, end - at);
        const int mod = (int)json_number(one, "modId");
        const std::string version = json_text(one, "version");
        if (mod > 0 && !version.empty() && version.size() <= 60) {
            out[mod] = version;
        }
        at = end;
    }
    return out;
}

// "&amp;" and "&#92;" -> the letter
static std::string without_entities(const std::string& s)
{
    static const std::pair<const char*, const char*> known[] = { { "amp", "&" }, { "lt", "<" }, { "gt", ">" }, { "quot", "\"" }, { "apos", "'" }, { "nbsp", " " } };
    std::string out;
    for (size_t i = 0; i < s.size(); ++i) {
        const size_t end = s[i] == '&' ? s.find(';', i) : std::string::npos;
        const std::string name = end != std::string::npos && end - i <= 9 ? s.substr(i + 1, end - i - 1) : "";
        std::string letter;
        if (name.size() > 1 && name[0] == '#') {
            const bool hex = name[1] == 'x' || name[1] == 'X';
            unsigned code = 0;
            const char* const from = name.data() + (hex ? 2 : 1), * const to = name.data() + name.size();
            if (std::from_chars(from, to, code, hex ? 16 : 10).ptr == to && code >= 32 && code < 0xD800) {
                letter = u8(std::wstring(1, (wchar_t)code));
            }
        } else {
            for (const auto& [entity, plain] : known) {
                letter = name == entity ? plain : letter;
            }
        }
        if (letter.empty()) {
            out += s[i];
        } else {
            out += letter;
            i = end;
        }
    }
    return out;
}

// "<br />" and "[b]" -> a blank
static std::string without_tags(const std::string& s)
{
    static const char* const codes[] = { "b", "i", "u", "s", "url", "size", "color", "list", "img", "center", "quote", "code", "font", "spoiler", "line", "heading", "youtube", "*" };
    std::string out;
    for (size_t i = 0; i < s.size(); ++i) {
        const size_t end = s[i] == '<' ? s.find('>', i) : s[i] == '[' ? s.find(']', i) : std::string::npos;
        if (end != std::string::npos && end - i <= 300) {
            const size_t from = i + (s[i + 1] == '/' ? 2 : 1);
            const std::string name = lower_ascii(s.substr(from, std::min(s.find_first_of(" =/>]", from), end) - from));
            if (s[i] == '<' ? !name.empty() && std::isalpha((unsigned char)name[0]) : std::any_of(std::begin(codes), std::end(codes), [&](const char* c) { return name == c; })) {
                out += ' ';
                i = end;
                continue;
            }
        }
        out += s[i];
    }
    return out;
}

std::string plain_line(const std::string& text, size_t most)
{
    std::string out;
    for (const char c : without_entities(without_tags(text))) { // every run of blanks is one
        const bool blank = (unsigned char)c <= ' ';
        if (!blank || (!out.empty() && out.back() != ' ')) {
            out += blank ? ' ' : c;
        }
    }
    for (bool more = true; more;) { // "- Fixed", "* Fixed" and "\xE2\x80\xA2 Fixed", but not "-5% damage"
        more = false;
        for (const std::string bullet : { "-", "*", "\xE2\x80\xA2", "\xE2\x80\x93", "\xE2\x80\x94", "\xC2\xB7" }) {
            if (out.starts_with(bullet) && (out.size() == bullet.size() || !std::isdigit((unsigned char)out[bullet.size()]))) {
                out.erase(0, bullet.size());
                out.erase(0, std::min(out.find_first_not_of(' '), out.size()));
                more = true;
            }
        }
    }
    if (out.size() > most) {
        while (most && ((unsigned char)out[most] & 0xC0) == 0x80) { // a letter stays whole
            --most;
        }
        out.resize(most);
        out += "\xE2\x80\xA6";
    }
    out.erase(out.find_last_not_of(' ') + 1);
    return out;
}

// An address a click may open in the browser, and that is what it looks like.
static std::string web_address(const std::string& url)
{
    const std::string low = lower_ascii(url);
    const size_t host = low.starts_with("https://") ? 8 : low.starts_with("http://") ? 7 : 0;
    const bool ok = host && url.size() > host && url.size() <= 1000
        && std::all_of(url.begin(), url.end(), [](unsigned char c) { return c > 32 && c < 127 && !strchr("\"<>\\^`{|}", c); })
        && url.substr(host, url.find_first_of("/?#", host) - host).find('@') == std::string::npos; // "https://github.com@other.site"
    return ok ? url : "";
}

std::optional<NexusNeeds> parse_nexus_needs(std::string_view json)
{
    const auto root = parse_json(json);
    if (!root || (*root)["data"]["mod"]["modRequirements"].type != Json::Type::Object) {
        return std::nullopt;
    }
    const Json& mod = (*root)["data"]["mod"];
    NexusNeeds out;
    out.per_file = mod["legacyModRequirementsEnabled"].type == Json::Type::False;
    if (out.per_file) { // what is still in the old list does not count any more
        return out;
    }
    for (const Json& n : mod["modRequirements"]["dlcRequirements"].items) {
        out.list.push_back({ plain_line(n["gameExpansion"]["name"].text, 120), plain_line(n["notes"].text, 300), {}, "", true });
    }
    for (const Json& n : mod["modRequirements"]["nexusRequirements"]["nodes"].items) {
        NexusNeed need { plain_line(n["modName"].text, 120), plain_line(n["notes"].text, 300), {}, web_address(n["url"].text) };
        if (const int id = (int)n["modId"].number(); id > 0 && n["gameId"].number() == 4333) {
            need.mods.push_back(id);
        }
        out.list.push_back(std::move(need));
    }
    std::erase_if(out.list, [](const NexusNeed& n) { return n.name.empty(); });
    return out;
}

std::optional<std::vector<NexusNeed>> parse_file_needs(std::string_view mods, std::string_view dlc)
{
    const auto body = [](const std::optional<Json>& root, const char* name) -> const Json& {
        static const Json none;
        const Json& direct = root ? (*root)[name] : none; // other answers of this API come inside "data"
        return direct.type == Json::Type::List || !root ? direct : (*root)["data"][name];
    };
    const auto a = parse_json(mods), b = parse_json(dlc);
    const Json &wanted = body(a, "dependencies"), &parts = body(b, "dlc_dependency_definitions");
    if (wanted.type != Json::Type::List) {
        return std::nullopt;
    }
    std::vector<NexusNeed> out;
    const auto either = [](std::string& names, const std::string& name) {
        if (!name.empty() && (" / " + names + " / ").find(" / " + name + " / ") == std::string::npos) {
            names += (names.empty() ? "" : " / ") + name;
        }
    };
    for (const Json& d : parts.items) {
        NexusNeed need;
        need.dlc = true;
        for (const Json& target : d["dlc_targets"].items) {
            either(need.name, plain_line(target["name"].text, 120));
        }
        out.push_back(std::move(need));
    }
    for (const Json& d : wanted.items) {
        NexusNeed need;
        const auto& files = d["candidate_mod_files"].items;
        for (const Json& file : files) { // any one of them will do
            const Json& mod = file["mod"];
            const int id = (int)mod["game_scoped_id"].number();
            either(need.name, plain_line(mod["name"].text, 120));
            if (id > 0 && mod["game"]["id"].number() == 4333 && std::find(need.mods.begin(), need.mods.end(), id) == need.mods.end()) {
                need.mods.push_back(id);
            }
        }
        if (need.name.empty()) {
            need.name = tx("Nexus'ta artık bulunmayan bir mod", "A mod that is no longer on Nexus");
        } else if (const std::string file = files.size() == 1 ? plain_line(files[0]["name"].text, 120) : ""; !file.empty() && file != need.name) {
            need.file = file;
        }
        out.push_back(std::move(need));
    }
    std::erase_if(out, [](const NexusNeed& n) { return n.name.empty(); });
    return out;
}

std::optional<std::vector<NexusChange>> parse_nexus_changes(std::string_view json, const std::string& known)
{
    const auto root = parse_json(json);
    if (!root || (*root)["data"]["modFiles"].type != Json::Type::List) {
        return std::nullopt;
    }
    std::vector<const Json*> order;
    for (const Json& f : (*root)["data"]["modFiles"].items) {
        order.push_back(&f);
    }
    std::stable_sort(order.begin(), order.end(), [](const Json* a, const Json* b) { return (*a)["date"].number() > (*b)["date"].number(); });
    const bool numbered = std::any_of(known.begin(), known.end(), [](unsigned char c) { return std::isdigit(c); });
    // With files for several variants of the mod, the notes of the others are not about the user's.
    const std::string variant = numbered ? version_variant(known) : "";
    const bool variants = !variant.empty() && std::any_of(order.begin(), order.end(), [&](const Json* f) { return version_variant((*f)["version"].text) == variant; });
    std::vector<NexusChange> out;
    for (const Json* f : order) {
        const std::string version = plain_line((*f)["version"].text, 60);
        const std::string its = version_variant(version);
        if (version.empty() || (numbered && !tag_is_newer(version, known)) || (variants && !its.empty() && its != variant)
            || std::any_of(out.begin(), out.end(), [&](const NexusChange& c) { return same_version(c.version, version); })) {
            continue; // a version's other files repeat its notes
        }
        if (!numbered && !same_version(version, plain_line((*order[0])["version"].text, 60))) {
            break; // it is not known which of the older ones the user has
        }
        NexusChange change { version, {} };
        for (const Json& line : (*f)["changelogText"].items) {
            if (const std::string text = plain_line(line.text, 300); !text.empty() && change.lines.size() < 200) {
                change.lines.push_back(text);
            }
        }
        if (!change.lines.empty()) {
            out.push_back(std::move(change));
        }
    }
    return out;
}

NexusScan parse_nexus_scan(std::string_view json, int file)
{
    const auto root = parse_json(json);
    if (!root) {
        return NexusScan::Unknown;
    }
    for (const Json& f : (*root)["data"]["modFiles"].items) {
        if (f["fileId"].number() != file) {
            continue;
        }
        const std::string& is = f["scannedV2"].text;
        return is == "VERIFIED" || is == "INTERNALLY_VERIFIED" || is == "MANUALLY_VERIFIED" ? NexusScan::Clean
            : is == "QUARANTINED"                                                           ? NexusScan::Quarantined
            : is == "NOT_SCANNED" || is == "QUEUED" || is == "WAITING_REPORT"               ? NexusScan::Waiting
            : is == "TOO_LARGE" || is == "PARTIAL" || is == "REPORT_ERROR"                  ? NexusScan::Incomplete
                                                                                            : NexusScan::Unknown;
    }
    return NexusScan::Unknown;
}

std::optional<NexusAbout> parse_nexus_about(std::string_view json, int mod)
{
    const auto root = parse_json(json);
    if (!root) {
        return std::nullopt;
    }
    for (const Json& n : (*root)["data"]["legacyMods"]["nodes"].items) {
        if (n["modId"].number() != mod) {
            continue;
        }
        NexusAbout out { plain_line(n["summary"].text, 600), plain_line(n["author"].text, 80), plain_line(n["modCategory"]["name"].text, 60) };
        if (out.author.empty()) {
            out.author = plain_line(n["uploader"]["name"].text, 80);
        }
        static const std::regex day(R"(^(\d{4}-\d{2}-\d{2})T.*)"), ours(R"(^https://[a-z0-9-]{1,40}\.nexusmods\.com/.+)", std::regex::icase);
        std::smatch m;
        const std::string &when = n["updatedAt"].text, picture = web_address(n["pictureUrl"].text);
        if (when.size() < 60 && std::regex_match(when, m, day)) {
            out.updated = m[1];
        }
        if (std::regex_match(picture, ours)) {
            out.picture = picture;
        }
        out.adult = n["adultContent"].type != Json::Type::False; // when it does not say, better not
        return out;
    }
    return std::nullopt;
}

#ifndef EMM_OFFLINE

bool nexus_test_server = false;
unsigned nexus_test_waits = 1000;

bool save_nexus_key(const fs::path& file, const std::string& key)
{
    std::error_code ec;
    if (key.empty()) {
        fs::remove(file, ec);
        return !fs::exists(file, ec);
    }
    DATA_BLOB in { (DWORD)key.size(), (BYTE*)key.data() }, out {};
    if (!CryptProtectData(&in, L"Elden Mod Manager", nullptr, nullptr, nullptr, CRYPTPROTECT_UI_FORBIDDEN, &out)) {
        return false;
    }
    fs::create_directories(file.parent_path(), ec);
    std::ofstream f(file, std::ios::binary | std::ios::trunc);
    f.write((const char*)out.pbData, out.cbData);
    f.close();
    LocalFree(out.pbData);
    return f.good();
}

std::string load_nexus_key(const fs::path& file)
{
    std::ifstream f(file, std::ios::binary);
    std::string data((std::istreambuf_iterator<char>(f)), {});
    DATA_BLOB in { (DWORD)data.size(), (BYTE*)data.data() }, out {};
    if (data.empty() || !CryptUnprotectData(&in, nullptr, nullptr, nullptr, nullptr, CRYPTPROTECT_UI_FORBIDDEN, &out)) {
        return "";
    }
    std::string key((const char*)out.pbData, out.cbData);
    SecureZeroMemory(out.pbData, out.cbData);
    LocalFree(out.pbData);
    return key;
}

namespace {

struct Reply {
    std::string error; // no answer at all, or it broke off
    DWORD status = 0;
    bool bad_address = false;     // nothing was asked: trying again cannot help
    uint64_t from = 0, total = 0; // where the body begins in the file, and the size of the whole; 0: not said
};

std::wstring header_text(HINTERNET req, DWORD which)
{
    wchar_t text[200] {};
    DWORD size = sizeof(text) - sizeof(wchar_t);
    return WinHttpQueryHeaders(req, which, WINHTTP_HEADER_NAME_BY_INDEX, text, &size, WINHTTP_NO_HEADER_INDEX) ? text : L"";
}

// HTTPS only. A request with the user's key never follows a redirect: the key would go along to wherever it points.
// from: only what comes after so many bytes. begin sees the answer before its body, false: the body is not wanted.
Reply https(const std::string& url, const std::string& key, const std::string* post, const std::function<bool(const char*, DWORD)>& take,
    uint64_t from = 0, const std::function<bool(const Reply&)>& begin = {})
{
    Reply r;
    r.error = tx("Nexus'a ulaşılamadı. İnternet bağlantını kontrol et.", "Could not reach Nexus. Check your internet connection.");
    std::wstring address = wide(url);
    for (size_t at = 0; (at = address.find(L' ', at)) != std::wstring::npos;) { // file names in download addresses
        address.replace(at, 1, L"%20");
    }
    URL_COMPONENTS u { sizeof(u) };
    wchar_t host[256] {};
    std::vector<wchar_t> path(8192);
    u.lpszHostName = host;
    u.dwHostNameLength = (DWORD)std::size(host);
    u.lpszUrlPath = path.data();
    u.dwUrlPathLength = (DWORD)path.size();
    const bool cracked = WinHttpCrackUrl(address.c_str(), 0, 0, &u);
    const bool plain = cracked && nexus_test_server && u.nScheme == INTERNET_SCHEME_HTTP && std::wstring(host) == L"127.0.0.1";
    if (!cracked || (u.nScheme != INTERNET_SCHEME_HTTPS && !plain)) {
        r.error = tx("Geçersiz indirme adresi.", "Invalid download address.");
        r.bad_address = true;
        return r;
    }
    HINTERNET ses = WinHttpOpen(L"EldenModManager/" MANAGER_VERSION_STR, WINHTTP_ACCESS_TYPE_AUTOMATIC_PROXY, nullptr, nullptr, 0);
    HINTERNET con = ses ? WinHttpConnect(ses, host, u.nPort, 0) : nullptr;
    HINTERNET req = con ? WinHttpOpenRequest(con, post ? L"POST" : L"GET", path.data(), nullptr, WINHTTP_NO_REFERER, WINHTTP_DEFAULT_ACCEPT_TYPES, plain ? 0 : WINHTTP_FLAG_SECURE) : nullptr;
    if (req) {
        WinHttpSetTimeouts(req, 8000, 8000, 15000, 30000);
        std::wstring headers = L"Application-Name: Elden Mod Manager\r\nApplication-Version: " MANAGER_VERSION_STR "\r\n";
        headers += post ? L"Content-Type: application/json\r\n" : L"";
        headers += from ? L"Range: bytes=" + std::to_wstring(from) + L"-\r\n" : L"";
        if (!key.empty()) {
            headers += L"APIKEY: " + std::wstring(key.begin(), key.end()) + L"\r\n";
            DWORD never = WINHTTP_OPTION_REDIRECT_POLICY_NEVER;
            WinHttpSetOption(req, WINHTTP_OPTION_REDIRECT_POLICY, &never, sizeof(never));
        }
        const DWORD size = post ? (DWORD)post->size() : 0;
        const bool sent = WinHttpSendRequest(req, headers.c_str(), (DWORD)-1L, post ? (void*)post->data() : nullptr, size, size, 0) && WinHttpReceiveResponse(req, nullptr);
        SecureZeroMemory(headers.data(), headers.size() * sizeof(wchar_t));
        if (sent) {
            DWORD len = sizeof(r.status);
            WinHttpQueryHeaders(req, WINHTTP_QUERY_STATUS_CODE | WINHTTP_QUERY_FLAG_NUMBER, nullptr, &r.status, &len, nullptr);
            if (const std::wstring range = header_text(req, WINHTTP_QUERY_CONTENT_RANGE); !range.empty()) { // "bytes 200-1023/1024", "bytes */1024"
                const size_t digit = range.find_first_of(L"0123456789*"), slash = range.find(L'/');
                r.from = digit == std::wstring::npos ? 0 : wcstoull(range.c_str() + digit, nullptr, 10);
                r.total = slash == std::wstring::npos ? 0 : wcstoull(range.c_str() + slash + 1, nullptr, 10);
            } else {
                r.total = wcstoull(header_text(req, WINHTTP_QUERY_CONTENT_LENGTH).c_str(), nullptr, 10);
            }
            const bool wanted = !begin || begin(r);
            if (!wanted) {
                r.error.clear();
            }
            std::vector<char> chunk;
            for (DWORD n = 0; wanted && WinHttpQueryDataAvailable(req, &n);) {
                if (!n) {
                    r.error.clear(); // the whole answer arrived
                    break;
                }
                chunk.resize(n);
                DWORD got = 0;
                if (!WinHttpReadData(req, chunk.data(), n, &got) || !got) {
                    break;
                }
                if (!take(chunk.data(), got)) {
                    r.error = tx("İndirme durduruldu.", "Download stopped.");
                    break;
                }
            }
        }
    }
    if (req) WinHttpCloseHandle(req);
    if (con) WinHttpCloseHandle(con);
    if (ses) WinHttpCloseHandle(ses);
    return r;
}

// An answer of the API; error says why there is none.
std::string ask(const std::string& path, const std::string& key, const std::string* post, std::string& error)
{
    std::string body;
    const Reply r = https("https://api.nexusmods.com" + path, key, post, [&](const char* p, DWORD n) {
        body.append(p, n);
        return body.size() < (2u << 20);
    });
    error = r.error;
    if (error.empty() && r.status != 200) {
        error = r.status == 401 ? tx("Nexus API anahtarını kabul etmedi. Ayarlar'dan yeniden gir.", "Nexus did not accept the API key. Enter it again in Settings.")
            : r.status == 403 ? tx("Nexus bu indirmeye izin vermedi. Sitede \"Mod Manager Download\" düğmesine yeniden bas.", "Nexus did not allow this download. Press \"Mod Manager Download\" on the site again.")
            : r.status == 404 ? tx("Bu dosya Nexus'ta bulunamadı.", "This file was not found on Nexus.")
            : r.status == 410 ? tx("Bu indirme bağlantısının süresi doldu. Sitede \"Mod Manager Download\" düğmesine yeniden bas.", "This download link has expired. Press \"Mod Manager Download\" on the site again.")
            : r.status == 429 ? tx("Nexus istek sınırına ulaşıldı. Biraz sonra tekrar dene.", "Nexus request limit reached. Try again in a while.")
                              : tx("Nexus beklenmeyen bir yanıt verdi (", "Nexus gave an unexpected answer (") + std::to_string(r.status) + ").";
    }
    return error.empty() ? body : std::string();
}

} // namespace

std::string check_nexus_key(const std::string& key)
{
    std::string error;
    if (key.size() < 20 || key.size() > 600 || !std::all_of(key.begin(), key.end(), [](unsigned char c) { return c > 32 && c < 127; })) { // it goes into a header
        return tx("Bu bir API anahtarına benzemiyor.", "This does not look like an API key.");
    }
    ask("/v1/users/validate.json", key, nullptr, error);
    return error;
}

std::map<int, std::string> fetch_nexus_versions(const std::vector<int>& mods, std::string& error)
{
    std::map<int, std::string> out;
    for (size_t at = 0; at < mods.size(); at += 50) {
        std::string ids;
        for (size_t i = at; i < std::min(at + 50, mods.size()); ++i) {
            ids += (ids.empty() ? "" : ",") + ("{gameId:4333,modId:" + std::to_string(mods[i]) + "}"); // 4333: Elden Ring
        }
        const std::string query = "{\"query\":\"{legacyMods(ids:[" + ids + "]){nodes{modId version}}}\"}";
        const std::string body = ask("/v2/graphql", "", &query, error);
        if (!error.empty()) {
            return out;
        }
        out.merge(parse_nexus_versions(body));
    }
    return out;
}

std::optional<NexusFile> fetch_nexus_file(const NxmLink& link, const std::string& key, std::string& error)
{
    const std::string base = "/v1/games/" + link.game + "/mods/" + std::to_string(link.mod) + "/files/" + std::to_string(link.file);
    const std::string info = ask(base + ".json", key, nullptr, error);
    if (!error.empty()) {
        return std::nullopt;
    }
    NexusFile f { json_text(info, "name"), json_text(info, "version"), json_text(info, "file_name"), json_number(info, "size_in_bytes"), "" };
    if (!f.size) {
        f.size = json_number(info, "size_kb") * 1024;
    }
    const std::string from = ask(base + "/download_link.json" + (link.key.empty() ? "" : "?key=" + link.key + "&expires=" + std::to_string(link.expires)), key, nullptr, error);
    if (!error.empty()) {
        return std::nullopt;
    }
    f.url = json_text(from, "URI");
    if (f.url.empty() || f.file_name.empty()) {
        error = tx("Nexus indirme adresi vermedi.", "Nexus gave no download address.");
        return std::nullopt;
    }
    return f;
}

std::optional<std::vector<NexusNeed>> fetch_nexus_needs(const NxmLink& link, const std::string& key)
{
    std::string error;
    const std::string query = "{\"query\":\"{mod(modId:" + std::to_string(link.mod)
        + ",gameId:4333){legacyModRequirementsEnabled modRequirements{dlcRequirements{notes gameExpansion{name}} nexusRequirements(count:100){nodes{gameId modId modName notes url}}}}}\"}";
    const auto needs = parse_nexus_needs(ask("/v2/graphql", "", &query, error));
    if (!needs || !needs->per_file) {
        return needs ? std::optional(needs->list) : std::nullopt;
    }
    // There a file has one number for all games: the game's in the upper half.
    const std::string base = "/v3/mod-file-versions/" + std::to_string((4333ull << 32) | (unsigned)link.file) + "/dependencies/";
    const std::string mods = ask(base + "ranges/materialized", key, nullptr, error);
    if (!error.empty()) {
        return std::nullopt;
    }
    return parse_file_needs(mods, ask(base + "dlc", key, nullptr, error));
}

std::optional<std::vector<NexusChange>> fetch_nexus_changes(int mod, const std::string& known)
{
    std::string error;
    const std::string query = "{\"query\":\"{modFiles(modId:" + std::to_string(mod) + ",gameId:4333){version date changelogText}}\"}";
    return parse_nexus_changes(ask("/v2/graphql", "", &query, error), known);
}

NexusScan fetch_nexus_scan(int mod, int file)
{
    std::string error;
    const std::string query = "{\"query\":\"{modFiles(modId:" + std::to_string(mod) + ",gameId:4333){fileId scannedV2}}\"}";
    return parse_nexus_scan(ask("/v2/graphql", "", &query, error), file);
}

static fs::path page_file(const fs::path& dir, int mod, const wchar_t* end) { return dir / (std::to_wstring(mod) + end); }

static bool write_whole(const fs::path& to, const std::string& data)
{
    const fs::path tmp = to.native() + L".tmp";
    std::ofstream f(tmp, std::ios::binary | std::ios::trunc);
    f.write(data.data(), (std::streamsize)data.size());
    f.close();
    return f.good() && MoveFileExW(tmp.c_str(), to.c_str(), MOVEFILE_REPLACE_EXISTING);
}

std::optional<NexusPage> kept_nexus_page(const fs::path& dir, int mod)
{
    const fs::path file = page_file(dir, mod, L".json");
    std::ifstream f(file, std::ios::binary);
    const std::string text((std::istreambuf_iterator<char>(f)), {});
    const auto about = parse_nexus_about(text, mod);
    if (!about) {
        return std::nullopt;
    }
    NexusPage out { *about };
    std::error_code ec;
    const fs::path picture = page_file(dir, mod, L".img");
    if (!about->adult && !about->picture.empty() && fs::is_regular_file(picture, ec)) {
        out.picture = picture;
    }
    const auto age = fs::file_time_type::clock::now() - fs::last_write_time(file, ec);
    out.old = ec || age > std::chrono::hours(24) || age < std::chrono::hours(-1);
    return out;
}

// The formats Windows can open that a site uses for pictures.
static bool is_picture(std::string_view data)
{
    return data.starts_with("\x89PNG") || data.starts_with("\xFF\xD8\xFF") || data.starts_with("GIF8") || (data.starts_with("RIFF") && data.substr(0, 12).ends_with("WEBP"));
}

bool refresh_nexus_page(const fs::path& dir, int mod, const std::atomic<bool>& cancel)
{
    std::string error;
    const std::string query = "{\"query\":\"{legacyMods(ids:[{gameId:4333,modId:" + std::to_string(mod)
        + "}]){nodes{modId summary author uploader{name} modCategory{name} updatedAt adultContent pictureUrl}}}\"}";
    const std::string text = ask("/v2/graphql", "", &query, error);
    const auto about = parse_nexus_about(text, mod);
    if (!about || cancel) {
        return false;
    }
    const auto before = kept_nexus_page(dir, mod);
    std::error_code ec;
    fs::create_directories(dir, ec);
    const fs::path picture = page_file(dir, mod, L".img");
    if (about->adult || about->picture.empty()) {
        fs::remove(picture, ec);
    } else if (!before || before->picture.empty() || before->about.picture != about->picture) {
        std::string data;
        const Reply r = https(about->picture, "", nullptr, [&](const char* p, DWORD n) {
            data.append(p, n);
            return !cancel && data.size() < (12u << 20);
        });
        if (cancel) {
            return false;
        }
        if (!r.error.empty() || r.status != 200 || !is_picture(data) || !write_whole(picture, data)) {
            fs::remove(picture, ec); // the one there may be another picture; the text is worth having alone
        }
    }
    return write_whole(page_file(dir, mod, L".json"), text);
}

fs::path nexus_parts_dir() { return fs::temp_directory_path() / L"elden_mod_downloads"; }

// Beside the bytes: what they are of, one value on a line.
static fs::path note_of(const fs::path& part) { return fs::path(part).replace_extension(L".txt"); }

static bool write_note(const NexusPart& p)
{
    std::ofstream f(note_of(p.path), std::ios::binary | std::ios::trunc);
    f << p.file.file_name << '\n' << p.file.title << '\n' << p.file.version << '\n' << p.file.size << '\n' << p.total << '\n';
    f.close();
    return f.good();
}

static std::optional<NexusPart> read_note(const fs::path& path)
{
    static const std::wregex name(LR"(^(\d{1,8})-(\d{1,9})$)");
    std::wsmatch m;
    const std::wstring stem = path.stem().native();
    std::ifstream f(note_of(path), std::ios::binary);
    NexusPart p;
    std::error_code ec;
    if (!std::regex_match(stem, m, name) || !std::getline(f, p.file.file_name) || !std::getline(f, p.file.title) || !std::getline(f, p.file.version)
        || !(f >> p.file.size >> p.total) || p.file.file_name.empty()) {
        return std::nullopt;
    }
    p.mod = std::stoi(m[1]);
    p.id = std::stoi(m[2]);
    p.path = path;
    p.have = fs::file_size(path, ec);
    p.have = ec || (p.total && p.have > p.total) ? 0 : p.have;
    p.when = fs::last_write_time(path, ec);
    return p;
}

NexusPart nexus_part(const fs::path& dir, int mod, int id, const NexusFile& file)
{
    const fs::path path = dir / (std::to_wstring(mod) + L"-" + std::to_wstring(id) + L".part");
    NexusPart p { mod, id, file, 0, 0, path };
    if (const auto there = read_note(path); there && there->file.file_name == file.file_name && there->file.size == file.size) {
        p.have = there->have;
        p.total = there->total;
        p.when = there->when;
    }
    return p;
}

std::vector<NexusPart> nexus_parts(const fs::path& dir)
{
    std::vector<NexusPart> out;
    std::error_code ec;
    const auto old = fs::file_time_type::clock::now() - std::chrono::hours(7 * 24);
    std::vector<fs::path> files;
    for (fs::directory_iterator it(dir, ec), end; !ec && it != end; it.increment(ec)) {
        if (it->path().extension() == L".part") {
            files.push_back(it->path());
        }
    }
    for (const fs::path& path : files) {
        std::error_code e2;
        const auto p = read_note(path);
        const auto when = fs::last_write_time(path, e2);
        if (!e2 && when < old) {
            drop_nexus_part({ 0, 0, {}, 0, 0, path });
        } else if (p && p->have) {
            out.push_back(*p);
        }
    }
    std::sort(out.begin(), out.end(), [](const NexusPart& a, const NexusPart& b) { return a.when > b.when; });
    return out;
}

bool drop_nexus_part(const NexusPart& part)
{
    std::error_code ec;
    fs::remove(part.path, ec); // stays when a download is writing to it
    if (ec) {
        return false;
    }
    fs::remove(note_of(part.path), ec);
    return true;
}

namespace {

// The bytes that have arrived. One writer at a time: a download that was just stopped may not have let go yet.
struct PartFile {
    HANDLE h = INVALID_HANDLE_VALUE;
    ~PartFile() { close(); }
    void close()
    {
        if (h != INVALID_HANDLE_VALUE) {
            CloseHandle(h);
            h = INVALID_HANDLE_VALUE;
        }
    }
    bool open(const fs::path& p, const std::atomic<bool>& stop)
    {
        for (int i = 0; i < 450 && !stop; ++i) { // longer than a read can hang
            h = CreateFileW(p.c_str(), GENERIC_WRITE, FILE_SHARE_READ, nullptr, OPEN_ALWAYS, FILE_ATTRIBUTE_NORMAL, nullptr);
            if (h != INVALID_HANDLE_VALUE || GetLastError() != ERROR_SHARING_VIOLATION) {
                break;
            }
            Sleep(100);
        }
        return h != INVALID_HANDLE_VALUE;
    }
    uint64_t size() const
    {
        LARGE_INTEGER n {};
        return GetFileSizeEx(h, &n) ? (uint64_t)n.QuadPart : 0;
    }
    bool cut(uint64_t size) const // what follows is written from there
    {
        LARGE_INTEGER at;
        at.QuadPart = (LONGLONG)size;
        return SetFilePointerEx(h, at, nullptr, FILE_BEGIN) && SetEndOfFile(h);
    }
    bool write(const char* p, DWORD n) const
    {
        DWORD done = 0;
        return WriteFile(h, p, n, &done, nullptr) && done == n;
    }
};

} // namespace

std::string download_nexus_file(NexusPart part, const fs::path& to, NexusProgress& progress,
    const std::function<std::optional<NexusFile>(std::string& error)>& new_address)
{
    constexpr int k_tries = 30; // in a row without a single byte, up to 30 seconds apart
    std::error_code ec;
    fs::create_directories(part.path.parent_path(), ec);
    PartFile out;
    const auto stopped = [&] {
        out.close();
        if (part.have < k_nexus_part_kept) {
            drop_nexus_part(part);
        }
        return std::string(tx("İndirme durduruldu.", "Download stopped."));
    };
    const auto refused = [](DWORD status) { return tx("Dosya indirilemedi (", "Could not download the file (") + std::to_string(status) + ")."; };
    const bool open = out.open(part.path, progress.cancel);
    if (progress.cancel) {
        return stopped();
    }
    part.have = open && out.size() >= part.have ? part.have : 0; // the one before may have thrown its bytes away
    if (!open || !out.cut(part.have) || !write_note(part)) {
        return tx("İndirme klasörüne yazılamadı.", "Could not write to the download folder.");
    }
    progress.bytes = part.have;
    bool written = true, new_url = false, new_start = false; // the last two: tried since the last byte came
    const auto restart = [&] {
        part.have = 0;
        progress.bytes = 0;
        written = out.cut(0) && written;
    };
    for (int tries = 0; !part.total || part.have < part.total;) {
        const uint64_t before = part.have;
        bool fits = false; // what comes goes on where the file ends
        const Reply r = https(part.file.url, "", nullptr, [&](const char* p, DWORD n) {
            written = written && out.write(p, n);
            part.have += written ? n : 0;
            progress.bytes = part.have;
            progress.lost = false;
            return written && !progress.cancel;
        }, part.have, [&](const Reply& answer) {
            if (answer.status == 200 && part.have) { // the whole file, although only the rest was asked for
                restart();
            }
            fits = answer.status == 200 || (answer.status == 206 && answer.from == part.have && (!part.total || !answer.total || answer.total == part.total));
            if (fits && answer.total && answer.total != part.total) {
                part.total = answer.total;
                write_note(part);
            }
            return fits && written;
        });
        if (progress.cancel) {
            return stopped();
        }
        if (r.bad_address) {
            return r.error;
        }
        if (!written) {
            return tx("Dosya yazılamadı; diskte yer kalmamış olabilir.", "Could not write the file; the disk may be full.");
        }
        if ((fits && r.error.empty() && !part.total && part.have) || (r.status == 416 && r.total && r.total == part.have)) {
            break; // the end, on a server that does not say how much there is; or nothing was missing
        }
        if (r.status == 416 || (r.status == 206 && !fits)) { // what is here is not the beginning of the file there
            if (new_start) {
                return tx("Sunucu dosyanın kalanını vermedi. Biraz sonra yeniden dene.", "The server did not give the rest of the file. Try again in a while.");
            }
            new_start = true;
            part.total = 0;
            restart();
            continue;
        }
        if (r.status == 401 || r.status == 403 || r.status == 404 || r.status == 410) { // an address runs out after a while
            std::string error;
            const auto fresh = new_url || !new_address ? std::nullopt : new_address(error);
            if (!fresh) {
                return error.empty() ? refused(r.status) : error;
            }
            new_url = true;
            part.file.url = fresh->url;
            continue;
        }
        if (!fits && r.status && r.status != 408 && r.status != 429 && r.status < 500) {
            return refused(r.status);
        }
        if (part.have > before) {
            tries = 0;
            new_url = new_start = false;
        } else if (++tries > k_tries) {
            return r.error.empty() ? refused(r.status) : r.error;
        }
        if (part.total && part.have >= part.total) {
            break;
        }
        progress.lost = true;
        const unsigned wait = nexus_test_waits * (unsigned)std::min(30, 1 << std::min(tries, 5));
        for (unsigned waited = 0; waited < wait && !progress.cancel; waited += 50) {
            Sleep(std::min(50u, wait));
        }
    }
    out.close();
    progress.lost = false;
    fs::create_directories(to.parent_path(), ec);
    for (int i = 0; !MoveFileExW(part.path.c_str(), to.c_str(), MOVEFILE_COPY_ALLOWED | MOVEFILE_REPLACE_EXISTING); ++i) {
        if (i == 40) { // a virus scanner has let go by then
            return tx("İndirilen dosya taşınamadı.", "The downloaded file could not be moved.");
        }
        Sleep(250);
    }
    fs::remove(note_of(part.path), ec);
    return "";
}

#endif

} // namespace mgr
