// Nexus Mods (nexus.cpp, nxm_handler.cpp): names, links, answers, the key file and who opens the links. And what a report hides (report.cpp).
// Nothing here goes online: downloads come from a small server on this computer.
#include <winsock2.h>
#include <ws2tcpip.h>
#pragma comment(lib, "ws2_32.lib")
#include "check.h"
#include "manager/lang.h"
#include "manager/core/json.h"
#include "manager/core/nexus.h"
#include "manager/core/report.h"
#include "manager/core/updates.h"

#include <deque>
#include <mutex>
#include <thread>

using namespace mgr;

static bool is_name(const char* stem, const char* name, int mod, const char* version)
{
    const NexusName n = parse_nexus_name(stem);
    return n.name == name && n.mod == mod && n.version == version;
}

static void test_names()
{
    CHECK(is_name("LeovvayGore 1836 1.1.2 2026-12-12T13-08Z QXvudX1eC", "LeovvayGore", 1836, "1.1.2"));
    CHECK(is_name("Immersive Lanterns v1.05 1759 1.05 2026-10-25T01-46Z URti3RMAF", "Immersive Lanterns", 1759, "1.05"));
    CHECK(is_name("Boss Arena (Progression Mode) 5645 Progression-3.7.2 2026-12-09T14-32Z ocIwU3qXU", "Boss Arena (Progression Mode)", 5645, "Progression-3.7.2"));
    CHECK(is_name("LeovvayGore 1836 1.1.2 2026-12-12T13-08Z QXvudX1eC (1)", "LeovvayGore", 1836, "1.1.2"));
    CHECK(is_name("Seamless Co-op-510-1-9-1-1750000000", "Seamless Co-op", 510, "1.9.1"));
    CHECK(is_name("Mod-2-1836-1-0-1700000000", "Mod-2", 1836, "1.0"));
    CHECK(is_name("Night Cape", "Night Cape", 0, ""));
    CHECK(is_name("Cool Mod 2.0", "Cool Mod 2.0", 0, ""));
    CHECK(parse_nexus_name(std::string(100000, '-')).mod == 0);
    CHECK(same_mod_name("Adjust The Fov", "adjust-the_FOV") && !same_mod_name("Cape", "Cape 2") && !same_mod_name("", "") && !same_mod_name("--", "()"));
    CHECK(same_mod_name("\xE6\xAD\xA6 (new)", "\xE6\xAD\xA6 NEW") && !same_mod_name("\xE6\xAD\xA6", "\xE6\xAD\xA7"));
}

static void test_links()
{
    CHECK(parse_nexus_page("https://www.nexusmods.com/eldenring/mods/510?tab=files") == 510);
    CHECK(parse_nexus_page(" nexusmods.com/games/eldenring/mods/1836/ ") == 1836);
    CHECK(parse_nexus_page("https://www.nexusmods.com/skyrim/mods/510") == 0);
    CHECK(parse_nexus_page("https://nexusmods.com.evil.example/eldenring/mods/510") == 0);
    CHECK(parse_mod_link("https://www.nexusmods.com/eldenring/mods/510") == "nexus:510");
    CHECK(parse_mod_link("github.com/o/r") == "o/r" && nexus_mod_of("o/r") == 0 && nexus_mod_of("nexus:510") == 510);
    CHECK(mod_link_page("nexus:510", true) == L"https://www.nexusmods.com/eldenring/mods/510?tab=files");

    const auto l = parse_nxm("nxm://eldenring/mods/510/files/1234?key=Ab_c-9&expires=1760000000&user_id=7");
    CHECK(l && l->game == "eldenring" && l->mod == 510 && l->file == 1234 && l->key == "Ab_c-9" && l->expires == 1760000000);
    CHECK(parse_nxm("nxm://EldenRing/mods/1/files/2") && parse_nxm("nxm://EldenRing/mods/1/files/2")->key.empty());
    for (const char* bad : { "", "nxm://", "http://eldenring/mods/1/files/2", "nxm://eldenring/mods/1/files/2\" --x", "nxm://eldenring/mods/1/files/2?key=a b",
             "nxm://eldenring/collections/x/revisions/1", "nxm://elden ring/mods/1/files/2", "nxm://../mods/1/files/2", "nxm://eldenring/mods/1/files/2?key=%41" }) {
        CHECK(!parse_nxm(bad));
    }
    CHECK(is_nxm(L"NXM://x") && !is_nxm(L"C:\\nxm://x") && !is_nxm(L""));
}

