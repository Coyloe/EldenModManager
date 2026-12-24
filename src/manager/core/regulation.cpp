#include "manager/core/regulation.h"

#include "manager/lang.h"

#include <bcrypt.h>
#include <zstd.h>

#include <algorithm>
#include <cstring>
#include <fstream>

namespace {

// The game's own key, the same one every modding tool uses.
constexpr uint8_t k_key[32] = { 0x99, 0xBF, 0xFC, 0x36, 0x6A, 0x6B, 0xC8, 0xC6, 0xF5, 0x82, 0x7D, 0x09, 0x36, 0x02, 0xD6, 0x76,
    0xC4, 0x28, 0x92, 0xA0, 0x1C, 0x20, 0x7F, 0xB0, 0x24, 0xD3, 0xAF, 0x4E, 0x49, 0x3F, 0xEF, 0x99 };
constexpr size_t k_header = 0x4c;
constexpr uintmax_t k_max_file = 64u << 20; // the game's is 2 MB; large overhauls stay under 8 MB
constexpr int k_window_log = 16;
constexpr uint32_t k_max_unpacked = 512u << 20; // the game's is 52 MB
constexpr int k_level = 15;                 // the game's file says 21; 15 is many times faster and a few percent larger

bool aes_cbc(bool encrypt, const uint8_t* iv, const uint8_t* in, size_t size, uint8_t* out)
{
    BCRYPT_ALG_HANDLE alg = nullptr;
    BCRYPT_KEY_HANDLE key = nullptr;
    uint8_t chain[16]; // CNG overwrites the IV it is given
    std::memcpy(chain, iv, sizeof(chain));
    ULONG done = 0;
    bool ok = BCryptOpenAlgorithmProvider(&alg, BCRYPT_AES_ALGORITHM, nullptr, 0) >= 0 &&
        BCryptSetProperty(alg, BCRYPT_CHAINING_MODE, (PUCHAR)BCRYPT_CHAIN_MODE_CBC, sizeof(BCRYPT_CHAIN_MODE_CBC), 0) >= 0 &&
        BCryptGenerateSymmetricKey(alg, &key, nullptr, 0, (PUCHAR)k_key, sizeof(k_key), 0) >= 0;
    ok = ok && (encrypt ? BCryptEncrypt : BCryptDecrypt)(key, (PUCHAR)in, (ULONG)size, nullptr, chain, sizeof(chain), out, (ULONG)size, &done, 0) >= 0 &&
        done == size;
    if (key) {
        BCryptDestroyKey(key);
    }
    if (alg) {
        BCryptCloseAlgorithmProvider(alg, 0);
    }
    return ok;
}

bool is_version(const std::string& s)
{
    return s.size() == 8 && std::all_of(s.begin(), s.end(), [](char c) { return c >= '0' && c <= '9'; });
}

void put_be32(mdl::Bytes& b, size_t off, uint32_t v)
{
    v = _byteswap_ulong(v);
    std::memcpy(b.data() + off, &v, sizeof(v));
}

// The window of a zstd frame, from its header (RFC 8878, 3.1.1.1).
int window_log_of(mdl::View frame)
{
    if (frame.size() < 6) {
        return 0;
    }
    if (!(frame[4] & 0x20)) { // no single segment: a window descriptor follows
        return 10 + (frame[5] >> 3);
    }
    const unsigned long long size = ZSTD_getFrameContentSize(frame.data(), frame.size());
    int log = 10;
    while (log < 27 && (1ull << log) < size) {
        ++log;
    }
    return log;
}

} // namespace

std::optional<Regulation> read_regulation(const fs::path& file, std::string& error)
{
    std::error_code ec;
    const uintmax_t size = fs::file_size(file, ec);
    std::ifstream in(file, std::ios::binary);
    if (ec || !in) {
        error = tx("regulation.bin okunamadı.", "regulation.bin could not be read.");
        return std::nullopt;
    }
    const auto damaged = [&] {
        error = tx("Bu dosya bir Elden Ring regulation.bin dosyası değil ya da bozuk.", "This is not an Elden Ring regulation.bin, or it is damaged.");
        return std::nullopt;
    };
    if (size < 16 + k_header || size > k_max_file || size % 16 != 0) {
        return damaged();
    }
    mdl::Bytes raw((size_t)size);
    if (!in.read((char*)raw.data(), raw.size())) {
        return damaged();
    }
    mdl::Bytes plain(raw.size() - 16);
    if (!aes_cbc(false, raw.data(), raw.data() + 16, plain.size(), plain.data())) {
        return damaged();
    }
    // The size the file claims is allocated before unpacking: a damaged one must not ask for gigabytes.
    uint32_t claimed = 0;
    std::memcpy(&claimed, plain.data() + 0x1c, sizeof(claimed));
    if (_byteswap_ulong(claimed) > k_max_unpacked) {
        return damaged();
    }
    auto bnd = mdl::dcx_decompress(plain, {}); // checks the DCX header and its sizes
    // Older mods are DFLT: read them too, so the merge can say which game version they are for.
    const bool zstd = bnd && std::memcmp(plain.data() + 0x28, "ZSTD", 4) == 0;
    if (!bnd || (!zstd && std::memcmp(plain.data() + 0x28, "DFLT", 4) != 0) || bnd->size() < 0x40 || mdl::read_bnd4(*bnd).empty()) {
        return damaged();
    }
    Regulation reg;
    reg.iv.assign(raw.begin(), raw.begin() + 16);
    reg.dcx_header.assign(plain.begin(), plain.begin() + k_header);
    reg.window_log = zstd ? window_log_of(mdl::View(plain).subspan(k_header)) : 0;
    reg.version.assign(bnd->begin() + 0x18, bnd->begin() + 0x20);
    reg.bnd = std::move(*bnd);
    return reg;
}

