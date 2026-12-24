#include "manager/core/disk.h"

#include "manager/lang.h"

#include <algorithm>
#include <cstdio>

namespace mgr {

namespace fs = std::filesystem;

std::string size_text(uint64_t bytes)
{
    char buf[32];
    if (bytes >= 1u << 30) {
        snprintf(buf, sizeof(buf), "%.2f GB", bytes / 1073741824.0);
    } else if (bytes >= 1u << 20) {
        snprintf(buf, sizeof(buf), "%.1f MB", bytes / 1048576.0);
    } else {
        snprintf(buf, sizeof(buf), "%.0f KB", bytes / 1024.0);
    }
    return buf;
}

uint64_t on_disk(uint64_t bytes)
{
    constexpr uint64_t k_block = 4096; // what Windows formats nearly every drive with
    return bytes / k_block * k_block + (bytes % k_block ? k_block : 0);
}

uint64_t size_on_disk(const fs::path& p)
{
    std::error_code ec;
    if (!fs::is_directory(p, ec)) {
        const uint64_t size = fs::file_size(p, ec);
        return ec ? 0 : on_disk(size);
    }
    uint64_t sum = 0;
    for (fs::recursive_directory_iterator it(p, ec), end; !ec && it != end; it.increment(ec)) {
        std::error_code e2;
        const uint64_t size = it->is_regular_file(e2) ? it->file_size(e2) : 0;
        sum += e2 ? 0 : on_disk(size);
    }
    return sum;
}

// The nearest folder above that is there already.
static fs::path existing(fs::path p)
{
    std::error_code ec;
    while (!p.empty() && !fs::is_directory(p, ec) && p != p.parent_path()) {
        p = p.parent_path();
    }
    return p;
}

static std::wstring drive_of(const fs::path& p)
{
    wchar_t root[MAX_PATH] {};
    return GetVolumePathNameW(existing(p).c_str(), root, MAX_PATH) ? root : L"";
}

std::optional<uint64_t> free_space(const fs::path& where)
{
    ULARGE_INTEGER mine {};
    return GetDiskFreeSpaceExW(existing(where).c_str(), &mine, nullptr, nullptr) ? std::optional<uint64_t>(mine.QuadPart) : std::nullopt;
}

bool same_drive(const fs::path& a, const fs::path& b)
{
    const std::wstring drive = drive_of(a);
    return !drive.empty() && _wcsicmp(drive.c_str(), drive_of(b).c_str()) == 0;
}

std::string space_error(const fs::path& where, uint64_t need, bool sure)
{
    constexpr uint64_t k_spare = 8u << 20; // for folders and the disk's own lists
    const auto free = free_space(where);
    if (!need || !free || *free >= need + k_spare) {
        return "";
    }
    std::string drive = u8(drive_of(where));
    while (!drive.empty() && (drive.back() == '\\' || drive.back() == ':')) {
        drive.pop_back();
    }
    return drive + (sure ? tx(": sürücüsünde yeterli yer yok. Gereken: ", ": has too little free space. Needed: ") : tx(": sürücüsünde yer yetmeyebilir. Gereken: yaklaşık ", ": may have too little free space. Needed: about "))
        + size_text(need + k_spare) + tx(", boş: ", ", free: ") + size_text(*free) + ".";
}

std::string download_space_error(const fs::path& temp, const fs::path& game, uint64_t size, uint64_t have, bool& sure)
{
    have = std::min(have, size);
    std::string error = space_error(temp, 2 * size - have);
    sure = !error.empty();
    if (error.empty()) {
        error = same_drive(temp, game) ? space_error(temp, 3 * size - have, false) : space_error(game, size, false);
    }
    return error;
}

} // namespace mgr
