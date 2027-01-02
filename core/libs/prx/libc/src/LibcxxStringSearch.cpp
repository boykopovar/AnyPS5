#include "prx/libc/include/LibcxxStringSearch.hpp"
#include "prx/libc/include/General.hpp"
#include <algorithm>
#include <array>
#include <bitset>
#include <cstring>
#include <limits>
#include <stdexcept>
#include <string_view>

namespace {

constexpr std::uint64_t GuestNpos = std::numeric_limits<std::uint64_t>::max();
constexpr std::size_t GuestStringSize = 24;
constexpr std::size_t ShortDataOffset = 1;
constexpr std::size_t MaxShortSize = GuestStringSize - ShortDataOffset - 1;
constexpr std::size_t LongSizeOffset = 8;
constexpr std::size_t LongDataOffset = 16;

struct GuestText {
    std::array<char, GuestStringSize> descriptor{};
    bool inlined = false;
    std::uint64_t size = 0;
    std::uintptr_t address = 0;

    std::string_view Inlined() const { return {descriptor.data() + ShortDataOffset, static_cast<std::size_t>(size)}; }
};

GuestText ReadText(const void* self) {
    GuestText text;
    if (!GuestCopyIn_nid_no_patch(text.descriptor.data(), self, text.descriptor.size())) {
        throw std::invalid_argument("libc++ string search: unreadable string");
    }
    const auto flags = static_cast<unsigned char>(text.descriptor[0]);
    if ((flags & 1) == 0) {
        text.inlined = true;
        text.size = flags >> 1;
        if (text.size > MaxShortSize) {
            throw std::invalid_argument("libc++ string search: invalid short string size");
        }
        return text;
    }
    std::memcpy(&text.size, text.descriptor.data() + LongSizeOffset, sizeof(text.size));
    std::memcpy(&text.address, text.descriptor.data() + LongDataOffset, sizeof(text.address));
    return text;
}

template <bool Reverse>
std::uint64_t Search(const void* self, char value, std::uint64_t position) {
    const auto text = ReadText(self);
    if (text.inlined) {
        const auto bytes = text.Inlined();
        const auto found = Reverse ? bytes.rfind(value, position) : bytes.find(value, position);
        return found == std::string_view::npos ? GuestNpos : found;
    }

    const auto size = text.size;
    const auto address = text.address;
    if (size == 0 || (!Reverse && position >= size)) {
        return GuestNpos;
    }
    if (address == 0 || size - 1 > std::numeric_limits<std::uintptr_t>::max() - address) {
        throw std::invalid_argument("libc++ string search: invalid long string range");
    }

    std::array<char, 4096> buffer;
    auto first = Reverse ? 0 : position;
    auto last = Reverse ? std::min(position, size - 1) + 1 : size;
    while (first < last) {
        const auto count = std::min<std::uint64_t>(last - first, buffer.size());
        const auto start = Reverse ? last - count : first;
        const auto* data = reinterpret_cast<const void*>(address + start);
        if (!GuestCopyIn_nid_no_patch(buffer.data(), data, count)) {
            throw std::invalid_argument("libc++ string search: unreadable string data");
        }
        const std::string_view bytes{buffer.data(), static_cast<std::size_t>(count)};
        const auto found = Reverse ? bytes.rfind(value) : bytes.find(value);
        if (found != std::string_view::npos) {
            return start + found;
        }
        if constexpr (Reverse) {
            last = start;
        } else {
            first += count;
        }
    }
    return GuestNpos;
}

template <typename TVisit>
void ReadChunks(std::uintptr_t address, std::uint64_t first, std::uint64_t last, TVisit visit) {
    if (address == 0 || last - 1 > std::numeric_limits<std::uintptr_t>::max() - address) {
        throw std::invalid_argument("libc++ string search: invalid range");
    }
    std::array<char, 4096> buffer;
    while (first < last) {
        const auto count = std::min<std::uint64_t>(last - first, buffer.size() - (address + first) % buffer.size());
        if (!GuestCopyIn_nid_no_patch(buffer.data(), reinterpret_cast<const void*>(address + first), count)) {
            throw std::invalid_argument("libc++ string search: unreadable range");
        }
        if (visit(std::string_view{buffer.data(), static_cast<std::size_t>(count)}, first)) return;
        first += count;
    }
}

std::uint64_t FindFirstOf(const void* self, const char* characters, std::uint64_t position, std::uint64_t count) {
    const auto text = ReadText(self);
    if (position >= text.size || count == 0) return GuestNpos;
    std::bitset<256> accepted;
    ReadChunks(reinterpret_cast<std::uintptr_t>(characters), 0, count, [&](std::string_view chunk, std::uint64_t) {
        for (const char character : chunk) accepted.set(static_cast<unsigned char>(character));
        return false;
    });
    std::uint64_t found = GuestNpos;
    const auto search = [&](std::string_view chunk, std::uint64_t offset) {
        const auto match = std::find_if(chunk.begin(), chunk.end(), [&](char character) { return accepted.test(static_cast<unsigned char>(character)); });
        if (match == chunk.end()) return false;
        found = offset + static_cast<std::uint64_t>(match - chunk.begin());
        return true;
    };
    if (text.inlined) search(text.Inlined().substr(position), position);
    else ReadChunks(text.address, position, text.size, search);
    return found;
}

}

extern "C" std::uint64_t APS5_VABI _ZNKSt3__112basic_stringIcNS_11char_traitsIcEENS_9allocatorIcEEE4findEcm_nid_postfix(
    const void* self, char value, std::uint64_t position) {
    return Search<false>(self, value, position);
}

extern "C" std::uint64_t APS5_VABI _ZNKSt3__112basic_stringIcNS_11char_traitsIcEENS_9allocatorIcEEE5rfindEcm_nid_postfix(
    const void* self, char value, std::uint64_t position) {
    return Search<true>(self, value, position);
}

extern "C" std::uint64_t APS5_VABI _ZNKSt3__112basic_stringIcNS_11char_traitsIcEENS_9allocatorIcEEE13find_first_ofEPKcmm_nid_postfix(
    const void* self, const char* characters, std::uint64_t position, std::uint64_t count) {
    return FindFirstOf(self, characters, position, count);
}

extern "C" constinit const std::uint64_t _ZNSt3__112basic_stringIcNS_11char_traitsIcEENS_9allocatorIcEEE4nposE_nid_postfix = GuestNpos;