std::string regulation_version(const fs::path& file)
{
    std::ifstream in(file, std::ios::binary);
    mdl::Bytes raw(16 + k_header + (192u << 10)); // more than the largest first block of zstd (128 KiB)
    in.read((char*)raw.data(), raw.size());
    const size_t got = (size_t)in.gcount();
    if (got < 16 + k_header + 16) {
        return {};
    }
    mdl::Bytes plain((got - 16) / 16 * 16);
    if (!aes_cbc(false, raw.data(), raw.data() + 16, plain.size(), plain.data()) || std::memcmp(plain.data(), "DCX\0", 4) != 0) {
        return {};
    }
    const mdl::View packed = mdl::View(plain).subspan(k_header);
    mdl::Bytes head(0x20);
    if (std::memcmp(plain.data() + 0x28, "DFLT", 4) == 0) {
        head = mdl::inflate_start(packed, head.size()).value_or(mdl::Bytes(head.size()));
    } else if (std::memcmp(plain.data() + 0x28, "ZSTD", 4) == 0) {
        ZSTD_DCtx* ctx = ZSTD_createDCtx();
        ZSTD_inBuffer from { packed.data(), packed.size(), 0 };
        ZSTD_outBuffer to { head.data(), head.size(), 0 };
        while (ctx && to.pos < to.size && from.pos < from.size && !ZSTD_isError(ZSTD_decompressStream(ctx, &to, &from))) {
        }
        ZSTD_freeDCtx(ctx);
    }
    const std::string version(head.begin() + 0x18, head.begin() + 0x20);
    return std::memcmp(head.data(), "BND4", 4) == 0 && is_version(version) ? version : std::string();
}

std::string data_version_name(const std::string& version)
{
    if (!is_version(version)) {
        return "?";
    }
    const std::string name = version.substr(0, 1) + "." + version.substr(1, 2);
    return version[3] == '0' ? name : name + "." + version[3];
}

std::string write_regulation(const fs::path& file, const Regulation& reg)
{
    const std::string failed = tx("regulation.bin yazılamadı.", "regulation.bin could not be written.");
    // Only ZSTD is written; a DFLT header would mislabel the data.
    if (reg.iv.size() != 16 || reg.dcx_header.size() != k_header || reg.bnd.empty() || std::memcmp(reg.dcx_header.data() + 0x28, "ZSTD", 4) != 0) {
        return failed;
    }
    mdl::Bytes plain = reg.dcx_header;
    plain.resize(k_header + ZSTD_compressBound(reg.bnd.size()));
    ZSTD_CCtx* ctx = ZSTD_createCCtx();
    if (!ctx) {
        return failed;
    }
    ZSTD_CCtx_setParameter(ctx, ZSTD_c_compressionLevel, k_level);
    ZSTD_CCtx_setParameter(ctx, ZSTD_c_contentSizeFlag, 0); // the game's frame states a window, not a size
    // A 64 KiB window keeps every block at 64 KiB or less, as in the game's file. With zstd's usual 128 KiB blocks the
    // game dies while loading ("given memory block seems to be improper or freed already"). Modding tools use 16 too.
    ZSTD_CCtx_setParameter(ctx, ZSTD_c_windowLog, k_window_log);
    const size_t packed = ZSTD_compress2(ctx, plain.data() + k_header, plain.size() - k_header, reg.bnd.data(), reg.bnd.size());
    ZSTD_freeCCtx(ctx);
    if (ZSTD_isError(packed)) {
        return failed;
    }
    put_be32(plain, 0x1c, (uint32_t)reg.bnd.size());
    put_be32(plain, 0x20, (uint32_t)packed);
    plain.resize((k_header + packed + 15) / 16 * 16); // zero padding to the AES block, as the game's file has
    mdl::Bytes out(16 + plain.size());
    std::copy(reg.iv.begin(), reg.iv.end(), out.begin());
    if (!aes_cbc(true, reg.iv.data(), plain.data(), plain.size(), out.data() + 16)) {
        return failed;
    }
    const fs::path temp = fs::path(file) += L".new";
    std::error_code ec;
    {
        std::ofstream f(temp, std::ios::binary | std::ios::trunc);
        f.write((const char*)out.data(), out.size());
        if (!f.flush()) {
            fs::remove(temp, ec);
            return failed;
        }
    }
    fs::rename(temp, file, ec);
    if (ec) {
        fs::remove(temp, ec);
        return failed;
    }
    return {};
}
