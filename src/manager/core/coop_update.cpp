#include "lang.h"
#include "coop_update.h"
#include "updates.h"

#include <bcrypt.h>
#ifndef EMM_OFFLINE
#include <winhttp.h>
#endif

#include <cctype>
#include <cstdio>
#include <cstdlib>
#include <fstream>

namespace mgr {

namespace {

// The project's number, not its name: the author renamed their account once, and a freed name can be taken by others.
constexpr const wchar_t* k_release_url = L"https://api.github.com/repositories/497113840/releases/latest";
constexpr size_t k_max_zip = 200u << 20;

long long unix_time(const FILETIME& t)
{
    const unsigned long long v = ((unsigned long long)t.dwHighDateTime << 32) | t.dwLowDateTime;
    return (long long)(v / 10000000ULL) - 11644473600LL;
}

// "key": value as text, the string's quotes removed; searched from pos, backwards when back is set.
std::string json_value(std::string_view json, std::string_view key, size_t pos, bool back = false)
{
    const std::string quoted = "\"" + std::string(key) + "\"";
    const size_t k = back ? json.rfind(quoted, pos) : json.find(quoted, pos);
    if (k == std::string_view::npos) {
        return "";
    }
    size_t i = k + quoted.size();
    while (i < json.size() && (json[i] == ':' || std::isspace((unsigned char)json[i]))) {
        ++i;
    }
    if (i >= json.size()) {
        return "";
    }
    const bool text = json[i] == '"';
    const size_t begin = text ? i + 1 : i;
    const size_t end = json.find_first_of(text ? "\"" : ",}\r\n", begin);
    return end == std::string_view::npos ? "" : std::string(json.substr(begin, end - begin));
}

#ifndef EMM_OFFLINE
// HTTPS GET, redirects followed (WinHTTP never goes from https to http). "" or why not.
std::string http_get(const std::wstring& url, size_t limit, std::string& body, CoopProgress* progress = nullptr)
{
    URL_COMPONENTS u { sizeof(u) };
    wchar_t host[256] {}, path[2048] {};
    u.lpszHostName = host;
    u.dwHostNameLength = (DWORD)std::size(host);
    u.lpszUrlPath = path;
    u.dwUrlPathLength = (DWORD)std::size(path);
    if (!WinHttpCrackUrl(url.c_str(), 0, 0, &u) || u.nScheme != INTERNET_SCHEME_HTTPS) {
        return tx("Geçersiz indirme adresi.", "Invalid download address.");
    }
    std::string error = tx("GitHub'a ulaşılamadı. İnternet bağlantını kontrol et.", "Could not reach GitHub. Check your internet connection.");
    HINTERNET ses = WinHttpOpen(L"EldenModManager", WINHTTP_ACCESS_TYPE_AUTOMATIC_PROXY, nullptr, nullptr, 0);
    HINTERNET con = ses ? WinHttpConnect(ses, host, u.nPort, 0) : nullptr;
    HINTERNET req = con ? WinHttpOpenRequest(con, L"GET", path, nullptr, WINHTTP_NO_REFERER, WINHTTP_DEFAULT_ACCEPT_TYPES, WINHTTP_FLAG_SECURE) : nullptr;
    if (req) {
        WinHttpSetTimeouts(req, 8000, 8000, 15000, 30000);
    }
    if (req && WinHttpSendRequest(req, WINHTTP_NO_ADDITIONAL_HEADERS, 0, nullptr, 0, 0, 0) && WinHttpReceiveResponse(req, nullptr)) {
        DWORD status = 0, len = sizeof(status);
        WinHttpQueryHeaders(req, WINHTTP_QUERY_STATUS_CODE | WINHTTP_QUERY_FLAG_NUMBER, nullptr, &status, &len, nullptr);
        if (status == 403 || status == 429) {
            error = tx("GitHub istek sınırına ulaşıldı. Biraz sonra tekrar dene.", "GitHub request limit reached. Try again in a while.");
        } else if (status != 200) {
            error = tx("GitHub beklenmeyen bir yanıt verdi (", "GitHub gave an unexpected answer (") + std::to_string(status) + ").";
        } else {
            body.clear();
            std::string chunk;
            for (DWORD n = 0; WinHttpQueryDataAvailable(req, &n);) {
                if (!n) {
                    error.clear(); // the whole answer arrived
                    break;
                }
                chunk.resize(n);
                DWORD got = 0;
                if (body.size() + n > limit || !WinHttpReadData(req, chunk.data(), n, &got) || !got) {
                    break;
                }
                body.append(chunk, 0, got);
                if (progress) {
                    progress->bytes = body.size();
                    if (progress->cancel) {
                        error = tx("İndirme durduruldu.", "Download stopped.");
                        break;
                    }
                }
            }
        }
    }
    if (req) WinHttpCloseHandle(req);
    if (con) WinHttpCloseHandle(con);
    if (ses) WinHttpCloseHandle(ses);
    return error;
}
#endif

bool unpack(const fs::path& zip, const fs::path& to)
{
    wchar_t sys[MAX_PATH];
    GetSystemDirectoryW(sys, MAX_PATH); // Windows' own tar.exe: reads zip, refuses ".." entries
    std::wstring cmd = L"\"" + std::wstring(sys) + L"\\tar.exe\" -xf \"" + zip.native() + L"\" -C \"" + to.native() + L"\"";
    STARTUPINFOW si { sizeof(si) };
    PROCESS_INFORMATION pi {};
    if (!CreateProcessW(nullptr, cmd.data(), nullptr, nullptr, FALSE, CREATE_NO_WINDOW, nullptr, nullptr, &si, &pi)) {
        return false;
    }
    WaitForSingleObject(pi.hProcess, INFINITE);
    DWORD code = 1;
    GetExitCodeProcess(pi.hProcess, &code);
    CloseHandle(pi.hThread);
    CloseHandle(pi.hProcess);
    return code == 0;
}

// Copies the launcher and the SeamlessCoop folder, nothing else.
bool copy_coop(const fs::path& from, const fs::path& to)
{
    std::error_code ec;
    fs::create_directories(to, ec);
    fs::copy_file(from / L"ersc_launcher.exe", to / L"ersc_launcher.exe", fs::copy_options::overwrite_existing, ec);
    if (ec) {
        return false;
    }
    fs::copy(from / L"SeamlessCoop", to / L"SeamlessCoop", fs::copy_options::recursive | fs::copy_options::overwrite_existing, ec);
    return !ec;
}

fs::path marker(const fs::path& game_dir) { return game_dir / L"SeamlessCoop" / L"em_version.txt"; }

} // namespace

std::optional<CoopRelease> parse_coop_release(std::string_view json)
{
    CoopRelease r;
    r.tag = parse_latest_tag(json);
    for (size_t at = json.find("\"browser_download_url\""); at != std::string_view::npos; at = json.find("\"browser_download_url\"", at + 1)) {
        const std::string url = json_value(json, "browser_download_url", at);
        if (url.rfind("https://github.com/", 0) != 0 || url.size() < 4 || url.compare(url.size() - 4, 4, ".zip") != 0) {
            continue;
        }
        // An asset's "size" and "digest" come before its address.
        const std::string digest = json_value(json, "digest", at, true);
        if (digest.size() == 71 && digest.rfind("sha256:", 0) == 0) {
            r.url = url;
            r.sha256 = digest.substr(7);
            r.size = strtoull(json_value(json, "size", at, true).c_str(), nullptr, 10);
            break;
        }
    }
    SYSTEMTIME t {};
    FILETIME ft {};
    int y = 0, mo = 0, d = 0, h = 0, mi = 0, s = 0;
    if (sscanf_s(json_value(json, "published_at", 0).c_str(), "%d-%d-%dT%d:%d:%d", &y, &mo, &d, &h, &mi, &s) == 6) {
        t = { (WORD)y, (WORD)mo, 0, (WORD)d, (WORD)h, (WORD)mi, (WORD)s, 0 };
        if (SystemTimeToFileTime(&t, &ft)) {
            r.published = unix_time(ft);
        }
    }
    if (r.tag.empty() || r.url.empty() || !r.published || !r.size || r.size > k_max_zip) {
        return std::nullopt;
    }
    return r;
}

CoopInstalled coop_installed_version(const fs::path& game_dir)
{
    CoopInstalled out;
    const fs::path dll = game_dir / L"SeamlessCoop" / L"ersc.dll";
    WIN32_FILE_ATTRIBUTE_DATA a {};
    if (!GetFileAttributesExW(dll.c_str(), GetFileExInfoStandard, &a)) {
        return out;
    }
    out.dll_time = unix_time(a.ftLastWriteTime);
    std::ifstream f(marker(game_dir));
    std::string tag;
    unsigned long long size = 0;
    // The marker is void once ersc.dll was replaced by hand.
    if (std::getline(f, tag) && f >> size && size == (((unsigned long long)a.nFileSizeHigh << 32) | a.nFileSizeLow)) {
        out.tag = tag;
    }
    return out;
}

bool coop_update_available(const CoopInstalled& have, const CoopRelease& latest)
{
    if (!have.tag.empty()) {
        return tag_is_newer(latest.tag, have.tag);
    }
    return have.dll_time && have.dll_time < latest.published - 24 * 60 * 60;
}

std::string sha256_file(const fs::path& file)
{
    std::ifstream f(file, std::ios::binary);
    BCRYPT_HASH_HANDLE hash = nullptr;
    if (!f || BCryptCreateHash(BCRYPT_SHA256_ALG_HANDLE, &hash, nullptr, 0, nullptr, 0, 0) != 0) {
        return "";
    }
    std::string buf(1u << 16, '\0');
    while (f.read(buf.data(), (std::streamsize)buf.size()), f.gcount() > 0) {
        BCryptHashData(hash, (PUCHAR)buf.data(), (ULONG)f.gcount(), 0);
    }
    unsigned char digest[32];
    const bool ok = BCryptFinishHash(hash, digest, sizeof digest, 0) == 0;
    BCryptDestroyHash(hash);
    std::string out;
    for (int i = 0; ok && i < 32; ++i) {
        char hex[3];
        snprintf(hex, sizeof hex, "%02x", digest[i]);
        out += hex;
    }
    return out;
}

#ifndef EMM_OFFLINE
std::optional<CoopRelease> fetch_coop_release(std::string& error)
{
    std::string body;
    error = http_get(k_release_url, 1u << 20, body);
    if (!error.empty()) {
        return std::nullopt;
    }
    auto r = parse_coop_release(body);
    if (!r) {
        error = tx("Sürüm bilgisi okunamadı.", "Could not read the version information.");
    }
    return r;
}

std::string download_coop_release(const CoopRelease& release, const fs::path& to, CoopProgress* progress)
{
    std::string body;
    const std::string error = http_get(std::wstring(release.url.begin(), release.url.end()), (size_t)release.size, body, progress);
    if (!error.empty()) {
        return error;
    }
    {
        std::ofstream f(to, std::ios::binary | std::ios::trunc);
        f.write(body.data(), (std::streamsize)body.size());
        if (!f.flush()) {
            return tx("İndirilen dosya yazılamadı.", "Could not write the downloaded file.");
        }
    }
    if (body.size() != release.size || sha256_file(to) != release.sha256) {
        std::error_code ec;
        fs::remove(to, ec);
        return tx("İndirilen dosya GitHub'daki parmak iziyle uyuşmuyor; kurulmadı.", "The downloaded file does not match GitHub's fingerprint; it was not installed.");
    }
    return "";
}
#endif

std::string install_coop_zip(const fs::path& game_dir, const fs::path& zip, const std::string& tag, const fs::path& backup_dir,
    CoopProgress* progress)
{
    const auto stage = [&](CoopProgress::Stage s) {
        if (progress) {
            progress->stage = s;
        }
    };
    stage(CoopProgress::Unpack);
    std::error_code ec;
    const fs::path temp = fs::temp_directory_path() / (L"elden_coop_" + std::to_wstring(GetTickCount64()));
    fs::create_directories(temp, ec);
    const auto done = [&](const char* message) {
        std::error_code ignored;
        fs::remove_all(temp, ignored);
        return std::string(message);
    };
    if (!unpack(zip, temp) || !fs::exists(temp / L"ersc_launcher.exe", ec) || !fs::exists(temp / L"SeamlessCoop" / L"ersc.dll", ec)) {
        return done(tx("Zip açılamadı ya da içinde Seamless Co-op yok; hiçbir şey değişmedi.", "The zip could not be opened or has no Seamless Co-op in it; nothing changed."));
    }
    const CoopValues mine = read_coop_settings(game_dir);
    const bool had = coop_installed(game_dir);
    stage(CoopProgress::Backup);
    if (had) {
        fs::remove_all(backup_dir, ec); // one step back is kept
        if (!copy_coop(game_dir, backup_dir)) {
            return done(tx("Eski sürüm yedeklenemedi; hiçbir şey değişmedi.", "Could not back up the old version; nothing changed."));
        }
    }
    stage(CoopProgress::Copy);
    fs::remove(marker(game_dir), ec);
    if (!copy_coop(temp, game_dir) || (!mine.empty() && !write_coop_settings(game_dir, mine))) {
        if (had) {
            copy_coop(backup_dir, game_dir);
        }
        return done(tx("Güncelleme kurulamadı (oyun açık olabilir); eski sürüm geri kondu.", "Could not install the update (the game may be running); the old version was put back."));
    }
    const auto size = fs::file_size(game_dir / L"SeamlessCoop" / L"ersc.dll", ec);
    std::ofstream(marker(game_dir), std::ios::trunc) << tag << '\n' << size << '\n';
    return done("");
}

} // namespace mgr
