#pragma once
// Nexus Mods: page links, the names of its downloads, "Mod Manager Download" links and (not in the Nexus edition) its API.
// Covered by tests/nexus_tests.cpp.
#include "loader.h"

#include <atomic>
#include <functional>
#include <map>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

namespace mgr {

// A download's file name without its extension. mod 0: not one of theirs, name is the text as it was.
//   "LeovvayGore 1836 1.1.2 2026-12-12T13-08Z QXvudX1eC"  and the older  "LeovvayGore-1836-1-1-2-1700000000"
struct NexusName {
    std::string name;    // without a version at its end that only repeats the file's
    int mod = 0;
    std::string version; // "1.1.2"
};
NexusName parse_nexus_name(const std::string& stem);
std::string without_version(const std::string& name); // "NomadsBurden-0.1.0" -> "NomadsBurden"; "Mod 2" stays
bool same_mod_name(const std::string& a, const std::string& b); // letters and digits only: "Adjust The Fov" is "AdjustTheFov"

// The mod's number in an Elden Ring page address ("https://www.nexusmods.com/eldenring/mods/510?tab=files"); 0: none.
int parse_nexus_page(const std::string& text);
std::wstring nexus_page(int mod, bool files = false);

// nxm://eldenring/mods/510/files/1234?key=...&expires=...&user_id=...
struct NxmLink {
    std::string game;
    int mod = 0, file = 0;
    std::string key; // of this one download, from the site; empty for Premium members
    long long expires = 0;
};
std::optional<NxmLink> parse_nxm(const std::string& url); // nullopt when anything in it is not as expected
bool is_nxm(const std::wstring& text);

// --- nxm_handler.cpp: which program opens nxm links (HKCU, only when the user asks) ---
// classes: "Software\\Classes", a test key in tests.
std::wstring nxm_command(const std::wstring& classes = L"Software\\Classes"); // "" when none
bool nxm_is_ours(const std::wstring& classes = L"Software\\Classes");
bool nxm_take(const std::wstring& classes = L"Software\\Classes");       // the program that had them is remembered
bool nxm_give_back(const std::wstring& classes = L"Software\\Classes");  // it has them again; nothing when another took over since
// Links for other games go to the program that had them before. False when there is none.
bool nxm_pass_on(const std::wstring& url, const std::wstring& classes = L"Software\\Classes");

// The first "name": "value" in a JSON text, unescaped; "" when it is missing or not a string.
std::string json_text(std::string_view json, std::string_view name);
uint64_t json_number(std::string_view json, std::string_view name); // 0 when missing
// {"data":{"legacyMods":{"nodes":[{"modId":510,"version":"2.0.2"},...]}}}
std::map<int, std::string> parse_nexus_versions(std::string_view json);

// Something the page of a mod lists as needed. Authors also list what is only recommended: their note says so.
struct NexusNeed {
    std::string name;      // "A / B" when either will do
    std::string note;      // the author's words
    std::vector<int> mods; // its number among Elden Ring's mods on Nexus, any one of these; empty: it is not there
    std::string url;       // its page when it is not there; http or https, else empty
    bool dlc = false;
    std::string file;      // the one file of it that is meant, when the page says which
};
struct NexusNeeds {
    std::vector<NexusNeed> list;
    bool per_file = false; // the mod has moved to Nexus' newer lists, one for each file: list is empty, see parse_file_needs
};
std::optional<NexusNeeds> parse_nexus_needs(std::string_view json); // nullopt: not the answer that was asked for
// The newer lists: /v3/mod-file-versions/.../dependencies/ranges/materialized and .../dependencies/dlc
std::optional<std::vector<NexusNeed>> parse_file_needs(std::string_view mods, std::string_view dlc);

// What the author wrote about a version.
struct NexusChange {
    std::string version;
    std::vector<std::string> lines;
};
// The versions newer than known that have such notes, newest first; only the newest version's when known has no number in it.
std::optional<std::vector<NexusChange>> parse_nexus_changes(std::string_view json, const std::string& known);
// Text from a page on one line: no HTML, no BBCode, no bullet in front, cut after `most` bytes.
std::string plain_line(const std::string& text, size_t most);

// What Nexus' own virus check says about one file.
enum class NexusScan { Unknown, Clean, Waiting, Incomplete, Quarantined };
NexusScan parse_nexus_scan(std::string_view json, int file); // {"data":{"modFiles":[{"fileId":52891,"scannedV2":"VERIFIED"},...]}}

// What the page of a mod says about it, for the detail panel.
struct NexusAbout {
    std::string summary, author, category;
    std::string updated; // "2026-11-11"
    std::string picture; // its address, on nexusmods.com only; "" when there is none
    bool adult = false;  // marked so on Nexus: its picture is neither fetched nor shown
};
std::optional<NexusAbout> parse_nexus_about(std::string_view json, int mod); // nullopt: nothing about this mod in it
struct NexusPage {
    NexusAbout about;
    std::filesystem::path picture; // the file, empty when there is none
    bool old = false;              // kept for more than a day: time to ask again
};

struct NexusFile {
    std::string title, version, file_name;
    uint64_t size = 0;
    std::string url;
};
struct NexusProgress {
    std::atomic<uint64_t> bytes { 0 }; // of the file, that are here
    std::atomic<bool> cancel { false };
    std::atomic<bool> lost { false };  // the connection broke off; it tries again by itself
};
// A download on its way. What has arrived stays on the disk when it stops, and a later one of the same file goes on from there.
struct NexusPart {
    int mod = 0, id = 0;  // the mod's number on Nexus and its file's
    NexusFile file;       // its address is never written down
    uint64_t have = 0;    // bytes that are here
    uint64_t total = 0;   // the whole, as the server said; 0: it was never asked
    std::filesystem::path path;
    std::filesystem::file_time_type when; // last written to
};

#ifndef EMM_OFFLINE
// The user's personal API key: encrypted for this Windows account (DPAPI), only ever sent to api.nexusmods.com, never logged.
bool save_nexus_key(const std::filesystem::path& file, const std::string& key);
std::string load_nexus_key(const std::filesystem::path& file); // "" when there is none
// All block; errors are for the user.
std::string check_nexus_key(const std::string& key); // "" when Nexus accepts it
// The newest versions of these mods, one request for all of them. Needs no key; only the mod numbers are sent.
std::map<int, std::string> fetch_nexus_versions(const std::vector<int>& mods, std::string& error);
std::optional<NexusFile> fetch_nexus_file(const NxmLink& link, const std::string& key, std::string& error);
// What the file of this link needs. Only the newer lists take the key. nullopt: Nexus did not say.
std::optional<std::vector<NexusNeed>> fetch_nexus_needs(const NxmLink& link, const std::string& key);
std::optional<std::vector<NexusChange>> fetch_nexus_changes(int mod, const std::string& known); // needs no key
NexusScan fetch_nexus_scan(int mod, int file);                                                  // needs no key

// A mod's page is kept in dir (its answer and its picture), so it is there at once the next time, and without internet.
std::optional<NexusPage> kept_nexus_page(const std::filesystem::path& dir, int mod);
// Asks Nexus again (blocks, needs no key; only the mod's number is sent). False: nothing changed in dir.
bool refresh_nexus_page(const std::filesystem::path& dir, int mod, const std::atomic<bool>& cancel);

std::filesystem::path nexus_parts_dir();
NexusPart nexus_part(const std::filesystem::path& dir, int mod, int id, const NexusFile& file); // have is 0 when nothing of this very file is there
std::vector<NexusPart> nexus_parts(const std::filesystem::path& dir); // newest first; what nobody went on with for a week is deleted
bool drop_nexus_part(const NexusPart& part);
inline constexpr uint64_t k_nexus_part_kept = 20u << 20; // when the user stops, less than this is not kept: it is quick to get again
// Downloads what is missing of part and moves the whole file to `to`. While the connection comes and goes it tries again by
// itself, for about a quarter of an hour; when the address has run out, new_address gives another. "" or why not.
std::string download_nexus_file(NexusPart part, const std::filesystem::path& to, NexusProgress& progress,
    const std::function<std::optional<NexusFile>(std::string& error)>& new_address);
extern bool nexus_test_server;    // only tests set these: a download may come from http://127.0.0.1,
extern unsigned nexus_test_waits; // and this many milliseconds are one second between two tries
#endif

} // namespace mgr