static void test_answers()
{
    const char* json = R"({"other":"name","name" : "A \"B\" \u00fc","size_in_bytes":null,"size_kb":12,"n":9000000000})";
    CHECK(json_text(json, "name") == "A \"B\" \xc3\xbc" && json_text(json, "size_kb").empty() && json_text(json, "none").empty());
    CHECK(json_number(json, "size_in_bytes") == 0 && json_number(json, "size_kb") == 12 && json_number(json, "n") == 9000000000ull);
    CHECK(json_text("{\"name\":", "name").empty() && json_text("{\"name\":\"x\\", "name") == "x\\");
    const auto v = parse_nexus_versions(R"({"data":{"legacyMods":{"nodes":[{"modId":510,"version":"2.0.2"},{"version":"a}b","modId":7},{"modId":8,"version":null}]}}})");
    CHECK(v.size() == 2 && v.at(510) == "2.0.2" && v.at(7) == "a}b");
    CHECK(parse_nexus_versions("{\"errors\":[]}").empty() && parse_nexus_versions("").empty());

    ModSource s { "nexus:510", "2.0.2", "2.0.10", 1 };
    CHECK(update_available(s));
    s.known = "v2.0.10";
    CHECK(!update_available(s));
    s.known = "3.0"; // the page can lag behind its newest file
    CHECK(!update_available(s));
    s.known = "?"; // gone back to a version nobody knows the number of
    CHECK(update_available(s));

    // A page with two variants names the version of both.
    CHECK(version_variant("Progression-3.7.2") == "progression" && version_variant("Boss Mode - 2") == "boss mode");
    CHECK(version_variant("1.2").empty() && version_variant("v1.2").empty() && version_variant(" Beta 3").empty() && version_variant("?").empty() && version_variant("").empty());
    s.latest = "Sandbox-3.10.2---Progression-3.7.2";
    for (const auto& [known, update] : { std::pair { "Progression-3.7.2", false }, { "Progression-3.7.1", true }, { "Sandbox-3.10.2", false }, { "Sandbox-3.10.1", true }, { "3.10.2", false }, { "Other-1.0", true } }) {
        s.known = known;
        CHECK(update_available(s) == update);
    }
    s.latest = "2.0"; // the variant is not named: the number counts
    s.known = "Lite-1.0";
    CHECK(update_available(s));
}

static void test_json()
{
    const auto j = parse_json(R"( {"a":[1,-2.5e3,"x\"\\\/\n\u00fc \ud83d\ude00",true,false,null],"b":{"c":{"d":"4333"}},"a":"second","":7} )");
    CHECK(j && j->type == Json::Type::Object && j->members.size() == 4);
    const auto& a = (*j)["a"].items;
    CHECK(a.size() == 6 && a[0].number() == 1 && a[1].text == "-2.5e3" && a[3].type == Json::Type::True && a[4].type == Json::Type::False && a[5].type == Json::Type::Null);
    CHECK(a[2].text == "x\"\\/\n\xC3\xBC \xF0\x9F\x98\x80"); // the last letter comes as two \u
    CHECK((*j)["b"]["c"]["d"].number() == 4333 && (*j)[""].number() == 7);
    CHECK((*j)["none"]["at"]["all"].type == Json::Type::Null && (*j)["none"].number() == 0 && a[2].number() == 0 && (*j)["none"].items.empty());
    CHECK(parse_json("[]") && parse_json("{}") && parse_json(" 12 ") && parse_json("\"\""));
    for (const char* bad : { "", " ", "{", "[", "[1", "[1,", "[1,]", "{\"a\"}", "{\"a\":}", "{\"a\":1,}", "{a:1}", "[1] x", "\"open", "\"\\", "\"\\u12", "\"\\u12g4\"", "tru", "nul", "<html>", "[1 2]", "{\"a\" 1}" }) {
        CHECK(!parse_json(bad));
    }
    CHECK(!parse_json(std::string("[1]\0", 4))); // no letter after the end
    CHECK(parse_json(std::string(50, '[') + std::string(50, ']')) && !parse_json(std::string(100000, '[')) && !parse_json(std::string(100, '[') + std::string(100, ']')));
}

