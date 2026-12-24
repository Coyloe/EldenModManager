#include "manager/core/dcx_write.h"

#include <zstd.h>

#include <algorithm>
#include <atomic>
#include <cstring>
#include <thread>

namespace mdl {

namespace {

constexpr size_t k_header = 0x4c;
constexpr size_t k_piece = 0x40000; // the game unpacks in pieces of 256 KiB
constexpr int k_kraken = 8;
constexpr int k_level = 4; // the game's own files are packed at 6: a tenth smaller, a hundred times slower, unpacked the same way

// The start of Oodle 2.6's options; the rest is copied as the DLL gives it.
struct OodleOptions {
    int32_t verbosity, min_match, seek_chunk_reset, seek_chunk_len;
    int32_t rest[28];
};
using GetDefault = const void*(__stdcall*)(int, int);
using Compress = intptr_t(__stdcall*)(int, const void*, intptr_t, void*, int, const void*, const void*, const void*, void*, intptr_t);

// No piece depends on another one, so they are packed side by side and put in a row.
std::optional<Bytes> pack_pieces(View data, Compress compress, const OodleOptions& options)
{
    std::vector<Bytes> packed((data.size() + k_piece - 1) / k_piece);
    std::atomic<size_t> next = 0;
    std::atomic<bool> ok = true;
    const auto work = [&] {
        try {
            Bytes room(k_piece + 512);
            for (size_t i; ok && (i = next++) < packed.size();) {
                const View piece = data.subspan(i * k_piece, std::min(k_piece, data.size() - i * k_piece));
                const intptr_t n = compress(k_kraken, piece.data(), (intptr_t)piece.size(), room.data(), k_level, &options, nullptr, nullptr, nullptr, 0);
                if (n <= 0 || (size_t)n > room.size()) {
                    ok = false;
                } else {
                    packed[i].assign(room.begin(), room.begin() + n);
                }
            }
        } catch (const std::exception&) { // out of memory
            ok = false;
        }
    };
    std::vector<std::thread> helpers;
    const size_t threads = std::min<size_t>({ packed.size(), std::max(1u, std::thread::hardware_concurrency()), 8 });
    helpers.reserve(threads);
    try {
        while (helpers.size() + 1 < threads) {
            helpers.emplace_back(work);
        }
    } catch (const std::exception&) { // no more threads: the ones there are do it
    }
    work();
    for (std::thread& t : helpers) {
        t.join();
    }
    if (!ok) {
        return std::nullopt;
    }
    size_t size = 0;
    for (const Bytes& p : packed) {
        size += p.size();
    }
    Bytes out;
    out.reserve(size);
    for (const Bytes& p : packed) {
        out.insert(out.end(), p.begin(), p.end());
    }
    return out;
}

std::optional<Bytes> kraken(View data, const fs::path& dll)
{
    const HMODULE h = LoadLibraryExW(dll.c_str(), nullptr, LOAD_LIBRARY_SEARCH_DLL_LOAD_DIR | LOAD_LIBRARY_SEARCH_SYSTEM32);
    const auto defaults = h ? (GetDefault)(void*)GetProcAddress(h, "OodleLZ_CompressOptions_GetDefault") : nullptr;
    const auto compress = h ? (Compress)(void*)GetProcAddress(h, "OodleLZ_Compress") : nullptr;
    std::optional<Bytes> out;
    if (const void* given = defaults && compress ? defaults(k_kraken, k_level) : nullptr) {
        OodleOptions options {};
        std::memcpy(&options, given, offsetof(OodleOptions, rest) + 8 * sizeof(int32_t)); // the 2.6 struct is 12 ints
        options.seek_chunk_reset = 1;
        options.seek_chunk_len = (int32_t)k_piece;
        out = pack_pieces(data, compress, options);
    }
    if (h) {
        FreeLibrary(h);
    }
    return out;
}

} // namespace

std::optional<Bytes> dcx_compress(View header, View data, const fs::path& oodle_dll)
{
    if (header.size() < k_header || data.empty() || data.size() > 0x7fffffff) {
        return std::nullopt;
    }
    std::optional<Bytes> packed;
    if (std::memcmp(header.data() + 0x28, "KRAK", 4) == 0) {
        packed = kraken(data, oodle_dll);
    } else if (std::memcmp(header.data() + 0x28, "ZSTD", 4) == 0) {
        packed.emplace(ZSTD_compressBound(data.size()));
        const size_t n = ZSTD_compress(packed->data(), packed->size(), data.data(), data.size(), 15);
        if (ZSTD_isError(n)) {
            return std::nullopt;
        }
        packed->resize(n);
    }
    if (!packed) {
        return std::nullopt;
    }
    Bytes out(header.begin(), header.begin() + k_header);
    const auto put = [&](size_t off, uint32_t v) {
        v = _byteswap_ulong(v);
        std::memcpy(out.data() + off, &v, sizeof(v));
    };
    put(0x1c, (uint32_t)data.size());
    put(0x20, (uint32_t)packed->size());
    out.insert(out.end(), packed->begin(), packed->end());
    return out;
}

} // namespace mdl
