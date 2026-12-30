#include <elfpatcher/general/ElfConstants.hpp>
#include <elfpatcher/windows/WindowsLoadImage.hpp>
#include <elfpatcher/general/ProgramHeaderLayoutBuilder.hpp>
#include <io/BufferUtils.hpp>
#include <algorithm>
#include <limits>

namespace Elfpatcher::Windows {

WindowsLoadImage::WindowsLoadImage(const std::vector<std::uint8_t>& source, const std::vector<Domain::ProgramHeader>& headers, const bool requireEntry, const std::uint64_t imageBase) : imageBase(imageBase) {
    if (source.size() < 64 || Io::ReadU32(source, 0) != 0x464c457f || source[4] != 2 || source[5] != 1 || source[6] != 1 || Io::ReadU16(source, 18) != 62)
        throw Domain::RelinkerException("This target requires a little-endian ELF64 x86-64 image");
    const auto type = Io::ReadU16(source, 16);
    if (type != 3 && type != 0xfe10 && type != 0xfe18)
        throw Domain::RelinkerException("This target requires a position-independent ELF image");
    for (const auto& header : headers) {
        if (header.Type != 1)
            continue;
        if (header.FileSize > header.MemorySize || header.Offset > source.size() || header.FileSize > source.size() - header.Offset)
            throw Domain::RelinkerException("Invalid PT_LOAD file range", header.Offset);
        if (header.MappedAddress > std::numeric_limits<std::uint64_t>::max() - header.MemorySize)
            throw Domain::RelinkerException("PT_LOAD address overflow", header.MappedAddress);
        if ((header.Flags & ~7u) != 0)
            throw Domain::RelinkerException("Unsupported PT_LOAD permission flags", header.Offset);
        if (header.MemorySize == 0)
            continue;
        segments.push_back(header);
    }
    if (segments.empty())
        throw Domain::RelinkerException("No PT_LOAD segments found");
    std::sort(segments.begin(), segments.end(), [](const auto& left, const auto& right) { return left.MappedAddress < right.MappedAddress; });
    firstAddress = segments.front().MappedAddress & ~static_cast<std::uint64_t>(SectionAlignment - 1);
    for (std::size_t index = 1; index < segments.size(); ++index) {
        auto& previous = segments[index - 1];
        const auto& segment = segments[index];
        if (segment.MappedAddress - previous.MappedAddress >= previous.MemorySize)
            continue;
        const auto previousEnd = previous.MappedAddress + previous.MemorySize;
        if (segment.MappedAddress == previous.MappedAddress || previousEnd > segment.MappedAddress + segment.MemorySize)
            throw Domain::RelinkerException("Overlapping PT_LOAD memory ranges", segment.MappedAddress);
        if (((previous.Flags | segment.Flags) & 3u) == 3u && segment.MappedAddress % SectionAlignment != 0)
            throw Domain::RelinkerException("Overlapping PT_LOAD memory ranges", segment.MappedAddress);
        const auto previousFileEnd = previous.MappedAddress + previous.FileSize;
        const auto segmentFileEnd = segment.MappedAddress + segment.FileSize;
        const auto compareEnd = std::min(previousEnd, std::max(previousFileEnd, segmentFileEnd));
        for (auto address = segment.MappedAddress; address < compareEnd;) {
            const bool previousBacked = address < previousFileEnd;
            const bool segmentBacked = address < segmentFileEnd;
            auto runEnd = compareEnd;
            if (previousBacked)
                runEnd = std::min(runEnd, previousFileEnd);
            if (segmentBacked)
                runEnd = std::min(runEnd, segmentFileEnd);
            const auto length = static_cast<std::size_t>(runEnd - address);
            const auto previousAt = static_cast<std::size_t>(previous.Offset + (address - previous.MappedAddress));
            const auto segmentAt = static_cast<std::size_t>(segment.Offset + (address - segment.MappedAddress));
            const bool congruent = previousBacked && segmentBacked
                ? std::equal(source.begin() + previousAt, source.begin() + previousAt + length, source.begin() + segmentAt)
                : previousBacked
                    ? std::all_of(source.begin() + previousAt, source.begin() + previousAt + length, [](const std::uint8_t byte) { return byte == 0; })
                    : std::all_of(source.begin() + segmentAt, source.begin() + segmentAt + length, [](const std::uint8_t byte) { return byte == 0; });
            if (!congruent)
                throw Domain::RelinkerException("Overlapping PT_LOAD memory ranges", segment.MappedAddress);
            address = runEnd;
        }
        previous.MemorySize = segment.MappedAddress - previous.MappedAddress;
        if (previous.FileSize > previous.MemorySize)
            previous.FileSize = previous.MemorySize;
    }
    const auto end = segments.back().MappedAddress + segments.back().MemorySize;
    size = AlignRva(end - firstAddress);
    CheckedRva(LoadRva + size);
    pageFlags.resize(static_cast<std::size_t>(size / SectionAlignment));
    for (const auto& segment : segments) {
        const auto offset = static_cast<std::size_t>(segment.MappedAddress - firstAddress);
        if (segment.FileSize != 0) {
            auto& block = backBlock(offset, segment.FileSize);
            std::copy_n(source.begin() + static_cast<std::ptrdiff_t>(segment.Offset), static_cast<std::size_t>(segment.FileSize), block.Bytes.begin() + static_cast<std::ptrdiff_t>(offset - block.Offset));
        }
        std::uint32_t flags = 0;
        if ((segment.Flags & 1) != 0)
            flags |= SectionExecute | SectionRead;
        if ((segment.Flags & 2) != 0)
            flags |= SectionWrite;
        if ((segment.Flags & 4) != 0)
            flags |= SectionRead;
        for (auto page = offset / SectionAlignment; page <= (offset + segment.MemorySize - 1) / SectionAlignment; ++page)
            pageFlags[page] |= flags;
    }
    const auto entry = Io::ReadU64(source, 24);
    if (!requireEntry && entry == 0) return;
    entryRva = GetRva(entry);
    if ((pageFlags[(entryRva - LoadRva) / SectionAlignment] & SectionExecute) == 0)
        throw Domain::RelinkerException("ELF entry point is not executable", entry);
}

std::uint32_t WindowsLoadImage::GetRva(const std::uint64_t address, const std::uint64_t size) const {
    if (size == 0)
        throw Domain::RelinkerException("Cannot map an empty ELF address range", address);
    if (address > std::numeric_limits<std::uint64_t>::max() - size)
        throw Domain::RelinkerException("ELF address is not contained in PT_LOAD memory", address);
    for (std::uint64_t covered = address; covered < address + size;) {
        const auto* segment = static_cast<const Domain::ProgramHeader*>(nullptr);
        for (const auto& candidate : segments) {
            if (candidate.MemorySize != 0 && covered >= candidate.MappedAddress && covered - candidate.MappedAddress < candidate.MemorySize) {
                segment = &candidate;
                break;
            }
        }
        if (!segment)
            throw Domain::RelinkerException("ELF address is not contained in PT_LOAD memory", address);
        covered = segment->MappedAddress + segment->MemorySize;
    }
    return CheckedRva(LoadRva + address - firstAddress);
}

std::uint32_t WindowsLoadImage::GetEndRva() const {
    return CheckedRva(LoadRva + size);
}

std::uint32_t WindowsLoadImage::GetEntryRva() const {
    return entryRva;
}

std::uint64_t WindowsLoadImage::GetRelocatedAddress(const std::uint64_t address) const {
    if (address < firstAddress || address - firstAddress > size)
        throw Domain::RelinkerException("Relative relocation addend is outside the ELF image", address);
    return imageBase + LoadRva + address - firstAddress;
}

std::uint64_t WindowsLoadImage::GetImageBase() const {
    return imageBase;
}

WindowsLoadImage::Block& WindowsLoadImage::backBlock(const std::uint64_t offset, const std::uint64_t length) {
    const auto start = offset / SectionAlignment * SectionAlignment;
    const auto end = AlignRva(offset + length);
    auto index = static_cast<std::size_t>(std::upper_bound(blocks.begin(), blocks.end(), offset, [](const std::uint64_t value, const Block& block) { return value < block.Offset; }) - blocks.begin());
    if (index == 0 || blocks[index - 1].Offset + blocks[index - 1].Bytes.size() < start)
        blocks.insert(blocks.begin() + static_cast<std::ptrdiff_t>(index), Block{start, {}});
    else
        --index;
    auto& block = blocks[index];
    if (block.Offset + block.Bytes.size() < end)
        block.Bytes.resize(end - block.Offset);
    while (index + 1 < blocks.size() && blocks[index + 1].Offset <= block.Offset + block.Bytes.size()) {
        const auto& next = blocks[index + 1];
        const auto nextOffset = static_cast<std::size_t>(next.Offset - block.Offset);
        block.Bytes.resize(std::max(block.Bytes.size(), nextOffset + next.Bytes.size()));
        std::copy(next.Bytes.begin(), next.Bytes.end(), block.Bytes.begin() + static_cast<std::ptrdiff_t>(nextOffset));
        blocks.erase(blocks.begin() + static_cast<std::ptrdiff_t>(index + 1));
    }
    return block;
}

void WindowsLoadImage::WritePointer(const std::uint64_t address, const std::uint64_t value) {
    const auto offset = GetRva(address, 8) - LoadRva;
    auto& block = backBlock(offset, 8);
    Io::WriteU64(block.Bytes, offset - block.Offset, value);
}

void WindowsLoadImage::RequireWritable(const std::uint64_t address, const std::uint64_t size) const {
    const auto offset = GetRva(address, size) - LoadRva;
    for (auto page = offset / SectionAlignment; page <= (offset + size - 1) / SectionAlignment; ++page) {
        if ((pageFlags[page] & SectionWrite) == 0)
            throw Domain::RelinkerException("Runtime import target is not writable", address);
    }
}

std::vector<Domain::GuestRelroRange> WindowsLoadImage::CollectRelroRanges(const std::vector<Domain::ProgramHeader>& headers) const {
    std::vector<Domain::GuestRelroRange> ranges;
    constexpr auto pageMask = static_cast<std::uint64_t>(SectionAlignment - 1);
    for (const auto& header : headers) {
        if (header.Type != PT_GNU_RELRO || header.MemorySize == 0) continue;
        if (!HasWritableLoadCoverage(headers, header)) continue;
        if (header.MemorySize > std::numeric_limits<std::uint64_t>::max() - header.MappedAddress)
            throw Domain::RelinkerException("RELRO virtual range overflowed", header.Offset);
        if (header.MappedAddress > std::numeric_limits<std::uint64_t>::max() - pageMask) continue;
        const auto relroStart = (header.MappedAddress + pageMask) & ~pageMask;
        const auto relroEnd = (header.MappedAddress + header.MemorySize) & ~pageMask;
        if (relroEnd <= relroStart) continue;
        for (const auto& load : headers) {
            if (load.Type != PT_LOAD || load.MemorySize == 0 || (load.Flags & PF_W) == 0) continue;
            if (load.MemorySize > std::numeric_limits<std::uint64_t>::max() - pageMask - load.MappedAddress) continue;
            const auto loadStart = load.MappedAddress & ~pageMask;
            const auto loadEnd = (load.MappedAddress + load.MemorySize + pageMask) & ~pageMask;
            const auto start = std::max(relroStart, loadStart);
            const auto end = std::min(relroEnd, loadEnd);
            if (end <= start) continue;
            const auto mapped = std::max(start, load.MappedAddress);
            ranges.push_back({CheckedRva(GetRva(mapped) - (mapped - start)), CheckedRva(end - start)});
        }
    }
    return ranges;
}

std::vector<PeSection> WindowsLoadImage::TakeSections() {
    struct Slice {
        Block* Source;
        std::size_t Offset;
        std::size_t Length;
    };
    std::vector<PeSection> sections;
    std::vector<Slice> slices;
    auto block = blocks.begin();
    for (std::size_t first = 0; first < pageFlags.size();) {
        while (block != blocks.end() && block->Offset + block->Bytes.size() <= first * SectionAlignment)
            ++block;
        const auto backed = block != blocks.end() && block->Offset <= first * SectionAlignment;
        const auto dataEnd = backed ? static_cast<std::size_t>((block->Offset + block->Bytes.size()) / SectionAlignment) : first;
        const auto following = backed ? std::next(block) : block;
        const auto stop = following != blocks.end() ? following->Offset / SectionAlignment : pageFlags.size();
        auto last = first + 1;
        while (last < stop && pageFlags[last] == pageFlags[first])
            ++last;
        const auto characteristics = pageFlags[first] | ((pageFlags[first] & SectionExecute) != 0 ? 0x20u : 0x40u);
        PeSection section{".elf" + std::to_string(sections.size()), CheckedRva(LoadRva + first * SectionAlignment), characteristics, {}, CheckedRva((last - first) * SectionAlignment)};
        if (backed)
            slices.push_back({&*block, static_cast<std::size_t>(first * SectionAlignment - block->Offset), (std::min(last, dataEnd) - first) * SectionAlignment});
        else
            slices.push_back({nullptr, 0, 0});
        sections.push_back(std::move(section));
        first = last;
    }
    for (auto index = sections.size(); index-- > 0;) {
        const auto& slice = slices[index];
        if (slice.Source == nullptr) continue;
        auto& bytes = slice.Source->Bytes;
        if (slice.Offset == 0) {
            bytes.resize(slice.Length);
            sections[index].Data = std::move(bytes);
            continue;
        }
        const auto begin = bytes.begin() + static_cast<std::ptrdiff_t>(slice.Offset);
        sections[index].Data.assign(begin, begin + static_cast<std::ptrdiff_t>(slice.Length));
    }
    blocks.clear();
    return sections;
}
}