static void test_plain_line()
{
    const auto plain = [](const char* text) { return plain_line(text, 200); };
    CHECK(plain("- Fixed  a <b>crash</b><br />with\nthe cape ") == "Fixed a crash with the cape");
    CHECK(plain("-5% damage") == "-5% damage" && plain("* Bows") == "Bows" && plain("\xE2\x80\xA2 Bows") == "Bows" && plain("-- - ") == "" && plain("") == "");
    CHECK(plain("a &amp; b &#92; &gt; &#x41; &bogus; &") == "a & b \\ > A &bogus; &" && plain("&amp;lt;") == "&lt;");
    CHECK(plain("x &lt;b&gt; y < 3 and 4 > 2") == "x <b> y < 3 and 4 > 2"); // what was written as text stays
    CHECK(plain("[b]Bold[/b] [url=https://a.b]here[/url] [1.2] [WIP] [") == "Bold here [1.2] [WIP] [");
    CHECK(plain_line("abcdef", 3) == "abc\xE2\x80\xA6" && plain_line("ab\xC3\xBC", 3) == "ab\xE2\x80\xA6" && plain_line("abc", 3) == "abc");
}

static void test_needs()
{
    auto n = parse_nexus_needs(R"({"data":{"mod":{"legacyModRequirementsEnabled":true,"modRequirements":{
        "dlcRequirements":[{"notes":null,"gameExpansion":{"name":"Shadow of the Erdtree"}}],
        "nexusRequirements":{"nodes":[
            {"gameId":"4333","modId":"117","modName":"A loader","notes":"- Only for\nthe <i>DLL</i>","url":""},
            {"gameId":"0","modId":"0","modName":"Outside","notes":"","url":"https://github.com/o/r"},
            {"gameId":"0","modId":"0","modName":"Odd","notes":"","url":"file:///C:/x.exe"},
            {"gameId":"0","modId":"0","modName":"Hidden","notes":"","url":"https://github.com@evil.example/x"},
            {"gameId":"1704","modId":"5","modName":"Of another game","notes":"","url":""},
            {"gameId":"4333","modId":"9","modName":"","notes":"","url":""}]}}}}})");
    CHECK(n && !n->per_file && n->list.size() == 6);
    if (n && n->list.size() == 6) {
        const auto& l = n->list;
        CHECK(l[0].dlc && l[0].name == "Shadow of the Erdtree" && l[0].mods.empty());
        CHECK(l[1].name == "A loader" && l[1].mods == std::vector<int> { 117 } && l[1].note == "Only for the DLL" && l[1].url.empty() && !l[1].dlc);
        CHECK(l[2].mods.empty() && l[2].url == "https://github.com/o/r" && l[3].url.empty() && l[4].url.empty() && l[5].mods.empty());
    }
    // Moved to the newer lists: the old one is no answer any more, whatever is in it.
    n = parse_nexus_needs(R"({"data":{"mod":{"legacyModRequirementsEnabled":false,"modRequirements":{"dlcRequirements":[],"nexusRequirements":{"nodes":[{"gameId":"4333","modId":"1","modName":"Old"}]}}}}})");
    CHECK(n && n->per_file && n->list.empty());
    n = parse_nexus_needs(R"({"data":{"mod":{"legacyModRequirementsEnabled":true,"modRequirements":{"dlcRequirements":[],"nexusRequirements":{"nodes":[]}}}}})");
    CHECK(n && !n->per_file && n->list.empty());
    for (const char* bad : { "", "{}", "<html>", R"({"errors":[{"message":"x"}]})", R"({"data":{"mod":null}})", R"({"data":{"mod":{"modRequirements":null}}})" }) {
        CHECK(!parse_nexus_needs(bad));
    }

    const std::string mods = R"({"dependencies":[
        {"id":"1","candidate_mod_files":[
            {"id":"1","name":"Main file","mod":{"id":"1","game_scoped_id":"510","name":"Co-op","game":{"id":"4333"}}},
            {"id":"2","name":"Other file","mod":{"id":"1","game_scoped_id":"510","name":"Co-op","game":{"id":"4333"}}},
            {"id":"3","name":"Fork","mod":{"id":"2","game_scoped_id":"77","name":"Fork of it","game":{"id":"4333"}}}]},
        {"id":"2","candidate_mod_files":[{"id":"4","name":"Texture pack 2","mod":{"id":"3","game_scoped_id":"8","name":"Textures","game":{"id":"1704"}}}]},
        {"id":"3","candidate_mod_files":[]}]})";
    const std::string dlc = R"({"dlc_dependency_definitions":[{"id":"1","dlc_targets":[{"id":"1","name":"Shadow of the Erdtree"},{"id":"2","name":"Another"}]}]})";
    lang::english = true;
    for (const bool wrapped : { false, true }) {
        const auto f = wrapped ? parse_file_needs("{\"data\":" + mods + "}", "{\"data\":" + dlc + "}") : parse_file_needs(mods, dlc);
        CHECK(f && f->size() == 4);
        if (f && f->size() == 4) {
            CHECK((*f)[0].dlc && (*f)[0].name == "Shadow of the Erdtree / Another");
            CHECK((*f)[1].name == "Co-op / Fork of it" && (*f)[1].mods == std::vector<int>({ 510, 77 }) && (*f)[1].file.empty());
            CHECK((*f)[2].name == "Textures" && (*f)[2].mods.empty() && (*f)[2].file == "Texture pack 2" && (*f)[2].note.empty());
            CHECK((*f)[3].name == "A mod that is no longer on Nexus");
        }
    }
    lang::english = false;
    CHECK(parse_file_needs(R"({"dependencies":[]})", "") && parse_file_needs(R"({"dependencies":[]})", "")->empty());
    CHECK(!parse_file_needs("", dlc) && !parse_file_needs("{}", dlc) && !parse_file_needs(R"({"title":"Unauthorized","status":401})", dlc));
}

