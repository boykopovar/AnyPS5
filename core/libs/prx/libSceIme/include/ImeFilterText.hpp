#pragma once

#include <algorithm>
#include <array>
#include <cerrno>
#include <cstddef>
#include <cstdint>
#include <vector>

#include "ImeFilterCodepages.hpp"
#include "prx/libc/include/General.hpp"
#include "prx/libc/include/GuestArena.hpp"

namespace ime_filter {

struct FilterParam {
    std::uint64_t mask;
    std::uint32_t type;
    std::uint32_t version;
    std::uint32_t variant;
};

static_assert(sizeof(FilterParam) == 24);

constexpr std::uint32_t kErrorInvalidParam = 0x80bc0030u;
constexpr std::uint32_t kErrorInvalidAddress = 0x80bc0031u;

constexpr std::uint64_t kClassCyrillic = 0x200000400ull;
constexpr std::uint64_t kClassVietnamese = 0x40000000ull;
constexpr std::uint64_t kClassRomanian = 0x80000000ull;
constexpr std::uint64_t kClassThai = 0x4000000ull;

constexpr std::uint64_t kAbsentMasks[8] = {0x188000000ull, 0x40000000ull, 0x10000000ull, 0x1000000ull,
                                           0x2000ull,       0x18000ull,   0x6000ull,     0x4000ull};

constexpr char16_t kPunctuationLatin[] = {
    0xa1,   0xbf,   0xb4,   0x2018, 0x2019, 0x201a, 0x201c, 0x201d, 0x201e, 0xb0,   0x2039, 0x203a,
    0xab,   0xbb,   0xaa,   0xba,   0xd7,   0xf7,   0xa4,   0xa2,   0x20ac, 0xa3,   0xa5,   0x20a9,
    0xa7,   0xa6,   0xb5,   0xac,   0xb7,   0xb9,   0xb2,   0xb3,   0xbc,   0xbd,   0xbe,   0x2116};

constexpr char16_t kPunctuationFullwidth[] = {
    0x3001, 0x3002, 0x30fc, 0x30fb, 0x300c, 0x300d, 0xffe5, 0xff01, 0x201d, 0xff03, 0xff04, 0xff05, 0xff06,
    0x2019, 0xff08, 0xff09, 0xff0a, 0xff0b, 0xff0c, 0xff0d, 0xff0e, 0xff0f, 0xff1a, 0xff1b, 0xff1c, 0xff1d,
    0xff1e, 0xff1f, 0xff20, 0xff3b, 0xff3c, 0xff3d, 0xff3e, 0xff3f, 0xff40, 0xff5b, 0xff5c, 0xff5d, 0xff5e};

constexpr char16_t kPunctuationFullwidthNoProlong[] = {
    0x3001, 0x3002, 0x300c, 0x300d, 0xff01, 0x201d, 0xff03, 0xff04, 0xff05, 0xff06, 0x2019, 0xff08,
    0xff09, 0xff0a, 0xff0b, 0xff0c, 0xff0d, 0xff0e, 0xff0f, 0xff1a, 0xff1b, 0xff1c, 0xff1d, 0xff1e,
    0xff1f, 0xff20, 0xff3b, 0xff3c, 0xff3d, 0xff3e, 0xff3f, 0xff40, 0xff5b, 0xff5c, 0xff5d, 0xff5e};

constexpr char16_t kVietnameseLetters[] = {0x1a0, 0x1a1, 0x1af, 0x1b0, 0x20ab};
constexpr char16_t kModifierLetters[] = {0x2c7, 0x2d8, 0x2d9, 0x2db, 0x2dd};
constexpr char16_t kNumberSeparators[] = {0x2c, 0x2e, 0x2d, 0x0a};

template <std::size_t N>
constexpr bool In(const char16_t (&set)[N], std::uint32_t c) {
    for (char16_t v : set) {
        if (v == c) return true;
    }
    return false;
}

constexpr bool InCodepageA(std::uint32_t c) {
    if (c > 0xffffu) return false;
    return ((kCodepageABitmap[c >> 6] >> (c & 63)) & 1u) != 0;
}

constexpr bool InCodepageB(std::uint32_t c) {
    constexpr std::size_t count = sizeof(kCodepageBRanges) / sizeof(kCodepageBRanges[0]);
    std::size_t low = 0;
    std::size_t high = count;
    while (low < high) {
        const std::size_t middle = (low + high) / 2;
        if (c > kCodepageBRanges[middle].last) {
            low = middle + 1;
        } else {
            high = middle;
        }
    }
    return low < count && c >= kCodepageBRanges[low].first;
}

constexpr bool IsVietnameseExtension(std::uint32_t c) {
    return static_cast<std::uint16_t>(c - 0x300) < 0x24 || (c & 0xff00) == 0x1e00 || In(kVietnameseLetters, c);
}

constexpr std::uint64_t DerivedMask(std::uint32_t version, std::uint32_t variant) {
    const std::uint32_t second = variant == 1 ? 0x10000000u : 0x6000000u;
    const std::uint64_t flag = (variant == 0 || version >= 0x2000000u) ? (1u << 24) : 0;
    std::uint64_t low = flag + 0x1fffffu;
    const std::uint64_t high = flag | 0x21fffffu;
    if (version >= 0x2500000u || variant == 0) low = high;
    const std::uint64_t wide = 0x200000000ull + low - 0x4000000ull;
    if (version >= 0x5000000u || variant == 0) low = wide;
    return version < second ? low : (low | 0x200000000ull);
}

constexpr bool ValidMask(std::uint64_t mask, std::uint32_t version, std::uint32_t variant, std::uint32_t* limit) {
    const bool none = variant == 0;
    const bool wide = none || version >= 0x5000000u;
    const std::uint64_t shifted = (none || version >= 0x2500000u ? 1u : 0u) << 25;
    const std::uint64_t first = wide ? 0x200000000ull + shifted - 0x17e1e401ull : (shifted | 0x1e1bffull);
    if ((mask & first) != 0) {
        *limit = 0x17f;
        return true;
    }
    *limit = 0x7f;
    const std::uint32_t second = variant == 1 ? 0x10000000u : 0x6000000u;
    const std::uint64_t flag = static_cast<std::uint64_t>(none || version >= 0x2000000u ? 1u : 0u) << 24;
    const std::uint64_t base = (wide ? 0x1401e400ull : 0x1e400ull) | flag;
    const std::uint64_t allowed = version < second ? base : (base | 0x200000000ull);
    return (mask & allowed) != 0;
}

constexpr bool HighBitSet(std::uint64_t mask) {
    return (mask & 0x80000000ull) != 0;
}

constexpr bool KeepClassified(std::uint32_t c, std::uint64_t mask, std::uint32_t limit, const bool (&absent)[8]) {
    if (c < limit) return true;
    if (In(kPunctuationLatin, c)) return true;
    if (!absent[7] && (static_cast<std::uint16_t>(c - 0x3130) < 0x60 || static_cast<std::uint16_t>(c + 0x5400) < 0x2bb0)) {
        return true;
    }
    if ((kClassCyrillic & mask) != 0 && (c & 0xff00) == 0x400) return true;
    if (!absent[6] && (static_cast<std::uint16_t>(c + 0xf0) <= 9 || In(kPunctuationFullwidth, c))) return true;
    if (!absent[5] && (static_cast<std::uint16_t>(c + 0xf0) <= 9 || In(kPunctuationFullwidthNoProlong, c))) return true;
    if (!absent[4] && InCodepageA(c)) return true;
    if (!absent[5] && InCodepageB(c)) return true;
    if (!absent[3] && ((c & 0xff00) == 0x600 || (c & 0xfffc) == 0x200c)) return true;
    if ((mask & kClassThai) != 0 && (c & 0xff80) == 0xe00) return true;
    if (!absent[2] && (static_cast<std::uint16_t>(c - 0x370) < 0x72 || (c & 0xfff0) == 0x3f0)) return true;
    if (!absent[1] && IsVietnameseExtension(c)) return true;
    if (HighBitSet(mask) && (c & 0xfffc) == 0x218) return true;
    if (!absent[0] && In(kModifierLetters, c)) return true;
    return false;
}

inline constexpr std::uint16_t kKeepBitAscii = 1u << 0;
inline constexpr std::uint16_t kKeepBitLimit17F = 1u << 1;
inline constexpr std::uint16_t kKeepBitPunctLatin = 1u << 2;
inline constexpr std::uint16_t kKeepBitAbsent0 = 1u << 3;
inline constexpr std::uint16_t kKeepBitAbsent1 = 1u << 4;
inline constexpr std::uint16_t kKeepBitAbsent2 = 1u << 5;
inline constexpr std::uint16_t kKeepBitAbsent3 = 1u << 6;
inline constexpr std::uint16_t kKeepBitAbsent4 = 1u << 7;
inline constexpr std::uint16_t kKeepBitAbsent5 = 1u << 8;
inline constexpr std::uint16_t kKeepBitAbsent6 = 1u << 9;
inline constexpr std::uint16_t kKeepBitAbsent7 = 1u << 10;
inline constexpr std::uint16_t kKeepBitCyrillic = 1u << 11;
inline constexpr std::uint16_t kKeepBitThai = 1u << 12;
inline constexpr std::uint16_t kKeepBitHighBit = 1u << 13;
inline constexpr std::uint16_t kKeepBitType4 = 1u << 14;

inline std::uint16_t ComputeKeepBits(std::uint32_t c) {
    std::uint16_t bits = 0;
    if (c < 0x7fu) bits |= kKeepBitAscii;
    if (c < 0x17fu) bits |= kKeepBitLimit17F;
    if (In(kPunctuationLatin, c)) bits |= kKeepBitPunctLatin;
    if (In(kModifierLetters, c)) bits |= kKeepBitAbsent0;
    if (IsVietnameseExtension(c)) bits |= kKeepBitAbsent1;
    if (static_cast<std::uint16_t>(c - 0x370u) < 0x72u || (c & 0xfff0u) == 0x3f0u) bits |= kKeepBitAbsent2;
    if ((c & 0xff00u) == 0x600u || (c & 0xfffcu) == 0x200cu) bits |= kKeepBitAbsent3;
    if (InCodepageA(c)) bits |= kKeepBitAbsent4;
    if (static_cast<std::uint16_t>(c + 0xf0u) <= 9u || In(kPunctuationFullwidthNoProlong, c) || InCodepageB(c)) {
        bits |= kKeepBitAbsent5;
    }
    if (static_cast<std::uint16_t>(c + 0xf0u) <= 9u || In(kPunctuationFullwidth, c)) bits |= kKeepBitAbsent6;
    if (static_cast<std::uint16_t>(c - 0x3130u) < 0x60u || static_cast<std::uint16_t>(c + 0x5400u) < 0x2bb0u) {
        bits |= kKeepBitAbsent7;
    }
    if ((c & 0xff00u) == 0x400u) bits |= kKeepBitCyrillic;
    if ((c & 0xff80u) == 0xe00u) bits |= kKeepBitThai;
    if ((c & 0xfffcu) == 0x218u) bits |= kKeepBitHighBit;
    if (static_cast<std::uint16_t>(c - 0x30u) <= 9u || In(kNumberSeparators, c)) bits |= kKeepBitType4;
    return bits;
}

inline const std::array<std::uint16_t, 65536>& KeepClassTable() {
    static const std::array<std::uint16_t, 65536> table = [] {
        std::array<std::uint16_t, 65536> built{};
        for (std::uint32_t c = 0; c < 65536u; ++c) {
            built[c] = ComputeKeepBits(c);
        }
        return built;
    }();
    return table;
}

inline std::uint16_t BuildFilterMask(std::uint32_t type, std::uint64_t mask, std::uint32_t limit) {
    if (type == 4u) return kKeepBitType4;
    if (type == 1u || type == 3u || type == 0x102u) return kKeepBitAscii;
    if (type == 0x100u) {
        std::uint16_t active = kKeepBitLimit17F;
        if ((mask & kClassVietnamese) != 0) active |= kKeepBitAbsent1;
        if (HighBitSet(mask)) active |= kKeepBitHighBit;
        return active;
    }
    std::uint16_t active = kKeepBitAscii | kKeepBitPunctLatin;
    if (limit == 0x17fu) active |= kKeepBitLimit17F;
    if ((mask & kAbsentMasks[0]) != 0) active |= kKeepBitAbsent0;
    if ((mask & kAbsentMasks[1]) != 0) active |= kKeepBitAbsent1;
    if ((mask & kAbsentMasks[2]) != 0) active |= kKeepBitAbsent2;
    if ((mask & kAbsentMasks[3]) != 0) active |= kKeepBitAbsent3;
    if ((mask & kAbsentMasks[4]) != 0) active |= kKeepBitAbsent4;
    if ((mask & kAbsentMasks[5]) != 0) active |= kKeepBitAbsent5;
    if ((mask & kAbsentMasks[6]) != 0) active |= kKeepBitAbsent6;
    if ((mask & kAbsentMasks[7]) != 0) active |= kKeepBitAbsent7;
    if ((kClassCyrillic & mask) != 0) active |= kKeepBitCyrillic;
    if ((mask & kClassThai) != 0) active |= kKeepBitThai;
    if (HighBitSet(mask)) active |= kKeepBitHighBit;
    return active;
}

inline std::uint32_t FilterText(char16_t* dst, std::int32_t* out_length, std::uint32_t capacity,
                                const FilterParam* param, const char16_t* src, std::uint32_t src_length) {
    struct ErrnoGuard {
        int saved;
        ErrnoGuard() : saved(errno) {}
        ~ErrnoGuard() { errno = saved; }
    };
    const ErrnoGuard errno_guard;

    if (dst == nullptr || out_length == nullptr || param == nullptr || src == nullptr) return kErrorInvalidAddress;
    if (capacity < 2) return kErrorInvalidParam;

    FilterParam local_param{};
    if (!GuestCopyIn_nid_no_patch(&local_param, param, sizeof(local_param))) return kErrorInvalidAddress;

    const std::uint32_t type = local_param.type;
    if (type >= 5 && type - 0x100 > 3) return kErrorInvalidParam;

    std::uint64_t mask = local_param.mask;
    if (mask == 0) mask = DerivedMask(local_param.version, local_param.variant);
    std::uint32_t limit = 0;
    if (!ValidMask(mask, local_param.version, local_param.variant, &limit)) return kErrorInvalidParam;

    const auto& table = KeepClassTable();
    const std::uint16_t activeMask = BuildFilterMask(type, mask, limit);

    std::uint32_t room = capacity - 1;
    std::array<char16_t, 512> stackBuffered;
    std::size_t stackSize = 0;
    std::vector<char16_t> heapBuffered;
    const bool useStack = capacity <= stackBuffered.size();
    if (!useStack) heapBuffered.reserve(std::min<std::uint32_t>(capacity, 512u));

    constexpr std::size_t kChunkUnits = 256;
    std::array<char16_t, kChunkUnits> chunk;
    std::uint64_t index = 0;
    while (index < src_length && room != 0) {
        const auto address = reinterpret_cast<std::uintptr_t>(src + index);
        const std::size_t page_units = (4096u - (address & 4095u)) / sizeof(char16_t);
        const std::size_t units = static_cast<std::size_t>(std::min<std::uint64_t>({
            src_length - index,
            static_cast<std::uint64_t>(kChunkUnits),
            static_cast<std::uint64_t>(page_units != 0 ? page_units : 1u),
        }));
        if (!GuestCopyIn_nid_no_patch(chunk.data(), src + index, units * sizeof(char16_t))) {
            return kErrorInvalidAddress;
        }
        bool stopped = false;
        auto filterChunk = [&](auto&& push) {
            for (std::size_t offset = 0; offset < units && room != 0; ++offset) {
                const char16_t unit = chunk[offset];
                if (unit == 0) {
                    stopped = true;
                    break;
                }
                if ((table[unit] & activeMask) != 0) {
                    push(unit);
                    --room;
                }
            }
        };
        if (useStack) {
            filterChunk([&](char16_t unit) { stackBuffered[stackSize++] = unit; });
        } else {
            filterChunk([&](char16_t unit) { heapBuffered.push_back(unit); });
        }
        if (stopped) break;
        index += units;
    }

    std::size_t outUnits = 0;
    const char16_t* outPtr = nullptr;
    if (useStack) {
        stackBuffered[stackSize++] = 0;
        outUnits = stackSize;
        outPtr = stackBuffered.data();
    } else {
        heapBuffered.push_back(0);
        outUnits = heapBuffered.size();
        outPtr = heapBuffered.data();
    }

    const std::size_t byte_count = outUnits * sizeof(char16_t);
    {
        const int savedErrno = errno;
        bool writable = false;
        {
            const GuestArena::HostWrite lengthWrite(out_length, sizeof(*out_length));
            if (lengthWrite.Open() && GuestWritable_nid_no_patch(out_length, sizeof(*out_length))) {
                const GuestArena::HostWrite dstWrite(dst, byte_count);
                writable = dstWrite.Open() && GuestWritable_nid_no_patch(dst, byte_count);
            }
        }
        errno = savedErrno;
        if (!writable) return kErrorInvalidAddress;
    }

    const std::int32_t final_length = static_cast<std::int32_t>(outUnits - 1);
    {
        const int savedErrno = errno;
        const bool copied = GuestCopyOut_nid_no_patch(dst, outPtr, byte_count) &&
                            GuestCopyOut_nid_no_patch(out_length, &final_length, sizeof(final_length));
        errno = savedErrno;
        if (!copied) return kErrorInvalidAddress;
    }
    return 0;
}

}
