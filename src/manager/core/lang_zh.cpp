#include "manager/lang.h"

#include <map>
#include <mutex>
#include <string_view>
#include <unordered_map>

namespace lang {

namespace {

struct Entry {
    const char* en;
    const char* zh;
};

constexpr Entry k_texts[] = {
#include "lang_zh.inc"
};

} // namespace

const char* zh(const char* tr, const char* en)
{
    static const auto* const texts = [] {
        auto* m = new std::unordered_map<std::string_view, const char*>;
        m->reserve(std::size(k_texts));
        for (const Entry& e : k_texts) {
            m->emplace(e.en, e.zh);
        }
        return m;
    }();
    if (std::string_view(tr) == "Kayıt") { // "Save" is also what a button does
        return "存档";
    }
    const auto it = texts->find(en);
    return it == texts->end() ? en : it->second;
}

const wchar_t* zh(const wchar_t*, const wchar_t* en)
{
    static std::mutex m;
    static std::map<std::wstring, std::wstring> kept; // what was handed out stays where it is
    std::lock_guard lock(m);
    const auto [it, added] = kept.try_emplace(en);
    if (added) {
        char from[1024];
        wchar_t to[1024];
        it->second = WideCharToMultiByte(CP_UTF8, 0, en, -1, from, sizeof(from), nullptr, nullptr)
                && MultiByteToWideChar(CP_UTF8, 0, zh("", from), -1, to, (int)std::size(to))
            ? to
            : en;
    }
    return it->second.c_str();
}

const std::string& zh_letters()
{
    static const std::string all = [] {
        std::string s = "存档“”";
        for (const Entry& e : k_texts) {
            s += e.zh;
        }
        return s;
    }();
    return all;
}

} // namespace lang
