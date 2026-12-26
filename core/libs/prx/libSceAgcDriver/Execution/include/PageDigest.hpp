#ifndef CORE_LIBS_PRX_LIBSCEAGCDRIVER_EXECUTION_INCLUDE_PAGEDIGEST_HPP
#define CORE_LIBS_PRX_LIBSCEAGCDRIVER_EXECUTION_INCLUDE_PAGEDIGEST_HPP

#include <array>
#include <bit>
#include <cstddef>
#include <cstdint>
#include <cstring>

namespace AgcDriver::GuestMemory {

inline constexpr std::size_t DigestPageBytes = 4096;

inline constexpr std::uint64_t DigestPrime1 = 0x9e3779b185ebca87ull;
inline constexpr std::uint64_t DigestPrime2 = 0xc2b2ae3d27d4eb4full;
inline constexpr std::uint64_t DigestPrime3 = 0x165667b19e3779f9ull;
inline constexpr std::uint64_t DigestPrime4 = 0x85ebca77c2b2ae63ull;
inline constexpr std::uint64_t DigestPrime5 = 0x27d4eb2f165667c5ull;
inline constexpr std::size_t DigestStripeBytes = 32;

using DigestLanes = std::array<std::uint64_t, 4>;

inline constexpr DigestLanes DigestStart() noexcept {
    return {DigestPrime1 + DigestPrime2, DigestPrime2, 0, 0ull - DigestPrime1};
}

inline std::uint64_t DigestRead64(const std::byte* at) noexcept {
    std::uint64_t value;
    std::memcpy(&value, at, sizeof(value));
    return value;
}

inline std::uint64_t DigestRound(std::uint64_t lane, std::uint64_t input) noexcept {
    return std::rotl(lane + input * DigestPrime2, 31) * DigestPrime1;
}

inline void DigestStripes(DigestLanes& lanes, const std::byte* data, std::size_t bytes) noexcept {
    for (const auto* at = data; at != data + bytes; at += DigestStripeBytes) {
        lanes[0] = DigestRound(lanes[0], DigestRead64(at));
        lanes[1] = DigestRound(lanes[1], DigestRead64(at + 8));
        lanes[2] = DigestRound(lanes[2], DigestRead64(at + 16));
        lanes[3] = DigestRound(lanes[3], DigestRead64(at + 24));
    }
}

inline std::size_t DigestStripedBytes(std::size_t bytes) noexcept {
    return bytes & ~(DigestStripeBytes - 1);
}

inline std::uint64_t DigestFinish(const DigestLanes& lanes, const std::byte* tail, std::size_t tailBytes, std::size_t bytes) noexcept {
    const auto merge = [](std::uint64_t hash, std::uint64_t lane) { return (hash ^ DigestRound(0, lane)) * DigestPrime1 + DigestPrime4; };
    std::uint64_t hash;
    if (bytes >= DigestStripeBytes) {
        hash = std::rotl(lanes[0], 1) + std::rotl(lanes[1], 7) + std::rotl(lanes[2], 12) + std::rotl(lanes[3], 18);
        for (const auto lane : lanes) hash = merge(hash, lane);
    } else {
        hash = DigestPrime5;
    }
    hash += bytes;
    const auto* at = tail;
    const auto* const end = tail + tailBytes;
    for (; static_cast<std::size_t>(end - at) >= 8; at += 8) hash = std::rotl(hash ^ DigestRound(0, DigestRead64(at)), 27) * DigestPrime1 + DigestPrime4;
    if (static_cast<std::size_t>(end - at) >= 4) {
        std::uint32_t word;
        std::memcpy(&word, at, sizeof(word));
        hash = std::rotl(hash ^ (std::uint64_t{word} * DigestPrime1), 23) * DigestPrime2 + DigestPrime3;
        at += 4;
    }
    for (; at != end; ++at) hash = std::rotl(hash ^ (std::to_integer<std::uint64_t>(*at) * DigestPrime5), 11) * DigestPrime1;
    hash ^= hash >> 33u;
    hash *= DigestPrime2;
    hash ^= hash >> 29u;
    hash *= DigestPrime3;
    hash ^= hash >> 32u;
    return hash;
}

inline std::uint64_t PageDigest(const std::byte* data, std::size_t bytes) noexcept {
    auto lanes = DigestStart();
    const auto striped = DigestStripedBytes(bytes);
    DigestStripes(lanes, data, striped);
    return DigestFinish(lanes, data + striped, bytes - striped, bytes);
}

inline std::size_t DigestPages(std::uint64_t address, std::size_t bytes) noexcept {
    return bytes == 0 ? 0 : static_cast<std::size_t>((address + bytes - 1) / DigestPageBytes - address / DigestPageBytes) + 1;
}

}

#endif
