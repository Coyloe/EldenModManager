#include "manager/core/game_archive.h"

#include "manager/lang.h"

#include <bcrypt.h>
#include <wincrypt.h>

#include <algorithm>
#include <cstring>
#include <fstream>
#include <map>
#include <string_view>

namespace {

constexpr uint64_t k_max_file = 256u << 20;   // the largest text file is under 1 MB
constexpr uintmax_t k_max_index = 64u << 20;  // the largest index is 7 MB
constexpr uintmax_t k_max_exe = 512u << 20;

template <class T> bool get(mdl::View in, uint64_t off, T& out)
{
    if (off > in.size() || in.size() - off < sizeof(T)) {
        return false;
    }
    std::memcpy(&out, in.data() + off, sizeof(T));
    return true;
}

std::optional<mdl::Bytes> whole_file(const fs::path& file, uintmax_t limit)
{
    std::error_code ec;
    const uintmax_t size = fs::file_size(file, ec);
    std::ifstream in(file, std::ios::binary);
    if (ec || !in || size > limit) {
        return std::nullopt;
    }
    mdl::Bytes data((size_t)size);
    if (!in.read((char*)data.data(), data.size())) {
        return std::nullopt;
    }
    return data;
}

// One tag of DER with its contents; at moves past it.
std::optional<mdl::View> der(mdl::View in, size_t& at, uint8_t tag)
{
    if (at + 2 > in.size() || in[at] != tag) {
        return std::nullopt;
    }
    size_t size = in[at + 1];
    at += 2;
    if (size & 0x80) {
        size_t bytes = size & 0x7f;
        size = 0;
        if (bytes > 4 || bytes > in.size() - at) {
            return std::nullopt;
        }
        while (bytes--) {
            size = size << 8 | in[at++];
        }
    }
    if (size > in.size() - at) {
        return std::nullopt;
    }
    const mdl::View out = in.subspan(at, size);
    at += size;
    return out;
}

struct RsaKey {
    mdl::Bytes modulus, exponent; // big-endian, no leading zeros
};

std::optional<RsaKey> parse_pem(std::string_view body)
{
    DWORD size = 0;
    if (!CryptStringToBinaryA(body.data(), (DWORD)body.size(), CRYPT_STRING_BASE64, nullptr, &size, nullptr, nullptr)) {
        return std::nullopt;
    }
    mdl::Bytes raw(size);
    if (!CryptStringToBinaryA(body.data(), (DWORD)body.size(), CRYPT_STRING_BASE64, raw.data(), &size, nullptr, nullptr)) {
        return std::nullopt;
    }
    size_t at = 0, in = 0;
    const auto seq = der(mdl::View(raw).first(size), at, 0x30);
    const auto n = seq ? der(*seq, in, 0x02) : std::nullopt;
    const auto e = n ? der(*seq, in, 0x02) : std::nullopt;
    if (!e) {
        return std::nullopt;
    }
    const auto trimmed = [](mdl::View v) {
        while (!v.empty() && !v[0]) {
            v = v.subspan(1);
        }
        return mdl::Bytes(v.begin(), v.end());
    };
    RsaKey key { trimmed(*n), trimmed(*e) };
    if (key.modulus.size() < 128 || key.modulus.size() > 512 || key.exponent.empty() || key.exponent.size() > 8) {
        return std::nullopt;
    }
    return key;
}

std::vector<RsaKey> keys_in(mdl::View exe)
{
    std::vector<RsaKey> keys;
    const std::string_view text((const char*)exe.data(), exe.size()), begin = "-----BEGIN RSA PUBLIC KEY-----", end = "-----END RSA";
    for (size_t at = 0; keys.size() < 32 && (at = text.find(begin, at)) != std::string_view::npos;) {
        at += begin.size();
        const size_t stop = text.substr(at, 2048).find(end);
        if (stop == std::string_view::npos) {
            continue;
        }
        if (auto key = parse_pem(text.substr(at, stop))) {
            keys.push_back(std::move(*key));
        }
    }
    return keys;
}

// The index is a run of blocks "encrypted" with the private key: the public one opens them. A block's first byte is 0.
class RsaOpener {
public:
    explicit RsaOpener(const RsaKey& k) : size_(k.modulus.size())
    {
        BCRYPT_RSAKEY_BLOB head { BCRYPT_RSAPUBLIC_MAGIC, (ULONG)(size_ * 8), (ULONG)k.exponent.size(), (ULONG)size_, 0, 0 };
        mdl::Bytes blob((const uint8_t*)&head, (const uint8_t*)(&head + 1));
        blob.insert(blob.end(), k.exponent.begin(), k.exponent.end());
        blob.insert(blob.end(), k.modulus.begin(), k.modulus.end());
        if (BCryptOpenAlgorithmProvider(&alg_, BCRYPT_RSA_ALGORITHM, nullptr, 0) < 0 ||
            BCryptImportKeyPair(alg_, nullptr, BCRYPT_RSAPUBLIC_BLOB, &key_, blob.data(), (ULONG)blob.size(), 0) < 0) {
            key_ = nullptr;
        }
    }
    ~RsaOpener()
    {
        if (key_) {
            BCryptDestroyKey(key_);
        }
        if (alg_) {
            BCryptCloseAlgorithmProvider(alg_, 0);
        }
    }
    RsaOpener(const RsaOpener&) = delete;
    RsaOpener& operator=(const RsaOpener&) = delete;

