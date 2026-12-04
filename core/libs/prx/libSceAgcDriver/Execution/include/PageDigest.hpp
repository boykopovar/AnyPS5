#ifndef CORE_LIBS_PRX_LIBSCEAGCDRIVER_EXECUTION_INCLUDE_PAGEDIGEST_HPP
#define CORE_LIBS_PRX_LIBSCEAGCDRIVER_EXECUTION_INCLUDE_PAGEDIGEST_HPP

#include <bit>
#include <cstddef>
#include <cstdint>
#include <cstring>

namespace AgcDriver::GuestMemory {

inline constexpr std::size_t DigestPageBytes = 4096;

inline std::uint64_t PageDigest(const std::byte* data, std::size_t bytes) noexcept {
    constexpr std::uint64_t prime1 = 0x9e3779b185ebca87ull;
    constexpr std::uint64_t prime2 = 0xc2b2ae3d27d4eb4full;
    constexpr std::uint64_t prime3 = 0x165667b19e3779f9ull;
    constexpr std::uint64_t prime4 = 0x85ebca77c2b2ae63ull;
    constexpr std::uint64_t prime5 = 0x27d4eb2f165667c5ull;
    const auto read64 = [](const std::byte* at) {
        std::uint64_t value;
        std::memcpy(&value, at, sizeof(value));
        return value;
    };
    const auto read32 = [](const std::byte* at) {
        std::uint32_t value;
        std::memcpy(&value, at, sizeof(value));
        return std::uint64_t{value};
    };
    const auto round = [](std::uint64_t lane, std::uint64_t input) { return std::rotl(lane + input * prime2, 31) * prime1; };
    const auto merge = [&](std::uint64_t hash, std::uint64_t lane) { return (hash ^ round(0, lane)) * prime1 + prime4; };
    const auto* at = data;
    const auto* const end = data + bytes;
    std::uint64_t hash;
    if (bytes >= 32) {
        std::uint64_t lane1 = prime1 + prime2;
        std::uint64_t lane2 = prime2;
        std::uint64_t lane3 = 0;
        std::uint64_t lane4 = 0ull - prime1;
        do {
            lane1 = round(lane1, read64(at));
            lane2 = round(lane2, read64(at + 8));
            lane3 = round(lane3, read64(at + 16));
            lane4 = round(lane4, read64(at + 24));
            at += 32;
        } while (static_cast<std::size_t>(end - at) >= 32);
        hash = std::rotl(lane1, 1) + std::rotl(lane2, 7) + std::rotl(lane3, 12) + std::rotl(lane4, 18);
        hash = merge(hash, lane1);
        hash = merge(hash, lane2);
        hash = merge(hash, lane3);
        hash = merge(hash, lane4);
    } else {
        hash = prime5;
    }
    hash += bytes;
    for (; static_cast<std::size_t>(end - at) >= 8; at += 8) hash = std::rotl(hash ^ round(0, read64(at)), 27) * prime1 + prime4;
    if (static_cast<std::size_t>(end - at) >= 4) {
        hash = std::rotl(hash ^ (read32(at) * prime1), 23) * prime2 + prime3;
        at += 4;
    }
    for (; at != end; ++at) hash = std::rotl(hash ^ (std::to_integer<std::uint64_t>(*at) * prime5), 11) * prime1;
    hash ^= hash >> 33u;
    hash *= prime2;
    hash ^= hash >> 29u;
    hash *= prime3;
    hash ^= hash >> 32u;
    return hash;
}

inline std::size_t DigestPages(std::uint64_t address, std::size_t bytes) noexcept {
    return bytes == 0 ? 0 : static_cast<std::size_t>((address + bytes - 1) / DigestPageBytes - address / DigestPageBytes) + 1;
}

}

#endif
