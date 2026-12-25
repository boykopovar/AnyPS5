#ifndef CORE_LIBS_PRX_LIBSCEAGCDRIVER_EXECUTION_INCLUDE_WRITEWATCHCOVERAGE_HPP
#define CORE_LIBS_PRX_LIBSCEAGCDRIVER_EXECUTION_INCLUDE_WRITEWATCHCOVERAGE_HPP

#include <algorithm>
#include <array>
#include <cstddef>
#include <cstdint>
#include <vector>
#include <limits>
#include <unordered_map>

namespace AgcDriver::GuestMemory {

class WriteWatchCoverage {
public:
    void Initialize(std::uint64_t address, std::size_t bytes, bool summarize = true) {
        base = address;
        size = bytes;
        excluded.assign(bytes / BlockBytes + (bytes % BlockBytes != 0), 0);
        excludedGenerations.clear();
        summary.clear();
        if (summarize) summary.assign((excluded.size() + BlocksPerWord - 1) / BlocksPerWord, 0);
    }

    bool Summarized() const { return !summary.empty(); }

    bool Contains(std::uint64_t address, std::size_t bytes) const {
        return bytes != 0 && bytes <= size && address >= base && address - base <= size - bytes;
    }

    bool Overlaps(std::uint64_t address, std::size_t bytes) const {
        std::size_t first = 0;
        std::size_t last = 0;
        return excludedBlocks(address, bytes, first, last);
    }

    bool Covers(std::uint64_t address, std::size_t bytes) const {
        if (!Contains(address, bytes)) return false;
        const auto first = (address - base) / BlockBytes;
        const auto last = (address - base + bytes - 1) / BlockBytes;
        const auto firstPage = (address - base) % BlockBytes / PageBytes;
        const auto lastPage = (address - base + bytes - 1) % BlockBytes / PageBytes;
        if (first == last) return (excluded[first] & pageMask(firstPage, lastPage + 1)) == 0;
        if ((excluded[first] & pageMask(firstPage, PagesPerBlock)) != 0 || (excluded[last] & pageMask(0, lastPage + 1)) != 0) return false;
        if (!summary.empty()) return noneExcluded(first + 1, last);
        return std::none_of(excluded.begin() + first + 1, excluded.begin() + last, [](auto mask) { return mask != 0; });
    }

    bool ExcludedSpan(std::uint64_t address, std::size_t bytes, std::uint64_t* begin, std::uint64_t* end) const {
        std::size_t first = 0;
        std::size_t last = 0;
        if (!excludedBlocks(address, bytes, first, last)) return false;
        *begin = base + first * BlockBytes;
        *end = std::min<std::uint64_t>(base + (last + 1) * BlockBytes, base + size);
        return true;
    }
    bool Exclude(std::uint64_t address, std::size_t bytes, std::uint64_t generation = 1) {
        std::size_t first = 0;
        std::size_t last = 0;
        if (!excludedBlocks(address, bytes, first, last)) return false;
        const auto offset = std::max(address, base) - base;
        const auto firstPage = offset / PageBytes;
        const auto endPage = (std::min<std::uint64_t>(address + bytes - base, size) + PageBytes - 1) / PageBytes;
        bool changed = false;
        for (auto block = first; block <= last; ++block) {
            const auto from = block == first ? firstPage % PagesPerBlock : 0;
            const auto to = block == last ? (endPage - 1) % PagesPerBlock + 1 : PagesPerBlock;
            const auto mask = pageMask(from, to);
            changed = changed || (excluded[block] & mask) != mask;
            auto& stamps = excludedGenerations[block];
            for (auto page = from; page < to; ++page) stamps[page] = std::max(stamps[page], std::max<std::uint64_t>(generation, 1));
            excluded[block] |= mask;
            updateSummary(block);
        }
        return changed;
    }

