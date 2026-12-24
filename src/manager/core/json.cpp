#include "manager/core/json.h"

#include "loader.h"

#include <algorithm>
#include <charconv>

namespace mgr {

const Json& Json::operator[](std::string_view name) const
{
    static const Json none;
    for (const auto& [key, value] : members) {
        if (key == name) {
            return value;
        }
    }
    return none;
}

long long Json::number() const
{
    long long v = 0;
    if (type == Type::Number || type == Type::Text) {
        std::from_chars(text.data(), text.data() + text.size(), v);
    }
    return v;
}

namespace {

struct Reader {
    std::string_view s;
    size_t at = 0;

    char next()
    {
        at = std::min(s.find_first_not_of(" \t\r\n", at), s.size());
        return at < s.size() ? s[at] : '\0';
    }

    bool word(std::string_view w)
    {
        const bool same = s.substr(at, w.size()) == w;
        at += same ? w.size() : 0;
        return same;
    }

    bool string(std::string& out)
    {
        std::wstring wide_text; // \u gives UTF-16, in pairs for some letters
        std::string raw;
        const auto flush = [&] { wide_text += wide(raw), raw.clear(); };
        for (++at; at < s.size(); ++at) {
            char c = s[at];
            if (c == '"') {
                ++at;
                flush();
                out = u8(wide_text);
                return true;
            }
            if (c != '\\') {
                raw += c;
                continue;
            }
            if (++at >= s.size()) {
                return false;
            }
            c = s[at];
            if (c == 'u') {
                unsigned code = 0;
                const char* const digits = s.data() + at + 1;
                if (at + 4 >= s.size() || std::from_chars(digits, digits + 4, code, 16).ptr != digits + 4) {
                    return false;
                }
                flush();
                wide_text += (wchar_t)code;
                at += 4;
            } else {
                raw += c == 'n' ? '\n' : c == 't' ? '\t' : c == 'r' ? '\r' : c == 'b' || c == 'f' ? ' ' : c;
            }
        }
        return false;
    }

    bool value(Json& out, int depth)
    {
        const char c = next();
        if (depth > 60) {
            return false;
        }
        if (c == '"') {
            out.type = Json::Type::Text;
            return string(out.text);
        }
        if (c == '{' || c == '[') {
            const bool object = c == '{';
            const char end = object ? '}' : ']';
            out.type = object ? Json::Type::Object : Json::Type::List;
            ++at;
            if (next() == end) {
                return ++at, true;
            }
            for (;;) {
                Json* into = nullptr;
                if (object) {
                    std::string name;
                    if (next() != '"' || !string(name) || next() != ':') {
                        return false;
                    }
                    ++at;
                    into = &out.members.emplace_back(std::move(name), Json {}).second;
                } else {
                    into = &out.items.emplace_back();
                }
                if (!value(*into, depth + 1)) {
                    return false;
                }
                const char after = next();
                ++at;
                if (after == end) {
                    return true;
                }
                if (after != ',') {
                    return false;
                }
            }
        }
        if (c == 't' || c == 'f' || c == 'n') {
            out.type = c == 't' ? Json::Type::True : c == 'f' ? Json::Type::False : Json::Type::Null;
            return word(c == 't' ? "true" : c == 'f' ? "false" : "null");
        }
        const size_t end = std::min(s.find_first_not_of("+-.eE0123456789", at), s.size());
        out.type = Json::Type::Number;
        out.text = s.substr(at, end - at);
        at = end;
        return !out.text.empty();
    }
};

} // namespace

std::optional<Json> parse_json(std::string_view text)
{
    Reader r { text };
    Json out;
    if (!r.value(out, 0) || r.next() != '\0' || r.at != text.size()) {
        return std::nullopt;
    }
    return out;
}

} // namespace mgr
