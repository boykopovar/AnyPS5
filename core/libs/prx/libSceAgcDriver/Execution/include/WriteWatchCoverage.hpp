#ifndef CORE_LIBS_PRX_LIBSCEAGCDRIVER_EXECUTION_INCLUDE_WRITEWATCHCOVERAGE_HPP
#define CORE_LIBS_PRX_LIBSCEAGCDRIVER_EXECUTION_INCLUDE_WRITEWATCHCOVERAGE_HPP

#include <algorithm>
#include <array>
#include <atomic>
#include <cstddef>
#include <cstdint>
#include <limits>
#include <memory>
#include <unordered_map>
#include <vector>

namespace AgcDriver::GuestMemory {

class WriteWatchCoverage {
public:
    void Initialize(std::uint64_t address, std::size_t bytes, bool summarize = true) {
        base = address;
        size = bytes;
        excludedCount = bytes / BlockBytes + (bytes % BlockBytes != 0);
        excluded = excludedCount != 0 ? std::make_unique<std::atomic<std::uint16_t>[]>(excludedCount) : nullptr;
        excludedGenerations.clear();
        summaryCount = summarize && excludedCount != 0 ? (excludedCount + BlocksPerWord - 1) / BlocksPerWord : 0;
        summary = summaryCount != 0 ? std::make_unique<std::atomic<std::uint64_t>[]>(summaryCount) : nullptr;
    }

    bool Summarized() const { return summaryCount != 0; }

    bool Covers(std::uint64_t address, std::size_t bytes) const {
        if (bytes == 0 || bytes > size || address < base || address - base > size - bytes) return false;
        const auto first = (address - base) / BlockBytes;
        const auto last = (address - base + bytes - 1) / BlockBytes;
        const auto firstPage = (address - base) % BlockBytes / PageBytes;
        const auto lastPage = (address - base + bytes - 1) % BlockBytes / PageBytes;
        if (first == last) return (excluded[first].load(std::memory_order_acquire) & pageMask(firstPage, lastPage + 1)) == 0;
        if ((excluded[first].load(std::memory_order_acquire) & pageMask(firstPage, PagesPerBlock)) != 0 || (excluded[last].load(std::memory_order_acquire) & pageMask(0, lastPage + 1)) != 0) return false;
        if (summaryCount != 0) return noneExcluded(first + 1, last);
        for (auto block = first + 1; block < last; ++block) {
            if (excluded[block].load(std::memory_order_acquire) != 0) return false;
        }
        return true;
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
            const auto current = excluded[block].load(std::memory_order_relaxed);
            changed = changed || (current & mask) != mask;
            auto& stamps = excludedGenerations[block];
            for (auto page = from; page < to; ++page) stamps[page] = std::max(stamps[page], std::max<std::uint64_t>(generation, 1));
            excluded[block].store(static_cast<std::uint16_t>(current | mask), std::memory_order_release);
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
            auto current = excluded[block].load(std::memory_order_relaxed);
            if ((current & pageMask(from, to)) == 0) continue;
            const auto& stamps = excludedGenerations.at(block);
            for (auto page = from; page < to; ++page) {
                const auto bit = static_cast<std::uint16_t>(1u << page);
                if ((current & bit) == 0 || stamps[page] >= generation) continue;
                current = static_cast<std::uint16_t>(current & ~bit);
                changed = true;
            }
            excluded[block].store(current, std::memory_order_release);
            if (current == 0) excludedGenerations.erase(block);
            updateSummary(block);
        }
        return changed;
    }

private:
    static std::uint16_t pageMask(std::size_t first, std::size_t end) {
        return static_cast<std::uint16_t>(((1u << end) - 1u) & ~((1u << first) - 1u));
    }
    void updateSummary(std::size_t block) {
        if (summaryCount == 0) return;
        const auto bit = std::uint64_t{1} << (block % BlocksPerWord);
        auto& word = summary[block / BlocksPerWord];
        const auto current = word.load(std::memory_order_relaxed);
        word.store(excluded[block].load(std::memory_order_relaxed) != 0 ? (current | bit) : (current & ~bit), std::memory_order_release);
    }
    bool noneExcluded(std::size_t from, std::size_t to) const {
        if (from >= to) return true;
        const auto firstWord = from / BlocksPerWord;
        const auto lastWord = (to - 1) / BlocksPerWord;
        const auto lowMask = ~std::uint64_t{0} << (from % BlocksPerWord);
        const auto highMask = ~std::uint64_t{0} >> (BlocksPerWord - 1 - (to - 1) % BlocksPerWord);
        if (firstWord == lastWord) return (summary[firstWord].load(std::memory_order_acquire) & lowMask & highMask) == 0;
        if ((summary[firstWord].load(std::memory_order_acquire) & lowMask) != 0 || (summary[lastWord].load(std::memory_order_acquire) & highMask) != 0) return false;
        for (auto word = firstWord + 1; word < lastWord; ++word) {
            if (summary[word].load(std::memory_order_acquire) != 0) return false;
        }
        return true;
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
    std::unique_ptr<std::atomic<std::uint16_t>[]> excluded;
    std::size_t excludedCount = 0;
    std::unique_ptr<std::atomic<std::uint64_t>[]> summary;
    std::size_t summaryCount = 0;
    std::unordered_map<std::uint64_t, std::array<std::uint64_t, PagesPerBlock>> excludedGenerations;
};

}

#endif