    std::optional<mdl::Bytes> open(mdl::View data) const
    {
        if (!key_ || data.empty() || data.size() % size_) {
            return std::nullopt;
        }
        mdl::Bytes out, block(size_);
        out.reserve(data.size());
        for (size_t at = 0; at < data.size(); at += size_) {
            ULONG done = 0;
            if (BCryptEncrypt(key_, (PUCHAR)data.data() + at, (ULONG)size_, nullptr, nullptr, 0, block.data(), (ULONG)size_, &done, BCRYPT_PAD_NONE) < 0 ||
                done != size_ || block[0] || (!at && std::memcmp(block.data() + 1, "BHD5", 4) != 0)) {
                return std::nullopt; // another archive's key: seen on the first block
            }
            out.insert(out.end(), block.begin() + 1, block.end());
        }
        return out;
    }

private:
    size_t size_;
    BCRYPT_ALG_HANDLE alg_ = nullptr;
    BCRYPT_KEY_HANDLE key_ = nullptr;
};

bool aes_ecb_open(const uint8_t* key16, uint8_t* data, size_t size)
{
    BCRYPT_ALG_HANDLE alg = nullptr;
    BCRYPT_KEY_HANDLE key = nullptr;
    ULONG done = 0;
    const bool ok = BCryptOpenAlgorithmProvider(&alg, BCRYPT_AES_ALGORITHM, nullptr, 0) >= 0 &&
        BCryptSetProperty(alg, BCRYPT_CHAINING_MODE, (PUCHAR)BCRYPT_CHAIN_MODE_ECB, sizeof(BCRYPT_CHAIN_MODE_ECB), 0) >= 0 &&
        BCryptGenerateSymmetricKey(alg, &key, nullptr, 0, (PUCHAR)key16, 16, 0) >= 0 &&
        BCryptDecrypt(key, data, (ULONG)size, nullptr, nullptr, 0, data, (ULONG)size, &done, 0) >= 0 && done == size;
    if (key) {
        BCryptDestroyKey(key);
    }
    if (alg) {
        BCryptCloseAlgorithmProvider(alg, 0);
    }
    return ok;
}

uint64_t path_hash(const std::string& path)
{
    uint64_t h = 0;
    for (const char c : path) {
        h = h * 0x85 + (uint8_t)(c == '\\' ? '/' : c >= 'A' && c <= 'Z' ? c + 32 : c);
    }
    return h;
}

struct Entry {
    int32_t padded, unpadded;
    int64_t offset, sha, aes;
};

std::optional<Entry> find_entry(mdl::View bhd, uint64_t hash)
{
    int32_t buckets = 0, at = 0;
    if (!get(bhd, 16, buckets) || !get(bhd, 20, at) || buckets <= 0 || at < 0) {
        return std::nullopt;
    }
    const uint64_t bucket = (uint64_t)at + hash % (uint64_t)buckets * 8;
    int32_t count = 0, first = 0;
    if (!get(bhd, bucket, count) || !get(bhd, bucket + 4, first) || count < 0 || first < 0) {
        return std::nullopt;
    }
    for (int32_t i = 0; i < count; ++i) {
        const uint64_t p = (uint64_t)first + (uint64_t)i * 40;
        uint64_t h = 0;
        Entry e {};
        if (!get(bhd, p, h)) {
            return std::nullopt;
        }
        if (h == hash && get(bhd, p + 8, e.padded) && get(bhd, p + 12, e.unpadded) && get(bhd, p + 16, e.offset) && get(bhd, p + 24, e.sha) &&
            get(bhd, p + 32, e.aes)) {
            return e;
        }
    }
    return std::nullopt;
}

} // namespace