static void test_changes()
{
    const char* const json = R"({"data":{"modFiles":[
        {"version":"1.0","date":100,"changelogText":["First"]},
        {"version":"1.2","date":300,"changelogText":["- Fixed the cape","","Bows &amp; arrows<br />too"]},
        {"version":"1.10","date":400,"changelogText":["Ten"]},
        {"version":"v1.10","date":390,"changelogText":["The same version again"]},
        {"version":"1.3","date":350,"changelogText":[]},
        {"version":"1.4","date":360,"changelogText":null}]}})";
    auto c = parse_nexus_changes(json, "1.1");
    CHECK(c && c->size() == 2 && (*c)[0].version == "1.10" && (*c)[1].version == "1.2" && (*c)[1].lines == std::vector<std::string>({ "Fixed the cape", "Bows & arrows too" }));
    CHECK(parse_nexus_changes(json, "1.10") && parse_nexus_changes(json, "1.10")->empty());
    c = parse_nexus_changes(json, "main"); // no number to compare: only the newest one's
    CHECK(c && c->size() == 1 && (*c)[0].version == "1.10");
    const char* const two = R"({"data":{"modFiles":[
        {"version":"Sandbox-3.10","date":900,"changelogText":["For the sandbox"]},
        {"version":"Progression-3.7.2","date":800,"changelogText":["For the progression"]},
        {"version":"3.8","date":750,"changelogText":["For both"]},
        {"version":"Progression-3.7.1","date":700,"changelogText":["What the user has"]}]}})";
    c = parse_nexus_changes(two, "Progression-3.7.1");
    CHECK(c && c->size() == 2 && (*c)[0].version == "Progression-3.7.2" && (*c)[1].version == "3.8");
    c = parse_nexus_changes(two, "Lite-3.7.1"); // none of the files has that name: they are all shown
    CHECK(c && c->size() == 3);
    CHECK(parse_nexus_changes(R"({"data":{"modFiles":[]}})", "1.0") && !parse_nexus_changes(R"({"data":{"modFiles":null}})", "1.0") && !parse_nexus_changes("", "1.0"));
}