    bool Restore(std::uint64_t address, std::size_t bytes, std::uint64_t generation = std::numeric_limits<std::uint64_t>::max()) {
        if (bytes == 0 || size == 0) return false;
        if (address < base) {
            if (base - address >= bytes) return false;
            bytes -= base - address;
            address = base;
        }
        const auto offset = address - base;
        if (offset >= size) return false;
        bytes = static_cast<std::size_t>(std::min<std::uint64_t>(bytes, size - offset));
        const auto firstPage = offset / PageBytes + (offset % PageBytes != 0);
        const auto stop = offset + bytes;
        const auto endPage = stop / PageBytes + (stop == size && stop % PageBytes != 0);
        if (firstPage >= endPage) return false;
        const auto first = firstPage / PagesPerBlock;
        const auto last = (endPage - 1) / PagesPerBlock;
        bool changed = false;
        for (auto block = first; block <= last; ++block) {
            const auto from = block == first ? firstPage % PagesPerBlock : 0;
            const auto to = block == last ? (endPage - 1) % PagesPerBlock + 1 : PagesPerBlock;
            if ((excluded[block] & pageMask(from, to)) == 0) continue;
            const auto& stamps = excludedGenerations.at(block);
            for (auto page = from; page < to; ++page) {
                const auto bit = static_cast<std::uint16_t>(1u << page);
                if ((excluded[block] & bit) == 0 || stamps[page] >= generation) continue;
                excluded[block] &= static_cast<std::uint16_t>(~bit);
                changed = true;
            }
            if (excluded[block] == 0) excludedGenerations.erase(block);
            updateSummary(block);
        }
        return changed;
    }

private:
    static std::uint16_t pageMask(std::size_t first, std::size_t end) {
        return static_cast<std::uint16_t>(((1u << end) - 1u) & ~((1u << first) - 1u));
    }
    void updateSummary(std::size_t block) {
        if (summary.empty()) return;
        const auto bit = std::uint64_t{1} << (block % BlocksPerWord);
        if (excluded[block] != 0) summary[block / BlocksPerWord] |= bit;
        else summary[block / BlocksPerWord] &= ~bit;
    }
    bool noneExcluded(std::size_t from, std::size_t to) const {
        if (from >= to) return true;
        const auto firstWord = from / BlocksPerWord;
        const auto lastWord = (to - 1) / BlocksPerWord;
        const auto lowMask = ~std::uint64_t{0} << (from % BlocksPerWord);
        const auto highMask = ~std::uint64_t{0} >> (BlocksPerWord - 1 - (to - 1) % BlocksPerWord);
        if (firstWord == lastWord) return (summary[firstWord] & lowMask & highMask) == 0;
        if ((summary[firstWord] & lowMask) != 0 || (summary[lastWord] & highMask) != 0) return false;
        return std::none_of(summary.begin() + firstWord + 1, summary.begin() + lastWord, [](auto word) { return word != 0; });
    }
    bool excludedBlocks(std::uint64_t address, std::size_t bytes, std::size_t& first, std::size_t& last) const {
        if (bytes == 0 || size == 0) return false;
        if (address < base) {
            if (base - address >= bytes) return false;
            bytes -= base - address;
            address = base;
        }
        const auto offset = address - base;
        if (offset >= size) return false;
        bytes = static_cast<std::size_t>(std::min<std::uint64_t>(bytes, size - offset));
        first = offset / BlockBytes;
        last = (offset + bytes - 1) / BlockBytes;
        return true;
    }
    static constexpr std::size_t BlockBytes = 65536;
    static constexpr std::size_t PageBytes = 4096;
    static constexpr std::size_t PagesPerBlock = BlockBytes / PageBytes;
    static constexpr std::size_t BlocksPerWord = 64;
    std::uint64_t base = 0;
    std::size_t size = 0;
    std::vector<std::uint16_t> excluded;
    std::vector<std::uint64_t> summary;
    std::unordered_map<std::uint64_t, std::array<std::uint64_t, PagesPerBlock>> excludedGenerations;
};

class WriteWatchSpans {
public:
    void Initialize(std::uint64_t address, std::size_t bytes, bool summarize = true) { arena.Initialize(address, bytes, summarize); }
    void AddWindow(std::uint64_t address, std::size_t bytes, bool summarize = true) { window.Initialize(address, bytes, summarize); }

    bool Contains(std::uint64_t address, std::size_t bytes) const { return arena.Contains(address, bytes) || window.Contains(address, bytes); }
    bool Overlaps(std::uint64_t address, std::size_t bytes) const { return arena.Overlaps(address, bytes) || window.Overlaps(address, bytes); }
    bool Covers(std::uint64_t address, std::size_t bytes) const { return arena.Covers(address, bytes) || window.Covers(address, bytes); }

    bool ExcludedSpan(std::uint64_t address, std::size_t bytes, std::uint64_t* begin, std::uint64_t* end) const {
        const bool inArena = arena.ExcludedSpan(address, bytes, begin, end);
        std::uint64_t windowBegin = 0;
        return window.ExcludedSpan(address, bytes, inArena ? &windowBegin : begin, end) || inArena;
    }

    bool Exclude(std::uint64_t address, std::size_t bytes, std::uint64_t generation = 1) {
        const bool inArena = arena.Exclude(address, bytes, generation);
        return window.Exclude(address, bytes, generation) || inArena;
    }

    bool Restore(std::uint64_t address, std::size_t bytes, std::uint64_t generation = std::numeric_limits<std::uint64_t>::max()) {
        const bool inArena = arena.Restore(address, bytes, generation);
        return window.Restore(address, bytes, generation) || inArena;
    }

private:
    WriteWatchCoverage arena;
    WriteWatchCoverage window;
};

}

#endif