struct GameArchive::State {
    fs::path dir;
    bool keys_read = false;
    std::vector<RsaKey> keys;
    std::map<std::wstring, std::optional<mdl::Bytes>> indexes; // archive -> its opened index

    const std::optional<mdl::Bytes>& index(const std::wstring& name)
    {
        const auto [it, fresh] = indexes.emplace(name, std::nullopt);
        if (fresh) {
            if (const auto raw = whole_file(dir / (name + L".bhd"), k_max_index)) {
                for (const RsaKey& k : keys) {
                    if (raw->size() % k.modulus.size() == 0 && (it->second = RsaOpener(k).open(*raw))) {
                        break;
                    }
                }
            }
        }
        return it->second;
    }
};

GameArchive::GameArchive(fs::path game_dir) : state_(std::make_unique<State>())
{
    state_->dir = std::move(game_dir);
}

GameArchive::~GameArchive() = default;

std::optional<mdl::Bytes> GameArchive::read(const std::string& path, std::string& error)
{
    State& s = *state_;
    if (!s.keys_read) {
        s.keys_read = true;
        if (const auto exe = whole_file(s.dir / L"eldenring.exe", k_max_exe)) {
            s.keys = keys_in(*exe);
        }
    }
    const uint64_t hash = path_hash(path);
    bool any = false;
    for (const wchar_t* name : { L"Data0", L"DLC", L"Data1", L"Data2", L"Data3" }) { // the texts are in Data0
        const auto& bhd = s.index(name);
        if (!bhd) {
            continue;
        }
        any = true;
        const auto e = find_entry(*bhd, hash);
        if (!e) {
            continue;
        }
        const auto damaged = [&] {
            error = tx("Oyunun paketli dosyası okunamadı.", "The game's packed file could not be read.");
            return std::nullopt;
        };
        if (e->padded <= 0 || (uint64_t)e->padded > k_max_file || e->unpadded < 0 || e->unpadded > e->padded || e->offset < 0) {
            return damaged();
        }
        mdl::Bytes data((size_t)e->padded);
        std::ifstream in(s.dir / (std::wstring(name) + L".bdt"), std::ios::binary);
        if (!in.seekg(e->offset) || !in.read((char*)data.data(), data.size())) {
            return damaged();
        }
        if (e->aes) {
            int32_t ranges = 0;
            if (e->aes < 0 || !get(*bhd, (uint64_t)e->aes + 16, ranges) || ranges < 0) {
                return damaged();
            }
            for (int32_t i = 0; i < ranges; ++i) {
                int64_t from = 0, to = 0;
                const uint64_t p = (uint64_t)e->aes + 20 + (uint64_t)i * 16;
                if (!get(*bhd, p, from) || !get(*bhd, p + 8, to)) {
                    return damaged();
                }
                if (from == -1 || to == -1 || from == to) {
                    continue;
                }
                if (from < 0 || to < from || to > (int64_t)data.size() || (to - from) % 16 || !aes_ecb_open(bhd->data() + e->aes, data.data() + from, (size_t)(to - from))) {
                    return damaged();
                }
            }
        }
        if (e->unpadded) {
            data.resize((size_t)e->unpadded);
        }
        return data;
    }
    error = any ? tx("Dosya oyunun paketli verilerinde bulunamadı.", "The file was not found in the game's packed data.")
                : tx("Oyunun paketli verileri açılamadı.", "The game's packed data could not be opened.");
    return std::nullopt;
}