static void test_handler()
{
    const std::wstring k = L"Software\\EldenModManagerTest";
    RegDeleteTreeW(HKEY_CURRENT_USER, k.c_str());
    const auto set = [&](const wchar_t* command) {
        RegSetKeyValueW(HKEY_CURRENT_USER, (k + L"\\nxm\\shell\\open\\command").c_str(), nullptr, REG_SZ, command, (DWORD)((wcslen(command) + 1) * 2));
    };
    CHECK(nxm_command(k).empty() && !nxm_is_ours(k));
    CHECK(nxm_take(k) && nxm_is_ours(k) && nxm_give_back(k) && nxm_command(k).empty()); // nobody had them
    const wchar_t* other = L"\"C:\\Other Manager\\other.exe\" \"%1\"";
    set(other);
    CHECK(nxm_take(k) && nxm_is_ours(k));
    CHECK(nxm_take(k)); // twice: the other one is still what is remembered
    CHECK(!nxm_pass_on(L"nxm://skyrim/mods/1/files/2\" & calc", k));
    CHECK(nxm_give_back(k) && nxm_command(k) == other);
    CHECK(nxm_give_back(k) && nxm_command(k) == other); // not ours: left alone
    CHECK(nxm_take(k));
    set(L"\"C:\\third.exe\" \"%1\"");
    CHECK(!nxm_is_ours(k) && nxm_give_back(k) && nxm_command(k) == L"\"C:\\third.exe\" \"%1\"");
    RegDeleteTreeW(HKEY_CURRENT_USER, k.c_str());
}

static void test_key_file()
{
#ifndef EMM_OFFLINE
    const fs::path f = fresh_dir(L"nexus_key") / L"sub" / L"key.bin";
    const std::string key = "not-a-real-key-0123456789==";
    CHECK(load_nexus_key(f).empty());
    CHECK(save_nexus_key(f, key) && load_nexus_key(f) == key);
    {
        std::ifstream in(f, std::ios::binary);
        const std::string raw((std::istreambuf_iterator<char>(in)), {});
        CHECK(raw.find("not-a-real") == std::string::npos);
    }
    touch(f, "damaged");
    CHECK(load_nexus_key(f).empty());
    CHECK(save_nexus_key(f, "") && !fs::exists(f));
    CHECK(!check_nexus_key("short").empty() && !check_nexus_key("aaaaaaaaaaaaaaaaaaaaaaaa\r\nX: y").empty()); // refused before anything is sent
#endif
}

static void test_scan()
{
    const auto is = [](const char* status, int file = 7) {
        return parse_nexus_scan("{\"data\":{\"modFiles\":[{\"fileId\":6,\"scannedV2\":\"QUARANTINED\"},{\"fileId\":7,\"scannedV2\":\"" + std::string(status) + "\"}]}}", file);
    };
    CHECK(is("VERIFIED") == NexusScan::Clean && is("INTERNALLY_VERIFIED") == NexusScan::Clean && is("MANUALLY_VERIFIED") == NexusScan::Clean);
    CHECK(is("QUARANTINED") == NexusScan::Quarantined && is("VERIFIED", 6) == NexusScan::Quarantined);
    CHECK(is("QUEUED") == NexusScan::Waiting && is("NOT_SCANNED") == NexusScan::Waiting && is("WAITING_REPORT") == NexusScan::Waiting);
    CHECK(is("TOO_LARGE") == NexusScan::Incomplete && is("PARTIAL") == NexusScan::Incomplete && is("REPORT_ERROR") == NexusScan::Incomplete);
    CHECK(is("SOMETHING_NEW") == NexusScan::Unknown && is("VERIFIED", 8) == NexusScan::Unknown && parse_nexus_scan("", 7) == NexusScan::Unknown);
    CHECK(parse_nexus_scan("{\"errors\":[{\"message\":\"VERIFIED\"}]}", 7) == NexusScan::Unknown);
}

#ifndef EMM_OFFLINE
// Hands out one file and does with each request what its turn says; without turns left it answers properly.
struct FileServer {
    struct Turn {
        int status = 0;          // sent instead of the file, 0: none
        uint64_t most = ~0ull;   // bytes of the body before it hangs up
        bool ranges = true;      // false: always the whole file
        uint64_t shift = 0;      // says that its part begins so much later than asked
    };
    std::string file;
    std::deque<Turn> turns;
    std::vector<std::string> asked; // the first line and the Range line of every request
    std::function<void(uint64_t sent)> on_send;
    std::mutex m;
    SOCKET s = INVALID_SOCKET;
    int port = 0;
    std::thread t;

