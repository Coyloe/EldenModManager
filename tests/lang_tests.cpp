// The Chinese texts (src/manager/core/lang_zh.inc): every tx("Turkish", "English") of the source must have one, with the
// same number formats and widget ids.
#include "check.h"
#include "manager/lang.h"

#include <regex>
#include <set>

namespace {

std::string unescaped(const std::string& s)
{
    std::string out;
    for (size_t i = 0; i < s.size(); ++i) {
        if (s[i] != '\\' || i + 1 == s.size()) {
            out += s[i];
            continue;
        }
        const char c = s[++i];
        if (c == 'n') {
            out += '\n';
        } else if (c == 'u') { // only in Turkish texts, which nobody looks up
            i += 4;
        } else {
            out += c;
        }
    }
    return out;
}

// The last text of a call that starts after its "(", or "" when that is not written out there.
std::string last_text(const std::string& s, size_t i)
{
    std::string text;
    bool code = false;
    for (int depth = 0; i < s.size(); ++i) {
        const char c = s[i];
        if (c == '"') {
            const size_t from = ++i;
            while (s[i] != '"') {
                i += s[i] == '\\' ? 2 : 1;
            }
            if (!depth) {
                text += s.substr(from, i - from);
            }
        } else if (c == '(' || c == '[' || c == '{') {
            ++depth;
        } else if (c == ')' || c == ']' || c == '}') {
            if (!depth--) {
                return code ? "" : text;
            }
        } else if (c == ',' && !depth) {
            size_t next = i + 1;
            while (isspace((unsigned char)s[next])) {
                ++next;
            }
            if (s[next] != ')') { // Rust allows a comma at the end
                text.clear();
                code = false;
            }
        } else if (!depth && !isspace((unsigned char)c) && !((c == 'L' || c == 'c') && s[i + 1] == '"')) {
            code = true;
        }
    }
    return "";
}

std::set<std::string> english_texts(const fs::path& dir)
{
    std::set<std::string> out;
    for (const auto& e : fs::recursive_directory_iterator(dir)) {
        const std::wstring name = e.path().filename().native(), ext = e.path().extension().native();
        if ((ext != L".cpp" && ext != L".rs") || name == L"ui.rs" || name == L"dll_mods.cpp") { // the loader has no Chinese
            continue;
        }
        std::ifstream in(e.path(), std::ios::binary);
        const std::string s { std::istreambuf_iterator<char>(in), {} };
        for (size_t at = 0; (at = s.find("tx", at)) != std::string::npos; at += 2) {
            const size_t open = at + (s.compare(at, 4, "tx_n") == 0 ? 4 : 2);
            if (s[open] == '(' && (!at || !(isalnum((unsigned char)s[at - 1]) || s[at - 1] == '_' || s[at - 1] == '.'))) {
                out.insert(unescaped(last_text(s, open + 1)));
            }
        }
    }
    out.erase("");
    return out;
}

std::vector<std::string> marks(const std::string& s)
{
    static const std::regex mark("%[0-9.]*(?:zu|[dfsu])|%%|##.*");
    std::vector<std::string> out;
    for (std::sregex_iterator it(s.begin(), s.end(), mark), end; it != end; ++it) {
        out.push_back(it->str());
    }
    return out;
}

} // namespace

void run_lang_tests()
{
    const fs::path root = fs::path(EMM_SOURCE_DIR);
    if (!fs::exists(root / L"src")) {
        return; // built on another PC
    }
    std::set<std::string> texts = english_texts(root / L"src");
    CHECK(texts.size() > 1000);
    texts.merge(english_texts(root / L"ui_rs" / L"src"));

    lang::use("zh");
    CHECK(lang::english && std::string(lang::code()) == "zh");
    for (const std::string& en : texts) {
        const std::string zh = tx("", en.c_str());
        const bool may_match = std::none_of(en.begin(), en.end(), [](unsigned char c) { return isalpha(c); }) || en == "before-copy";
        if ((zh == en && !may_match) || marks(zh) != marks(en)) {
            printf("no Chinese, or another number format: %s\n", en.c_str());
            CHECK(false);
        }
    }
    CHECK(std::string(tx("Kaydet", "Save")) == "保存" && std::string(tx("Kayıt", "Save")) == "存档"); // a button, a file
    CHECK(std::string(tx("", "no such text")) == "no such text");
    CHECK(std::wstring(tx(L"Çıkış", L"Exit")) == L"退出");
    CHECK(std::string(tx_n(1, "", " file", " files")) == tx_n(2, "", " file", " files"));
    lang::use("en");
    CHECK(std::string(tx("Aç", "Open")) == "Open");
    lang::use("something else");
    CHECK(std::string(lang::code()) == "en");
    lang::use("tr");
    CHECK(std::string(tx("Aç", "Open")) == "Aç" && std::string(lang::code()) == "tr");
}
