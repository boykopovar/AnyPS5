#pragma once

#include <relinker/domain/Types.hpp>
#include <algorithm>
#include <optional>
#include <span>

namespace Relinker::Self {

using Bytes = std::span<const std::uint8_t>;

inline constexpr std::size_t HeaderArea = 0x400;
inline constexpr std::size_t HeaderSize = 64;
inline constexpr std::size_t EntrySize = 56;

struct SelfLookupBudget {
    std::size_t Remaining = 1u << 22;

    void ConsumeLookup() {
        if (!Remaining) throw RelinkerException("SELF segment lookup limit exceeded");
        --Remaining;
    }
};

struct Record {
    std::uint64_t Flags;
    FileByteOffset Source;
    ByteCount Size;
    bool Used = false;
};

struct Segment : ProgramHeader {
    FileByteOffset Source = 0;
    std::optional<std::size_t> Host;
    bool Recorded = false;
    bool Placed = false;
    bool Contained = false;
    ByteCount ZeroFill = 0;
    FileByteOffset BackedSource = 0;
};

struct Image {
    FileByteOffset Inner = 0;
    FileByteOffset Table = 0;
    std::optional<std::size_t> Phdr;
    std::vector<Segment> Segments;
    std::vector<Record> Records;
};

inline bool Fits(std::uint64_t start, std::uint64_t size, std::uint64_t limit) {
    return start <= limit && size <= limit - start;
}

inline ByteCount OutputLimit(Bytes data) {
    return std::max<ByteCount>(256ull << 20, 4ull * data.size());
}

}
