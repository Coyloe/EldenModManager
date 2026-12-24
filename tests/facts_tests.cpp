// The lines about a mod in the detail panel (mod_facts.cpp) and what is kept of its Nexus page. Nothing here goes online.
#include "check.h"
#include "manager/core/mod_facts.h"
#include "manager/core/nexus.h"

using namespace mgr;

static void test_pieces()
{
    const std::pair<const wchar_t*, Piece> all[] = { { L"regulation.bin", Piece::GameValues }, { L"chr\\c0000.anibnd.dcx", Piece::PlayerAnimations },
        { L"CHR/C0000_a00_hi.anibnd.dcx", Piece::PlayerAnimations }, { L"chr\\c0000.behbnd.dcx", Piece::PlayerMoves }, { L"chr\\c0000.chrbnd.dcx", Piece::PlayerBody },
        { L"chr\\c4800.anibnd.dcx", Piece::Characters }, { L"parts\\wp_a_0716.partsbnd.dcx", Piece::Weapons }, { L"parts\\bd_m_1010.partsbnd.dcx", Piece::Armor },
        { L"msg\\engus\\item.msgbnd.dcx", Piece::Texts }, { L"script\\talk\\m60_00_00_00.talkesdbnd.dcx", Piece::Dialogue }, { L"script\\aicommon.luabnd.dcx", Piece::Behavior },
        { L"map\\mapstudio\\m11_00_00_00.msb.dcx", Piece::Maps }, { L"action\\script\\c0000.hks", Piece::PlayerMoves }, { L"menu\\hi\\00_solo.tpfbdt", Piece::Menus },
        { L"param\\drawparam\\a.gparam.dcx", Piece::Light }, { L"dll\\X.dll", Piece::Other }, { L"oo2core.dll", Piece::Other } };
    for (const auto& [path, piece] : all) {
        CHECK(piece_of(path) == piece);
    }
    for (const wchar_t* none : { L"readme.txt", L"preview.PNG", L"chr\\c0000.anibnd.dcx.disabled", L"parts\\desktop.ini" }) {
        CHECK(!piece_of(none));
    }
    const auto n = count_pieces({ L"other.x", L"other.y", L"other.z", L"map\\a.msb.dcx", L"msg\\a", L"msg\\b", L"regulation.bin", L"readme.txt" });
    CHECK(n.size() == 4 && n[0].piece == Piece::GameValues && n[1].piece == Piece::Texts && n[1].files == 2 && n[2].piece == Piece::Maps && n[3].piece == Piece::Other && n[3].files == 3);
    CHECK(count_pieces({}).empty());
}

static void test_facts()
{
    const fs::path game = fresh_dir(L"facts"), mod = game / L"mods" / L"Moves";
    fs::create_directories(mod / L"chr");
    touch(mod / L"chr" / L"c0000.anibnd.dcx", "12345");
    touch(mod / L"readme.txt", "123");
    ModEntry e { "Moves", ModKind::Files, mod, true, 0, 2, LastSession::NotSeen, {} };
    ModFacts f = mod_facts(game, e, {});
    CHECK(f.bytes == 8 && f.pieces.size() == 1 && f.pieces[0].files == 1 && f.loaded.empty() && f.sessions == 0);
    touch(game / L"mod_loader_history.txt", "SESSION\t2026-12-20 10:00:01\t1.8.0.0\t1.17.2.0\nFILES\tMoves\t1\nSESSION\t2026-12-21 11:30:02\t1.8.0.0\t1.17.2.0\nFILES\tMoves\t1\nLOADED\tMoves\n");
    touch(game / L"mod_loader_log.txt", "SESSION\t2026-12-22 17:53:56\t1.8.0.0\t1.17.2.0\nFILES\tOther\t1\n");
    f = mod_facts(game, e, {});
    CHECK(f.loaded == "2026-12-21 11:30" && f.sessions == 3);
    touch(game / L"mods" / L"X.dll", "1234567");
    ModEntry d { "X", ModKind::Dll, game / L"mods" / L"X.dll", true, 0, 0, LastSession::NotSeen, {} };
    f = mod_facts(game, d, { mod, game / L"mods" / L"gone" });
    CHECK(f.bytes == 15 && f.pieces.empty() && f.loaded.empty());
}

static std::string page_json(const char* picture, const char* adult)
{
    return std::string(R"({"data":{"legacyMods":{"nodes":[{"modId":5,"summary":"other"},{"modId":510,"summary":"Overhaul to the <b>co-op</b>\nof \"Elden Ring\"","author":"","uploader":{"name":"Yui"},"modCategory":{"name":"Gameplay"},"updatedAt":"2026-11-11T19:00:20Z","adultContent":)")
        + adult + R"(,"pictureUrl":)" + picture + "}]}}}";
}

static void test_page()
{
    const char* const good = R"("https://staticdelivery.nexusmods.com/mods/4333/images/510/a.png")";
    const auto a = parse_nexus_about(page_json(good, "false"), 510);
    CHECK(a && a->summary == "Overhaul to the co-op of \"Elden Ring\"" && a->author == "Yui" && a->category == "Gameplay" && a->updated == "2026-11-11" && !a->adult);
    CHECK(a && a->picture == "https://staticdelivery.nexusmods.com/mods/4333/images/510/a.png");
    CHECK(!parse_nexus_about(page_json(good, "false"), 511) && !parse_nexus_about("", 510) && !parse_nexus_about("{\"errors\":[]}", 510));
    // A picture comes from Nexus over https, or not at all.
    for (const char* bad : { "null", R"("http://staticdelivery.nexusmods.com/a.png")", R"("https://example.com/a.png")", R"("https://nexusmods.com.example.com/a.png")",
             R"("https://staticdelivery.nexusmods.com@example.com/a.png")", R"("file:///c:/a.png")" }) {
        const auto b = parse_nexus_about(page_json(bad, "false"), 510);
        CHECK(b && b->picture.empty() && !b->summary.empty());
    }
    CHECK(parse_nexus_about(page_json(good, "true"), 510)->adult && parse_nexus_about(page_json(good, "null"), 510)->adult);
#ifndef EMM_OFFLINE
    const fs::path d = fresh_dir(L"pages");
    CHECK(!kept_nexus_page(d, 510));
    touch(d / L"510.json", page_json(good, "false").c_str());
    auto p = kept_nexus_page(d, 510);
    CHECK(p && p->picture.empty() && !p->old && p->about.author == "Yui");
    touch(d / L"510.img");
    p = kept_nexus_page(d, 510);
    CHECK(p && p->picture == d / L"510.img");
    fs::last_write_time(d / L"510.json", fs::file_time_type::clock::now() - std::chrono::hours(25));
    p = kept_nexus_page(d, 510);
    CHECK(p && p->old);
    touch(d / L"510.json", page_json(good, "true").c_str());
    p = kept_nexus_page(d, 510);
    CHECK(p && p->about.adult && p->picture.empty()); // even with one left from before
    touch(d / L"510.json", "{\"data\":");
    CHECK(!kept_nexus_page(d, 510)); // cut off while it was written
#endif
}

void run_facts_tests()
{
    test_pieces();
    test_facts();
    test_page();
}
