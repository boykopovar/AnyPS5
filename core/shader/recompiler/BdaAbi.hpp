#ifndef CORE_SHADER_RECOMPILER_BDAABI_HPP
#define CORE_SHADER_RECOMPILER_BDAABI_HPP

#include <algorithm>
#include <bit>
#include <cstddef>
#include <cstdint>
#include <type_traits>

namespace ShaderRecompiler::BdaAbi {

inline constexpr std::uint32_t Version = 5;
inline constexpr std::uint32_t Read = 1;
inline constexpr std::uint32_t Write = 2;
inline constexpr std::uint32_t Spill = 4;
inline constexpr std::uint32_t Masked = 8;

struct Header {
    std::uint32_t version;
    std::uint32_t count;
    std::uint32_t entryBytes;
    std::uint32_t reserved;
};

struct Range {
    std::uint64_t begin;
    std::uint64_t end;
    std::uint64_t deviceAddress;
    std::uint32_t permissions;
    std::uint32_t written;
};

inline bool RangesOrdered(const Range* ranges, std::size_t count) {
    for (std::size_t index = 1; index < count; ++index) {
        if (ranges[index].begin < ranges[index - 1].begin) return false;
    }
    return true;
}

enum class FaultState : std::uint32_t { Empty, Writing, Ready };
enum class FaultReason : std::uint32_t { Unmapped = 1, Permission, Overflow, InvalidTable, InvalidRectangle, LoopLimit, Unaligned, InvalidDescriptor, ImageTable, UnlinkedCall, WindowLaneSpill, SplitState, StorePages, BindlessMiss, BindlessRefused };

struct Fault {
    FaultState state;
    FaultReason reason;
    std::uint64_t address;
    std::uint32_t bytes;
    std::uint32_t stage;
    std::uint32_t instruction;
    std::uint32_t claim;
    std::uint32_t discard;
    std::uint32_t reserved;
};

inline constexpr std::uint32_t FaultClaimed = 1u;
inline constexpr std::uint32_t FaultClaimOtherFaults = 2u;

inline constexpr std::uint32_t OtherFaults(const Fault& fault) {
    return (fault.claim & FaultClaimOtherFaults) != 0u ? 1u : 0u;
}

static_assert(std::is_standard_layout_v<Header> && std::is_trivially_copyable_v<Header> && sizeof(Header) == 16);
static_assert(std::is_standard_layout_v<Range> && std::is_trivially_copyable_v<Range> && sizeof(Range) == 32);
static_assert(offsetof(Range, deviceAddress) == 16 && offsetof(Range, permissions) == 24);
static_assert(std::is_standard_layout_v<Fault> && std::is_trivially_copyable_v<Fault> && sizeof(Fault) == 40);
static_assert(offsetof(Fault, address) == 8 && offsetof(Fault, instruction) == 24 && offsetof(Fault, claim) == 28 && offsetof(Fault, discard) == 32);

inline constexpr std::uint32_t WrittenPageShift = 12;
inline constexpr std::uint32_t MirrorTableWord = sizeof(Fault) / sizeof(std::uint32_t);
inline constexpr std::uint32_t MirrorBaseWord = MirrorTableWord + 2;
inline constexpr std::uint32_t MirrorAddressWord = MirrorBaseWord + 2;
inline constexpr std::uint32_t MirrorBlocksWord = MirrorAddressWord + 2;
inline constexpr std::uint32_t MirrorMissWord = MirrorBlocksWord + 1;
inline constexpr std::uint32_t MirrorMissSlots = 4;
inline constexpr std::uint32_t MirrorHitWord = MirrorMissWord + MirrorMissSlots;
inline constexpr std::uint32_t MirrorHitSlots = 4;
inline constexpr std::uint32_t ReportWords = MirrorHitWord + MirrorHitSlots;
inline constexpr std::size_t ReportBytes = ReportWords * sizeof(std::uint32_t);
inline constexpr std::uint32_t MirrorBlockShift = 16;
inline constexpr std::uint32_t MirrorBlockBytes = 1u << MirrorBlockShift;
inline constexpr std::uint32_t MirrorNotResident = 0;
inline constexpr std::uint32_t MirrorRefused = 0xffffffffu;
inline constexpr std::uint32_t WrittenDirtyWord = ReportWords;
inline constexpr std::uint32_t WrittenPageMapWord = WrittenDirtyWord + 1;
inline constexpr std::uint32_t WrittenPageMapWords = 4096;
inline constexpr std::uint64_t WrittenPageMapBits = std::uint64_t{WrittenPageMapWords} * 32u;
inline constexpr std::uint32_t SrtGuardWord = WrittenPageMapWord + WrittenPageMapWords;
inline constexpr std::uint32_t SrtGuardStageShift = 24;
inline constexpr std::uint32_t StorePagesWord = SrtGuardWord + 1;
inline constexpr std::uint32_t StorePageBaseWord = StorePagesWord + 2;
inline constexpr std::uint32_t StorePageSlotsWord = StorePageBaseWord + 2;
inline constexpr std::uint32_t StorePageOverflowWord = StorePageSlotsWord + 1;
inline constexpr std::uint32_t WrittenPoolWord = StorePageOverflowWord + 1;
inline constexpr std::uint32_t WrittenPoolWords = 8192;
inline constexpr std::uint64_t WrittenPoolBits = std::uint64_t{WrittenPoolWords} * 32u;
inline constexpr std::uint32_t WrittenOffsetShift = 27;
inline constexpr std::uint32_t PermissionMask = (1u << WrittenOffsetShift) - 1u;
inline constexpr std::uint32_t WrittenInvalid = 0xffffffffu;
static_assert((WrittenPageMapWords & (WrittenPageMapWords - 1u)) == 0);
static_assert(((Read | Write | Spill | Masked) & ~PermissionMask) == 0);

inline constexpr std::size_t WrittenBufferBytes(std::uint32_t words) {
    return (std::size_t{WrittenPoolWord} + std::max(WrittenPoolWords, words)) * sizeof(std::uint32_t);
}

inline constexpr std::size_t FaultBufferBytes = WrittenBufferBytes(0);

inline constexpr std::uint32_t StorePageShift = 12;
inline constexpr std::uint32_t StorePageBytes = 1u << StorePageShift;
inline constexpr std::uint32_t StorePageWords = StorePageBytes / sizeof(std::uint32_t);
inline constexpr std::uint32_t StoreMaskWords = StorePageBytes / 32u;
inline constexpr std::uint32_t StorePageProbes = 16;
inline constexpr std::uint64_t StorePageSpan = std::uint64_t{0xfffffffeu} << StorePageShift;
inline constexpr std::uint32_t StorePageNone = 0xffffffffu;

inline constexpr std::uint32_t StorePageKey(std::uint64_t base, std::uint64_t address) {
    return static_cast<std::uint32_t>((address - base) >> StorePageShift) + 1u;
}

inline constexpr std::uint32_t StorePageHash(std::uint32_t key, std::uint32_t slots) {
    return (key * 0x9e3779b1u) >> (32u - static_cast<std::uint32_t>(std::countr_zero(slots)));
}

inline constexpr std::size_t StoreMaskWord(std::uint32_t slots, std::uint32_t slot) {
    return slots + static_cast<std::size_t>(slot) * StoreMaskWords;
}

inline constexpr std::size_t StorePageWord(std::uint32_t slots, std::uint32_t slot) {
    return static_cast<std::size_t>(slots) * (1u + StoreMaskWords) + static_cast<std::size_t>(slot) * StorePageWords;
}

inline constexpr std::size_t StorePagePoolBytes(std::uint32_t slots) {
    return StorePageWord(slots, slots) * sizeof(std::uint32_t);
}

struct WrittenBlock {
    std::uint32_t word;
    std::uint32_t bit;
};

inline constexpr WrittenBlock DecodeWrittenBlock(const Range& range) {
    return {range.written, range.permissions >> WrittenOffsetShift};
}

inline constexpr std::uint64_t WrittenPageCount(const Range& range) {
    return ((range.end - 1u) >> WrittenPageShift) - (range.begin >> WrittenPageShift) + 1u;
}

struct WrittenAssignment {
    std::uint32_t writable = 0;
    std::uint32_t words = 0;
    std::uint64_t largestPages = 0;
};

inline bool AssignWrittenBlocks(Range* ranges, std::size_t count, WrittenAssignment* assignment = nullptr) {
    constexpr auto maxWords = std::uint64_t{0xffffffffu} / sizeof(std::uint32_t) - WrittenPoolWord;
    WrittenAssignment used{};
    std::uint64_t cursor = 0;
    for (std::size_t index = 0; index < count; ++index) {
        auto& range = ranges[index];
        range.written = 0;
        range.permissions &= PermissionMask;
        if ((range.permissions & Write) == 0 || range.begin >= range.end) continue;
        const auto pages = WrittenPageCount(range);
        if (pages > maxWords * 32u - cursor) return false;
        range.written = WrittenPoolWord + static_cast<std::uint32_t>(cursor / 32u);
        range.permissions |= static_cast<std::uint32_t>(cursor % 32u) << WrittenOffsetShift;
        cursor += pages;
        used.largestPages = std::max(used.largestPages, pages);
        ++used.writable;
    }
    used.words = static_cast<std::uint32_t>((cursor + 31u) / 32u);
    if (assignment != nullptr) *assignment = used;
    return true;
}

template<typename TMark>
bool ForEachWrittenRange(const std::uint32_t* words, std::size_t wordCount, const Range& range, TMark&& mark) {
    if (range.written == 0) return true;
    const auto block = DecodeWrittenBlock(range);
    if (range.begin >= range.end || block.word < WrittenPoolWord) return false;
    const auto granules = WrittenPageCount(range);
    const auto count = (block.bit + granules + 31u) / 32u;
    if (block.word + count > wordCount) return false;
    const auto first = range.begin >> WrittenPageShift;
    std::uint64_t run = 0;
    std::uint64_t length = 0;
    const auto flush = [&] {
        if (length == 0) return;
        const auto begin = std::max(range.begin, (first + run) << WrittenPageShift);
        const auto stop = first + run + length;
        const auto end = stop > (~std::uint64_t{0} >> WrittenPageShift) ? range.end : std::min(range.end, stop << WrittenPageShift);
        mark(begin, static_cast<std::size_t>(end - begin));
        length = 0;
    };
    const auto stopBit = block.bit + granules;
    for (std::uint64_t word = 0; word < count; ++word) {
        auto bits = words[block.word + word];
        if (word == 0 && block.bit != 0) bits &= ~((1u << block.bit) - 1u);
        if (word + 1 == count && stopBit % 32u != 0) bits &= (1u << (stopBit % 32u)) - 1u;
        if (bits == 0) {
            flush();
            continue;
        }
        for (std::uint32_t bit = 0; bit < 32; ++bit) {
            if (word * 32u + bit < block.bit) continue;
            const auto granule = word * 32u + bit - block.bit;
            if ((bits >> bit) & 1u) {
                if (length == 0) run = granule;
                ++length;
            } else {
                flush();
            }
        }
    }
    flush();
    return true;
}

inline constexpr std::uint32_t WrittenPageMapWordOf(std::uint64_t page) {
    return WrittenPageMapWord + static_cast<std::uint32_t>((page >> 5u) & (WrittenPageMapWords - 1u));
}

inline constexpr std::uint32_t WrittenPageMapMaskOf(std::uint64_t page) {
    return 1u << (page & 31u);
}

template<typename TMark, typename TGranted>
bool ForEachWrittenPage(const std::uint32_t* words, std::size_t wordCount, const Range& range, TMark&& mark, TGranted&& granted) {
    if (wordCount < WrittenPoolWord) return false;
    return ForEachWrittenRange(words, wordCount, range, [&](std::uint64_t begin, std::size_t bytes) {
        granted(begin, bytes);
        const auto end = begin + bytes;
        const auto firstPage = begin >> WrittenPageShift;
        const auto lastPage = (end - 1u) >> WrittenPageShift;
        std::uint64_t runStart = 0;
        bool open = false;
        const auto close = [&](std::uint64_t page) {
            if (!open) return;
            const auto from = std::max(begin, runStart << WrittenPageShift);
            const auto to = page > (~std::uint64_t{0} >> WrittenPageShift) ? end : std::min(end, page << WrittenPageShift);
            mark(from, static_cast<std::size_t>(to - from));
            open = false;
        };
        if (lastPage - firstPage + 1u <= WrittenPageMapBits) {
            for (auto page = firstPage; page <= lastPage;) {
                const auto bits = words[WrittenPageMapWordOf(page)];
                const auto stop = std::min(lastPage, page | 31u);
                if (bits == 0) {
                    close(page);
                    page = stop + 1u;
                    continue;
                }
                for (; page <= stop; ++page) {
                    if (bits & WrittenPageMapMaskOf(page)) {
                        if (!open) runStart = page, open = true;
                    } else {
                        close(page);
                    }
                }
            }
            close(lastPage + 1u);
        } else {
            for (std::uint32_t word = 0; word < WrittenPageMapWords; ++word) {
                const auto bits = words[WrittenPageMapWord + word];
                for (std::uint32_t bit = 0; bits != 0 && bit < 32; ++bit) {
                    if (((bits >> bit) & 1u) == 0) continue;
                    const auto residue = std::uint64_t{word} * 32u + bit;
                    auto page = firstPage + ((residue + WrittenPageMapBits - firstPage % WrittenPageMapBits) % WrittenPageMapBits);
                    for (; page <= lastPage; page += WrittenPageMapBits) {
                        const auto from = std::max(begin, page << WrittenPageShift);
                        const auto to = page + 1u > (~std::uint64_t{0} >> WrittenPageShift) ? end : std::min(end, (page + 1u) << WrittenPageShift);
                        mark(from, static_cast<std::size_t>(to - from));
                    }
                }
            }
        }
    });
}


}

#endif
