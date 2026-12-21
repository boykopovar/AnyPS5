#include <relinker/parsing/Self/SelfElfBuilder.hpp>
#include <elfpatcher/general/ElfConstants.hpp>
#include <cstring>

namespace Relinker::Self {

namespace {

struct Region {
    const Segment* Owner;
    VirtualAddress Address;
    ByteCount Alignment;
    FileByteOffset Output = 0;
};

bool Empty(const Segment& segment) {
    return !segment.FileSize && (segment.Type == Elfpatcher::PT_LOAD || !segment.Source);
}

Region* CoveringRegion(std::vector<Region>& regions, const Segment& segment, SelfLookupBudget& budget) {
    for (auto& region : regions) {
        budget.ConsumeLookup();
        const auto start = region.Owner->Source;
        if (segment.Source >= start && Fits(segment.Source - start, segment.FileSize, region.Owner->FileSize))
            return &region;
    }
    return nullptr;
}

std::vector<Region> FindRegions(const Image& image, SelfLookupBudget& budget) {
    std::vector<Region> regions;
    for (const auto& segment : image.Segments) {
        if (segment.Type == Elfpatcher::PT_LOAD && segment.FileSize)
            regions.push_back({&segment, segment.MappedAddress, segment.Alignment});
    }
    for (const auto& segment : image.Segments) {
        if (segment.Type == Elfpatcher::PT_LOAD || !segment.FileSize || segment.Contained) continue;
        if (!CoveringRegion(regions, segment, budget))
            regions.push_back({&segment, segment.MappedAddress, segment.Alignment});
    }
    std::stable_sort(regions.begin(), regions.end(), [](const Region& a, const Region& b) {
        return a.Owner->Source < b.Owner->Source;
    });
    return regions;
}

std::vector<Region*> BindRegions(const Image& image, std::vector<Region>& regions, SelfLookupBudget& budget) {
    std::vector<Region*> bound(image.Segments.size());
    for (auto& region : regions) {
        if (region.Owner->Type == Elfpatcher::PT_LOAD) bound[region.Owner - image.Segments.data()] = &region;
    }
    for (std::size_t i = 0; i < image.Segments.size(); ++i) {
        const auto& segment = image.Segments[i];
        if (Empty(segment)) continue;
        auto& region = bound[i];
        if (segment.Host) region = bound[*segment.Host];
        if (!region) region = CoveringRegion(regions, segment, budget);
        if (!region || segment.Alignment <= 1) continue;
        const auto address = segment.MappedAddress - (segment.Source - region->Owner->Source);
        const auto current = std::max<ByteCount>(region->Alignment, 1);
        if ((address - region->Address) % std::min(current, segment.Alignment))
            throw RelinkerException("Incompatible SELF segment alignment");
        if (segment.Alignment > current) {
            region->Alignment = segment.Alignment;
            region->Address = address;
        }
    }
    return bound;
}

FileByteOffset OutputOffset(const Segment& segment, const Region* region) {
    if (Empty(segment))
        return segment.Type == Elfpatcher::PT_LOAD ? segment.MappedAddress % std::max<ByteCount>(segment.Alignment, 1) : 0;
    return region ? region->Output + (segment.Source - region->Owner->Source) : segment.Source;
}

ByteCount PlaceRegions(const Image& image, std::vector<Region>& regions, ByteCount limit) {
    ByteCount cursor = std::max<ByteCount>(HeaderArea, image.Table + image.Segments.size() * EntrySize);
    ByteCount remainingPadding = 64ull << 20;
    for (auto& region : regions) {
        const auto padding = (region.Address - cursor) % std::max<ByteCount>(region.Alignment, 1);
        if (padding > remainingPadding) throw RelinkerException("SELF alignment exceeds padding limit");
        remainingPadding -= padding;
        region.Output = cursor + padding;
        if (!Fits(region.Output, region.Owner->FileSize, limit)) throw RelinkerException("SELF exceeds output limit");
        cursor = region.Output + region.Owner->FileSize;
    }
    ByteCount end = cursor;
    for (const auto& segment : image.Segments) {
        if (segment.Type == Elfpatcher::PT_LOAD && !segment.FileSize)
            end = std::max(end, OutputOffset(segment, nullptr));
    }
    if (end - cursor > remainingPadding || end > limit) throw RelinkerException("SELF exceeds output limit");
    return end;
}

}

std::vector<std::uint8_t> BuildSelfElf(Bytes data, const Image& image, std::size_t limit) {
    SelfLookupBudget budget;
    auto regions = FindRegions(image, budget);
    const auto bound = BindRegions(image, regions, budget);
    std::vector<std::uint8_t> output(PlaceRegions(image, regions, std::min<ByteCount>(limit, OutputLimit(data))));
    for (const auto& region : regions) {
        const auto& segment = *region.Owner;
        const auto source = segment.ZeroFill ? segment.BackedSource : segment.Source;
        std::memcpy(output.data() + region.Output, data.data() + source, segment.FileSize - segment.ZeroFill);
    }
    auto table = image.Table;
    if (image.Phdr) table = OutputOffset(image.Segments[*image.Phdr], bound[*image.Phdr]);
    if (table < HeaderSize || !Fits(table, image.Segments.size() * EntrySize, output.size()))
        throw RelinkerException("Invalid rebuilt SELF program header table");
    std::memcpy(output.data(), data.data() + image.Inner, HeaderSize);
    std::memcpy(output.data() + 32, &table, sizeof(table));
    std::fill_n(output.data() + 40, 8, 0);
    std::fill_n(output.data() + 60, 4, 0);
    for (std::size_t i = 0; i < image.Segments.size(); ++i) {
        const auto& segment = image.Segments[i];
        ProgramHeader header = segment;
        header.Offset = OutputOffset(segment, bound[i]);
        header.PhysicalAddress = header.MappedAddress;
        if (!Fits(header.Offset, header.FileSize, output.size())) throw RelinkerException("SELF segment exceeds output");
        std::memcpy(output.data() + table + i * EntrySize, &header, EntrySize);
    }
    return output;
}

}
