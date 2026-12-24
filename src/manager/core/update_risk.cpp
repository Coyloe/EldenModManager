#include "manager/core/update_risk.h"

#include "manager/core/merged_mod.h"
#include "manager/core/originals.h"
#include "manager/core/regulation.h"

#include <algorithm>

namespace mgr {

namespace {

std::optional<uint64_t> parse_version(const std::string& text)
{
    unsigned v[4] {};
    char end = 0;
    if (sscanf_s(text.c_str(), "%u.%u.%u.%u%c", &v[0], &v[1], &v[2], &v[3], &end, 1u) != 4) {
        return std::nullopt;
    }
    return (uint64_t)(v[0] & 0xffff) << 48 | (uint64_t)(v[1] & 0xffff) << 32 | (uint64_t)(v[2] & 0xffff) << 16 | (v[3] & 0xffff);
}

} // namespace

std::optional<UpdateRisk> update_risk(const fs::path& game_dir, const std::vector<ModEntry>& mods, const std::string& last, const std::string& now, const fs::path& originals)
{
    const auto from = parse_version(last), to = parse_version(now);
    if (!from || !to || *from == *to) {
        return std::nullopt;
    }
    UpdateRisk risk;
    risk.from = game_version(*from);
    risk.to = game_version(*to);
    if (risk.from == risk.to) { // a build the game shows no difference for: tell them apart
        risk.from = last;
        risk.to = now;
    }
    const std::string data = data_version(game_dir / L"regulation.bin");
    const auto combined = std::any_of(mods.begin(), mods.end(), [](const ModEntry& m) { return m.enabled && is_merged_mod(m); }) ? read_merged_info(game_dir) : std::nullopt;
    std::error_code ec;
    for (const ModEntry& m : mods) {
        if (!m.enabled) {
            continue;
        }
        if (m.kind == ModKind::Dll) {
            risk.dlls.push_back(m.name);
        } else if (!is_merged_mod(m) && fs::is_regular_file(m.path / L"regulation.bin", ec)) { // the merged one is made again at launch
            const std::string own = data_version(m.path / L"regulation.bin");
            const bool carried = combined && !find_original(originals, own).empty()
                && std::any_of(combined->sources.begin(), combined->sources.end(), [&](const auto& s) { return s.first == m.name; });
            if (own.empty() || data.empty() || (own != data && !carried)) {
                risk.regulations.push_back({ m.name, own });
            }
        }
    }
    risk.game_data = data;
    if (risk.dlls.empty() && risk.regulations.empty()) {
        return std::nullopt;
    }
    return risk;
}

} // namespace mgr