    FileServer()
    {
        WSADATA w;
        WSAStartup(MAKEWORD(2, 2), &w);
        s = socket(AF_INET, SOCK_STREAM, 0);
        sockaddr_in a {};
        a.sin_family = AF_INET;
        a.sin_addr.s_addr = htonl(INADDR_LOOPBACK);
        int n = sizeof(a);
        bind(s, (sockaddr*)&a, n);
        getsockname(s, (sockaddr*)&a, &n);
        port = ntohs(a.sin_port);
        listen(s, 8);
        t = std::thread([this] {
            for (SOCKET c; (c = accept(s, nullptr, nullptr)) != INVALID_SOCKET;) {
                serve(c);
                closesocket(c);
            }
        });
    }
    ~FileServer()
    {
        closesocket(s);
        t.join();
        WSACleanup();
    }
    std::string url(const char* name = "file.zip") const { return "http://127.0.0.1:" + std::to_string(port) + "/" + name; }
    void serve(SOCKET c)
    {
        std::string head;
        char buf[4096];
        for (int n; head.find("\r\n\r\n") == std::string::npos && (n = recv(c, buf, sizeof(buf), 0)) > 0;) {
            head.append(buf, n);
        }
        if (head.empty()) {
            return;
        }
        Turn turn;
        uint64_t from = 0;
        {
            std::lock_guard<std::mutex> lock(m);
            const size_t r = head.find("Range: bytes=");
            from = r == std::string::npos ? 0 : strtoull(head.c_str() + r + 13, nullptr, 10);
            asked.push_back(head.substr(4, head.find(' ', 4) - 4) + (r == std::string::npos ? "" : " " + head.substr(r + 13, head.find('\r', r) - r - 13)));
            if (!turns.empty()) {
                turn = turns.front();
                turns.pop_front();
            }
        }
        const bool part = from && turn.ranges;
        std::string answer;
        if (turn.status) {
            answer = "HTTP/1.1 " + std::to_string(turn.status) + " No\r\nContent-Length: 9\r\nConnection: close\r\n\r\nnot a zip";
            send(c, answer.data(), (int)answer.size(), 0);
            return;
        }
        if (part && from >= file.size()) {
            answer = "HTTP/1.1 416 No\r\nContent-Range: bytes */" + std::to_string(file.size()) + "\r\nContent-Length: 0\r\nConnection: close\r\n\r\n";
            send(c, answer.data(), (int)answer.size(), 0);
            return;
        }
        const size_t at = part ? (size_t)from : 0;
        answer = part ? "HTTP/1.1 206 Partial Content\r\nContent-Range: bytes " + std::to_string(at + turn.shift) + "-" + std::to_string(file.size() - 1) + "/" + std::to_string(file.size()) + "\r\n" : "HTTP/1.1 200 OK\r\n";
        answer += "Content-Length: " + std::to_string(file.size() - at) + "\r\nConnection: close\r\n\r\n";
        send(c, answer.data(), (int)answer.size(), 0);
        const uint64_t end = at + std::min<uint64_t>(turn.most, file.size() - at);
        for (uint64_t i = at; i < end;) {
            const int n = send(c, file.data() + i, (int)std::min<uint64_t>(end - i, 65536), 0);
            if (n <= 0) {
                return;
            }
            i += n;
            if (on_send) {
                on_send(i);
            }
        }
        if (end < file.size()) { // hangs up in the middle
            Sleep(50); // what was sent arrives first
            const linger hard { 1, 0 };
            setsockopt(c, SOL_SOCKET, SO_LINGER, (const char*)&hard, sizeof(hard));
        }
    }
};

static std::string bytes_of(const fs::path& p)
{
    std::ifstream f(p, std::ios::binary);
    return std::string((std::istreambuf_iterator<char>(f)), {});
}

