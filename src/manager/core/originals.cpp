#include "manager/core/originals.h"

#include "manager/lang.h"
#include "manager/core/coop_update.h"
#include "manager/core/package.h"
#include "manager/core/regulation.h"

#include <bcrypt.h>

#include <algorithm>
#include <fstream>
#include <mutex>

namespace mgr {

namespace {

struct Known {
    std::string version;
    uintmax_t size;
    std::string sha256;
};
// Every version of the file so far, as "ER Regulation Archive" has them; the last one is what Steam installs.
std::vector<Known> g_known {
    { "10000092", 1707376, "899b37635bb917983e40adcef9a56b53beef2d67a9839d40af6c5f91cb85a7dd" },
    { "10100175", 1786240, "5161ef6ce7c5eb7152df9e2ebf911c46e4fea411ceb376da6e57bba5b7c6ce4c" },
    { "10110023", 1808816, "97285f72a566273a1cf320e80913689e02afdfc00df642d3e71274e0328ee9f8" },
    { "10200202", 1809488, "67b3ed8fcb7f06503d9c92ae5da98def227a8998e7225ccd8a142becfaa384c9" },
    { "10210038", 1811088, "e1e68d560ccbfd10a7cc223203de9bf44c61a398e033b7d6b562a5a1c83d0ef2" },
    { "10301000", 1823632, "1b695f8d577e85d11ad14d5025457593288518093ca602fb1e410fdb3f5a395b" },
    { "10310059", 1829216, "29d575cdd7a527acf73743ce6bb08c166ab773a6b06dc5a6762cbda8a1f82200" },
    { "10320064", 1829232, "4db5370078068df888224eba876c6ded3b0ced000915575f243752794dd310e6" },
    { "10330078", 1829232, "3e453a68564b547581f12a806e760d9b2ffe9e78680f5ec3b1a90e05d0478c21" },
    { "10401000", 1831040, "90b05c2a1d11923739884d1d0eb530a42fff672490f99bcbc6973dad2cadea37" },
    { "10410090", 1831120, "d78c0c45ec0c6ee7855ea8c88ee53d68ea877b4717680244d497626e4503c6e6" },
    { "10420097", 1831120, "8fa68e50bf4867a245ae2aca554aecee87fad954c3636e2e7636a64cf99d0758" },
    { "10501000", 1831600, "195977f9903fe4f234cc44cce17748f61a35fd5eba4ce18a09b48c74712fe2f2" },
    { "10601000", 1834080, "5f75731eb082d83b6b5399b89de467498436aa86da35838e75c205ed63421bd2" },
    { "10701000", 1838496, "1cbda8f172b82a0de41dcf49cf3a759a146b782d79a96836d7d2bbf4727a8589" },
    { "10710188", 1838496, "4637f99abf03bcd9951b155977dc1eeaa6032ebecb046f4c5d145514e83b129f" },
    { "10801000", 1844112, "e0395ce60df8771157756cbb2ac4e162efcebf987e7c5dacc3311d769e564e08" },
    { "10811000", 1844112, "27fb1c5664d180aecdf717500087c3d098e75ab5701260808477e4634b8f8b1c" },
    { "10901000", 1852464, "d66fa7a7d46ffc0d930a144c97d8b96acd7116979e66a9b5c8e6fb872d803dce" },
    { "10911000", 1852608, "84f09460173940a19f8ce32297e144324626098ed73d15103a8d2f05fc36de59" },
    { "11001000", 1859440, "8dbae955c61260ba293d739153fef216415b47019db557bafa8682e1d8211233" },
    { "11101000", 1991088, "cacd1df06817c7a9e7eceaf66d80c2500229672eac120c3f7cd374d8d4eec2ae" },
    { "11201000", 1998528, "f855a30c2caa26c6f99dfb0365c7004754e1b1cf73c520c957f6c309092d405e" },
    { "11210015", 2006960, "80192a8f90b5feb91761496517053a7a164c16a75e4ff44b5c4f3c84911b561a" },
    { "11220021", 2006960, "53702b3dd1f90bc2f1b99445852f794463c01aaca8b9c39f5334bba52adeea29" },
    { "11240023", 2001488, "c773c44563f8233fa54eb31fae131dc12014dc4f5b1837ac42ec22712289d697" },
    { "11310027", 2025152, "b96554cb62776f995456bf9eb9dfc7ec58bcdf3ba256246c022fdf5857b0cf8a" },
    { "11320031", 2019824, "f38d71f470bf5e7e5f4d75c6ae35fee83ced9a9555e33cdddfa644301fe7ac15" },
    { "11410033", 2036288, "5a573651cf5e6995b0b662f5f30ed4a45eff902952269d020866162371773eba" },
    { "11501000", 2036272, "226852f2e52bf9f2b8281259c9907d0359a46bce95d72177fd7f66b0820f9530" },
    { "11601000", 2036272, "c2af61b9d1ad1c895eea762725ff455218f53c142bcadea69cf53c825221a976" },
    { "11611000", 2036272, "7b6d07c357b639c902d48403ffe3612db35e0cf8d6fcc82d3fb24ea6eb6cf30a" },
    { "11701000", 2045728, "fb4afd25e70effc9f9523d3aba89b1fb3e08b0800d8efb9a535cab038c5e8bbd" },
    { "11711000", 2045728, "766521f9508de3a3532df61c45a1c2d93340f1ff7ed8306ab20df761712ca2ab" },
    { "11730034", 2045728, "b8cdab84c0772f66811fdc5176a381877ca6657b37d420cc2c1562a90d63870e" },
};
// An archive with this many of them is the archive: a version newer than the list is taken from it too.
constexpr size_t k_trusted = 3;

const Known* known(const std::string& version)
{
    const auto it = std::find_if(g_known.begin(), g_known.end(), [&](const Known& k) { return version == k.version; });
    return it == g_known.end() ? nullptr : &*it;
}

// Which version's original a file is; "" when it is none of those.
std::string original_version(const fs::path& file)
{
    std::error_code ec;
    const uintmax_t size = fs::file_size(file, ec);
    if (ec || std::none_of(g_known.begin(), g_known.end(), [&](const Known& k) { return k.size == size; })) {
        return {};
    }
    const std::string sha = sha256_file(file);
    const auto it = std::find_if(g_known.begin(), g_known.end(), [&](const Known& k) { return sha == k.sha256; });
    return it == g_known.end() ? std::string() : it->version;
}

std::string stamp(const fs::path& file) // "" when it is not there
{
    std::error_code ec;
    const uintmax_t size = fs::file_size(file, ec);
    const auto time = fs::last_write_time(file, ec);
    return ec ? std::string() : std::to_string(size) + "," + std::to_string(time.time_since_epoch().count());
}

fs::path place(const fs::path& store, const std::string& version) { return store / wide(version + ".bin"); }

bool copy_in(const fs::path& store, const fs::path& file, const std::string& version)
{
    std::error_code ec;
    fs::create_directories(store, ec);
    const fs::path to = place(store, version), fresh = fs::path(to) += L".new";
    fs::copy_file(file, fresh, fs::copy_options::overwrite_existing, ec);
    if (!ec) {
        fs::rename(fresh, to, ec);
    }
    if (ec) {
        std::error_code e;
        fs::remove(fresh, e);
    }
    return !ec;
}

// Steam's manifests (one per version of the game it installed) hold the SHA-1 of every file.
bool shipped(const fs::path& file, const fs::path& depots)
{
    const auto read = [](const fs::path& f) {
        std::ifstream in(f, std::ios::binary);
        return std::string((std::istreambuf_iterator<char>(in)), {});
    };
    const std::string data = read(file);
    std::string sha(20, '\0');
    if (data.empty() || BCryptHash(BCRYPT_SHA1_ALG_HANDLE, nullptr, 0, (PUCHAR)data.data(), (ULONG)data.size(), (PUCHAR)sha.data(), (ULONG)sha.size()) < 0) {
        return false;
    }
    std::error_code ec;
    for (fs::directory_iterator it(depots, ec), end; !ec && it != end; it.increment(ec)) {
        const std::wstring name = lower(it->path().filename());
        std::error_code e;
        if (name.starts_with(L"124562") && name.ends_with(L".manifest") && it->file_size(e) < (64u << 20) && !e && read(it->path()).find(sha) != std::string::npos) {
            return true;
        }
    }
    return false;
}

} // namespace

void originals_test_known(const std::string& version, uintmax_t size, const std::string& sha256) { g_known.push_back({ version, size, sha256 }); }

std::string data_version(const fs::path& file)
{
    static std::mutex m;
    static std::map<fs::path, std::pair<std::string, std::string>> seen; // stamp, version
    const std::string now = stamp(file);
    if (now.empty()) {
        return {};
    }
    std::lock_guard lock(m);
    auto& [was, version] = seen[file];
    if (was != now) {
        version = regulation_version(file);
        was = now;
    }
    return version;
}

fs::path find_original(const fs::path& store, const std::string& version)
{
    // The version comes out of a mod's file: only digits may become part of a path.
    if (store.empty() || data_version_name(version) == "?") {
        return {};
    }
    std::error_code ec;
    const fs::path file = place(store, version);
    return fs::is_regular_file(file, ec) ? file : fs::path();
}

fs::path steam_depots()
{
    const auto steam = steam_dir();
    return steam ? *steam / L"depotcache" : fs::path();
}

GameData keep_original(const fs::path& store, const fs::path& file, const fs::path& depots)
{
    static std::mutex m;
    static std::map<fs::path, std::pair<std::string, GameData>> seen; // stamp, answer
    const std::string now = stamp(file);
    std::lock_guard lock(m);
    auto& [was, answer] = seen[file];
    if (now.empty() || was != now) {
        const std::string version = now.empty() ? std::string() : data_version(file);
        answer = version.empty() ? GameData::Unknown
            : known(version)     ? (original_version(file) == version ? GameData::Original : GameData::Changed)
            : shipped(file, depots) ? GameData::Original : GameData::Unknown;
        was = now;
    }
    if (answer == GameData::Original && !store.empty() && find_original(store, data_version(file)).empty()) {
        copy_in(store, file, data_version(file));
    }
    return answer;
}

std::vector<fs::path> originals_in(const fs::path& dir)
{
    std::vector<fs::path> proven, others;
    std::error_code ec;
    for (fs::recursive_directory_iterator it(dir, ec), end; !ec && it != end; it.increment(ec)) {
        std::error_code e;
        if (!it->is_regular_file(e) || is_note(it->path())) {
            continue;
        }
        if (lower(it->path().extension()) != L".bin") {
            return {};
        }
        (original_version(it->path()).empty() ? others : proven).push_back(it->path());
    }
    for (const fs::path& f : others) { // in the archive each is in a folder that says its version: "1.17.3 (11730034)"
        const std::string version = regulation_version(f);
        if (ec || proven.size() < k_trusted || version.empty() || known(version) || u8(f.parent_path().filename().native()).find(version) == std::string::npos) {
            return {};
        }
    }
    proven.insert(proven.end(), others.begin(), others.end());
    return proven;
}

OriginalsAdded add_originals(const fs::path& store, const std::vector<fs::path>& files)
{
    OriginalsAdded out;
    for (const fs::path& f : files) {
        const std::string version = regulation_version(f);
        if (!find_original(store, version).empty()) {
            ++out.known;
        } else if (!version.empty() && copy_in(store, f, version)) {
            ++out.added;
        } else {
            out.error = tx("Orijinal dosyalar kopyalanamadı; diskte yer kalmamış olabilir.", "The original files could not be copied; the disk may be full.");
            break;
        }
    }
    return out;
}

OriginalsAdded add_originals(const fs::path& store, const fs::path& picked)
{
    OriginalsAdded out;
    std::error_code ec;
    fs::path dir = picked, temp;
    if (!fs::is_directory(picked, ec)) {
        temp = dir = new_install_temp();
        fs::create_directories(dir, ec);
        if (lower(picked.extension()) == L".bin") {
            fs::copy_file(picked, dir / L"regulation.bin", ec);
        } else if (!extract_archive(picked, dir)) {
            ec = std::make_error_code(std::errc::io_error);
        }
    }
    if (ec) {
        out.error = tx("Dosya açılamadı.", "The file could not be opened.");
    } else if (const auto files = originals_in(dir); files.empty()) {
        out.error = tx("Bunda oyunun orijinal dosyaları yok. Nexus'taki \"ER Regulation Archive\" dosyasını seç.",
            "This does not hold the game's original files. Choose the \"ER Regulation Archive\" you downloaded from Nexus.");
    } else {
        out = add_originals(store, files);
    }
    if (!temp.empty()) {
        fs::remove_all(temp, ec);
    }
    return out;
}

} // namespace mgr
