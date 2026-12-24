#pragma once
// A small JSON reader for the answers of nexusmods.com. Looking something up always gives a value: a null one when it is missing.
#include <optional>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace mgr {

struct Json {
    enum class Type { Null, True, False, Number, Text, List, Object };
    Type type = Type::Null;
    std::string text; // of a Text (UTF-8); a Number as it was written
    std::vector<Json> items;                            // of a List
    std::vector<std::pair<std::string, Json>> members;  // of an Object

    const Json& operator[](std::string_view name) const; // an Object's member
    long long number() const;                            // of a Number, or of a Text that holds one ("4333"); else 0
};
std::optional<Json> parse_json(std::string_view text); // nullopt: not JSON, or nested too deep

} // namespace mgr