static void test_download()
{
    const fs::path d = fresh_dir(L"nexus_parts"), parts = d / L"parts", to = d / L"in" / L"file.zip";
    FileServer web;
    web.file.resize(3u << 20);
    for (size_t i = 0; i < web.file.size(); ++i) {
        web.file[i] = (char)(i * 2654435761u >> 13);
    }
    NexusFile f { "A mod", "1.0", "file.zip", web.file.size(), web.url() };
    const auto again = [&](std::string&) { NexusFile n = f; n.url = web.url("fresh.zip"); return std::optional(n); };
    const auto run = [&](std::deque<FileServer::Turn> turns, NexusProgress& p, const auto& other) {
        std::error_code ec;
        fs::remove(to, ec);
        web.turns = std::move(turns);
        web.asked.clear();
        return download_nexus_file(nexus_part(parts, 5, 77, f), to, p, other);
    };
    const auto whole = [&] { return bytes_of(to) == web.file && nexus_parts(parts).empty() && fs::is_empty(parts); };
    {
        NexusProgress p;
        CHECK(!run({}, p, again).empty() && web.asked.empty()); // http is only for this test
    }
    nexus_test_server = true;
    nexus_test_waits = 2;
    const std::string rest = "/file.zip 102400-";
    {
        NexusProgress p;
        CHECK(run({}, p, again).empty() && whole() && p.bytes == web.file.size() && !p.lost && web.asked == std::vector<std::string>({ "/file.zip" }));
    }
    { // it breaks off twice, and is away for a moment in between
        NexusProgress p;
        CHECK(run({ { 0, 102400 }, { 503 }, { 0, 0 }, { 0, 200000 } }, p, again).empty() && whole());
        CHECK(web.asked == std::vector<std::string>({ "/file.zip", rest, rest, rest, "/file.zip 302400-" }));
    }
    { // a server that cannot begin in the middle
        NexusProgress p;
        CHECK(run({ { 0, 102400 }, { 0, ~0ull, false } }, p, again).empty() && whole() && web.asked == std::vector<std::string>({ "/file.zip", rest }) && p.bytes == web.file.size());
    }
    { // the address has run out: a new one, and on from there
        NexusProgress p;
        CHECK(run({ { 0, 102400 }, { 403 } }, p, again).empty() && whole() && web.asked == std::vector<std::string>({ "/file.zip", rest, "/fresh.zip 102400-" }));
    }
    { // a part that is not what was asked for: from the start, once
        NexusProgress p;
        CHECK(run({ { 0, 102400 }, { 0, ~0ull, true, 5 } }, p, again).empty() && whole() && web.asked == std::vector<std::string>({ "/file.zip", rest, "/file.zip" }));
    }
    { // refused for good: what is here stays, and the next one goes on from there
        NexusProgress p;
        const auto no = [](std::string& error) { error = "press it again"; return std::optional<NexusFile>(); };
        CHECK(run({ { 0, 102400 }, { 403 } }, p, no) == "press it again" && !fs::exists(to));
        const auto left = nexus_parts(parts);
        CHECK(left.size() == 1 && left[0].have == 102400 && left[0].total == web.file.size() && left[0].mod == 5 && left[0].id == 77 && left[0].file.title == "A mod" && left[0].file.version == "1.0" && left[0].file.url.empty());
        NexusFile other = f;
        other.size += 1;
        CHECK(nexus_part(parts, 5, 77, f).have == 102400 && nexus_part(parts, 5, 77, other).have == 0 && nexus_part(parts, 5, 78, f).have == 0);
        CHECK(bytes_of(left[0].path) == web.file.substr(0, 102400));
        CHECK(bytes_of(fs::path(left[0].path).replace_extension(L".txt")).find("127.0.0.1") == std::string::npos); // its address is nobody's business
        CHECK(run({ { 404 } }, p, [&](std::string&) { return std::optional<NexusFile>(); }).find("404") != std::string::npos);
        CHECK(run({}, p, again).empty() && whole() && web.asked == std::vector<std::string>({ rest }));
    }
    { // everything had arrived, only the end was missed
        NexusProgress p;
        CHECK(run({ { 0, 102400 }, { 403 }, { 403 } }, p, again).find("403") != std::string::npos);
        fs::create_directories(parts);
        std::ofstream(parts / L"5-77.part", std::ios::binary) << web.file;
        std::ofstream(parts / L"5-77.txt", std::ios::binary) << "file.zip\nA mod\n1.0\n" << web.file.size() << "\n0\n";
        CHECK(run({}, p, again).empty() && whole() && web.asked.size() == 1);
        CHECK(run({ { 0, 102400 }, { 403 }, { 403 } }, p, again).find("403") != std::string::npos);
        std::ofstream(parts / L"5-77.part", std::ios::binary | std::ios::app) << web.file.substr(102400);
        CHECK(run({}, p, again).empty() && whole() && web.asked.empty()); // its size is known: nothing to ask for
    }
    { // it stays away
        NexusProgress p;
        CHECK(!run(std::deque<FileServer::Turn>(40, { 0, 0 }), p, again).empty() && web.asked.size() >= 31 && nexus_parts(parts).empty());
        web.turns.clear();
    }
    // Stopped by the user: a small piece goes, a big one stays.
    web.file.resize(40u << 20, 'x');
    f.size = web.file.size();
    for (const bool big : { false, true }) {
        NexusProgress p;
        web.on_send = [&](uint64_t sent) { p.cancel = p.cancel || sent >= (big ? 25u << 20 : 1u << 20); };
        CHECK(!run({}, p, again).empty() && !fs::exists(to));
        web.on_send = {};
        const auto left = nexus_parts(parts);
        CHECK(left.size() == (big ? 1u : 0u));
        if (big && !left.empty()) {
            CHECK(left[0].have >= 20u << 20 && left[0].have < web.file.size());
            NexusProgress q;
            CHECK(run({}, q, again).empty() && whole() && web.asked == std::vector<std::string>({ "/file.zip " + std::to_string(left[0].have) + "-" }));
        }
    }
    { // two at once: the second waits for the first to let go
        NexusProgress a, b;
        web.turns = { { 0, 2u << 20 } };
        nexus_test_waits = 300;
        std::thread first([&] { CHECK(!download_nexus_file(nexus_part(parts, 5, 77, f), d / L"other.zip", a, again).empty()); });
        while (!a.lost) {
            Sleep(5);
        }
        std::thread stop([&] { Sleep(250); a.cancel = true; });
        const std::string error = download_nexus_file(nexus_part(parts, 5, 77, f), to, b, again);
        first.join();
        stop.join();
        CHECK(error.empty() && whole() && !fs::exists(d / L"other.zip"));
        nexus_test_waits = 1000;
    }
    { // nobody went on with it for a week
        fs::create_directories(parts);
        touch(parts / L"5-77.part", "abc");
        touch(parts / L"5-77.txt", "file.zip\nA mod\n1.0\n9\n9\n");
        touch(parts / L"6-78.part", "abc");
        touch(parts / L"6-78.txt", "b.zip\nB\n\n9\n9\n");
        touch(parts / L"what.part", "abc");
        CHECK(nexus_parts(parts).size() == 2);
        fs::last_write_time(parts / L"5-77.part", fs::file_time_type::clock::now() - std::chrono::hours(24 * 8));
        const auto left = nexus_parts(parts);
        CHECK(left.size() == 1 && left[0].mod == 6 && !fs::exists(parts / L"5-77.part") && !fs::exists(parts / L"5-77.txt"));
        CHECK(!left.empty() && drop_nexus_part(left[0]) && nexus_parts(parts).empty());
    }
    nexus_test_server = false;
}
#endif

