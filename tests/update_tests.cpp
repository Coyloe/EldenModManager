// Mod update checks (updates.cpp): link parsing, release answer parsing, version comparison, saving.
#include "check.h"
#include "manager/core/updates.h"

using namespace mgr;

void run_update_tests()
{
    CHECK(parse_github_repo("https://github.com/Owner/Cool-Mod") == "Owner/Cool-Mod");
    CHECK(parse_github_repo("https://github.com/Owner/Cool-Mod/releases/tag/v1.2?x=1") == "Owner/Cool-Mod");
    CHECK(parse_github_repo("github.com/o/r.git") == "o/r");
    CHECK(parse_github_repo("  o/r  ") == "o/r");
    CHECK(parse_github_repo("https://www.nexusmods.com/eldenring/mods/1").empty()); // only GitHub is understood
    CHECK(parse_github_repo("justaword").empty());
    CHECK(parse_github_repo("https://github.com/onlyowner").empty());
    CHECK(parse_github_repo("o/r r").empty());
    CHECK(parse_github_repo("").empty());

    CHECK(parse_latest_tag("{\"url\":\"x\",\"tag_name\": \"v1.4.0\",\"name\":\"n\"}") == "v1.4.0");
    CHECK(parse_latest_tag("{\"message\":\"Not Found\"}").empty());

    CHECK(same_version("v1.2", "1.2"));
    CHECK(same_version(" V1.2 ", "v1.2"));
    CHECK(!same_version("v1.2", "v1.3"));

    ModSource s;
    s.repo = "o/r";
    CHECK(!update_available(s)); // nothing checked yet
    s.known = "v1.0";
    s.latest = "1.0";
    CHECK(!update_available(s));
    s.latest = "v1.1";
    CHECK(update_available(s));

    CHECK(source_key(ModKind::Dll, "MyMod") == "d:mymod");
    CHECK(source_key(ModKind::Files, "MyMod") == "f:mymod");

    const fs::path dir = fresh_dir(L"updates");
    Sources a;
    a["d:mymod"] = ModSource { "o/r", "v1.0", "v1.1", 1234567 };
    CHECK(save_sources(dir / L"sources.txt", a));
    const Sources b = load_sources(dir / L"sources.txt");
    CHECK(b.size() == 1 && b.at("d:mymod").repo == "o/r" && b.at("d:mymod").latest == "v1.1" && b.at("d:mymod").checked == 1234567);
    CHECK(load_sources(dir / L"missing.txt").empty());
}
