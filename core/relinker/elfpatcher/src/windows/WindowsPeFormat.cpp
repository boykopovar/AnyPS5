#include <elfpatcher/windows/WindowsPeFormat.hpp>
#include <domain/Types.hpp>
#include <algorithm>
#include <limits>
#include <utility>

namespace Elfpatcher::Windows {

void FitPeSectionLimit(std::vector<PeSection>& sections) {
    constexpr std::size_t limit = 96;
    if (sections.size() <= limit) return;
    const auto needed = sections.size() - limit;
    std::vector<std::pair<std::size_t, std::size_t>> gaps;
    std::size_t backed = 0;
    for (std::size_t index = 0; index < sections.size(); ++index) {
        const auto& section = sections[index];
        if (!section.Name.starts_with(".elf")) continue;
        backed += section.Data.size();
        if (index == 0 || section.Data.empty()) continue;
        const auto& previous = sections[index - 1];
        if (previous.Data.empty() || !previous.Name.starts_with(".elf") || previous.Characteristics != section.Characteristics ||
            previous.Rva + previous.MemorySize() != section.Rva)
            continue;
        const auto gap = section.Rva - previous.Rva - previous.Data.size();
        gaps.emplace_back(gap, index);
    }
    if (gaps.size() < needed) return;
    std::sort(gaps.begin(), gaps.end());
    std::vector<bool> merge(sections.size());
    for (std::size_t index = 0; index < needed; ++index) {
        const auto [gap, position] = gaps[index];
        if (gap > backed) return;
        backed -= gap;
        merge[position] = true;
    }
    std::vector<PeSection> result;
    result.reserve(limit);
    for (std::size_t index = 0; index < sections.size(); ++index) {
        auto& section = sections[index];
        if (!merge[index]) {
            result.push_back(std::move(section));
            continue;
        }
        auto& previous = result.back();
        previous.VirtualSize = CheckedRva(section.Rva + section.MemorySize() - previous.Rva);
        previous.Data.resize(section.Rva - previous.Rva);
        previous.Data.insert(previous.Data.end(), section.Data.begin(), section.Data.end());
    }
    sections = std::move(result);
}

std::uint32_t CheckedRva(const std::uint64_t value) {
    if (value > std::numeric_limits<std::int32_t>::max())
        throw Domain::RelinkerException("PE image exceeds the supported 2 GiB address range", value);
    return static_cast<std::uint32_t>(value);
}

std::uint32_t AlignRva(const std::uint64_t value) {
    return CheckedRva((static_cast<std::uint64_t>(CheckedRva(value)) + SectionAlignment - 1) & ~(static_cast<std::uint64_t>(SectionAlignment) - 1));
}

std::string ReadString(const std::vector<std::uint8_t>& bytes, const std::size_t offset) {
    if (offset >= bytes.size())
        throw Domain::RelinkerException("String offset is outside its table", offset);
    const auto begin = bytes.begin() + static_cast<std::ptrdiff_t>(offset);
    const auto end = std::find(begin, bytes.end(), 0);
    if (end == bytes.end())
        throw Domain::RelinkerException("Unterminated string in ELF table", offset);
    return {begin, end};
}

}