static void test_report()
{
    const std::string t = hide_user("c:\\users\\Jane\\x C:/Users/jane/y \"C:\\\\Users\\\\Jane\\\\z\" janet JANE. 76561198000000001 765611980000000012", L"C:\\Users\\Jane", L"jane");
    CHECK(t == "%USERPROFILE%\\x %USERPROFILE%/y \"%USERPROFILE%\\\\z\" janet <user>. <steam id> 765611980000000012");
    CHECK(hide_user("al and all", L"", L"al") == "al and all");
    CHECK(windows_version().rfind("Windows 1", 0) == 0);
    const fs::path d = fresh_dir(L"report");
    wchar_t home[MAX_PATH] {};
    GetEnvironmentVariableW(L"USERPROFILE", home, MAX_PATH);
    CHECK(save_report(d / L"r.zip", { { L"report.txt", "in " + u8(std::wstring(home)) + "\\Desktop" }, { L"log.txt", "b" } }));
    fs::create_directories(d / L"out");
    CHECK(extract_archive(d / L"r.zip", d / L"out"));
    std::ifstream in(d / L"out" / L"report.txt", std::ios::binary);
    CHECK(std::string((std::istreambuf_iterator<char>(in)), {}) == "in %USERPROFILE%\\Desktop" && fs::exists(d / L"out" / L"log.txt"));
}

void run_nexus_tests()
{
    test_names();
    test_links();
    test_answers();
    test_json();
    test_plain_line();
    test_needs();
    test_changes();
    test_handler();
    test_key_file();
    test_scan();
#ifndef EMM_OFFLINE
    test_download();
#endif
    test_report();
}
