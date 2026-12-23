#include <relinker/parsing/Self/SelfSegmentLayout.hpp>
#include <elfpatcher/general/ElfConstants.hpp>
#include <array>
#include <cmath>

namespace Relinker::Self {

using namespace Elfpatcher;

namespace {

constexpr std::uint32_t VersionSegment = 0x6fffff01;
constexpr std::uint64_t HasSegment = 0x800;

void PlaceRecords(Bytes data, Image& image, const std::vector<std::size_t>& loads, SelfLookupBudget& budget) {
    auto& segments = image.Segments;
    for (const auto& record : image.Records) {
        const auto target = record.Flags >> 20;
        if (!(record.Flags & HasSegment) || target >= segments.size()) continue;
        auto& segment = segments[target];
        if (segment.Placed || segment.FileSize != record.Size) continue;
        segment.Source = record.Source;
        segment.Placed = segment.Recorded = true;
    }
    for (auto index : loads) {
        auto& load = segments[index];
        if (!load.FileSize) continue;
        if (!load.Placed) {
            for (auto& record : image.Records) {
                if (record.Used || (record.Flags & HasSegment) || record.Size != load.FileSize) continue;
                load.Source = record.Source;
                record.Used = true;
                break;
            }
        }
        if (!Fits(load.Source, load.FileSize, data.size())) throw RelinkerException("SELF load exceeds input");
    }
    std::vector<std::size_t> recorded;
    for (std::size_t i = 0; i < segments.size(); ++i) {
        const auto& segment = segments[i];
        if (segment.Recorded && !segment.MappedAddress && segment.Type != PT_LOAD) recorded.push_back(i);
    }
    const Segment* last = nullptr;
    for (auto& segment : segments) {
        if (segment.MappedAddress || segment.Type == PT_LOAD || !segment.FileSize) continue;
        if (segment.Recorded) {
            if (!last || segment.Offset > last->Offset) last = &segment;
            continue;
        }
        if (segment.Type != PT_INTERP && segment.Type != PT_DYNAMIC) continue;
        const Segment* parent = nullptr;
        for (auto index : segment.Type == PT_INTERP ? loads : recorded) {
            budget.ConsumeLookup();
            const auto& other = segments[index];
            if (segment.Offset < other.Offset || !Fits(segment.Offset - other.Offset, segment.FileSize, other.FileSize)) continue;
            if (!parent || other.FileSize < parent->FileSize) parent = &other;
        }
        if (!parent) continue;
        segment.Placed = true;
        segment.Source = parent->Source + (segment.Offset - parent->Offset);
        if (segment.Type == PT_INTERP) segment.Host = parent - segments.data();
        else segment.Contained = true;
    }
    if (!last) return;
    std::vector<Segment*> trailing;
    for (auto& segment : segments) {
        if (!segment.Placed && !segment.MappedAddress && segment.Type != PT_LOAD &&
            segment.FileSize && segment.Offset > last->Offset) trailing.push_back(&segment);
    }
    std::stable_sort(trailing.begin(), trailing.end(), [](auto a, auto b) { return a->Offset < b->Offset; });
    auto cursor = last->Source + last->FileSize;
    for (auto* segment : trailing) {
        segment->Placed = true;
        if (segment->Type == PT_NOTE) {
            segment->Source = segment->FileSize = 0;
        } else if (Fits(cursor, segment->FileSize, data.size())) {
            segment->Source = cursor;
            cursor += segment->FileSize;
        } else {
            if (segment->Type != VersionSegment) throw RelinkerException("Trailing SELF segment exceeds input");
            segment->Source = segment->FileSize = 0;
            cursor = data.size();
        }
    }
}

void MapLoads(Bytes data, Image& image, const std::vector<std::size_t>& loads, SelfLookupBudget& budget) {
    const Segment* tail = nullptr;
    ByteCount extra = 0;
    for (auto& segment : image.Segments) {
        if (segment.Type == PT_LOAD || segment.Type == PT_NULL) continue;
        const auto type = segment.Type;
        if (!segment.Placed && !segment.MappedAddress && type != PT_PHDR && type != PT_DYNAMIC && type != PT_TLS) {
            if (!segment.FileSize) continue;
            if (tail && segment.Offset < tail->Offset) {
                const auto delta = tail->Offset - segment.Offset;
                if (delta > tail->Source) throw RelinkerException("Negative SELF segment offset");
                segment.Source = tail->Source - delta;
            } else if (tail) {
                segment.Source = std::min<ByteCount>(data.size(), tail->Source) +
                    std::min<ByteCount>(data.size(), segment.Offset - tail->Offset);
            }
            segment.Source = std::min<ByteCount>(data.size(), segment.Source);
            const auto keep = data.size() - segment.Source;
            if (segment.FileSize > keep && type != PT_NOTE && type != VersionSegment)
                throw RelinkerException("SELF segment exceeds input");
            segment.FileSize = std::min<ByteCount>(segment.FileSize, keep);
            segment.MemorySize = std::min<ByteCount>(segment.MemorySize, keep);
            continue;
        }
        std::optional<std::size_t> host;
        for (auto it = loads.rbegin(); it != loads.rend(); ++it) {
            budget.ConsumeLookup();
            const auto index = *it;
            const auto& load = image.Segments[index];
            if (!load.MemorySize || segment.MappedAddress < load.MappedAddress) continue;
            const auto delta = segment.MappedAddress - load.MappedAddress;
            if (delta < load.MemorySize || (!segment.FileSize && delta == load.MemorySize)) {
                host = index;
                break;
            }
        }
        if (!host && !segment.Placed) {
            if (segment.FileSize) throw RelinkerException("SELF segment is outside PT_LOAD");
            segment.Source = 0;
            continue;
        }
        if (host) {
            const auto& load = image.Segments[*host];
            const auto delta = segment.MappedAddress - load.MappedAddress;
            if (load.FileSize && Fits(delta, segment.FileSize, load.FileSize)) {
                if (!segment.Placed) segment.Source = load.Source + delta;
                if (segment.Source == load.Source + delta) segment.Host = host;
            } else if (!segment.Placed) {
                if (!segment.FileSize) {
                    segment.Source = 0;
                    continue;
                }
                if (type != PT_TLS || !Fits(delta, segment.FileSize, load.MemorySize))
                    throw RelinkerException("SELF segment exceeds file-backed load range");
                if (!Fits(extra, segment.FileSize, OutputLimit(data))) throw RelinkerException("SELF TLS exceeds output limit");
                segment.Source = data.size() + extra;
                const auto backed = delta < load.FileSize ? load.FileSize - delta : 0;
                segment.ZeroFill = segment.FileSize - backed;
                segment.BackedSource = backed ? load.Source + delta : 0;
                extra += segment.FileSize;
                continue;
            }
        }
        if ((!segment.Placed || segment.FileSize) && (!tail || segment.Offset > tail->Offset)) tail = &segment;
    }
}

double SegmentEntropy(Bytes bytes) {
    std::array<std::size_t, 256> counts{};
    for (auto byte : bytes) ++counts[byte];
    double entropy = 0;
    for (auto count : counts) {
        if (!count) continue;
        const double probability = static_cast<double>(count) / bytes.size();
        entropy -= probability * std::log2(probability);
    }
    return entropy;
}

void CheckDecrypted(Bytes data, const Image& image) {
    ByteCount total = 0;
    ByteCount encrypted = 0;
    bool code = false;
    bool all = true;
    for (const auto& segment : image.Segments) {
        if (segment.Type != PT_LOAD || !segment.FileSize) continue;
        total += segment.FileSize;
        const auto bytes = data.subspan(segment.Source, segment.FileSize);
        const auto length = std::min<std::size_t>(bytes.size(), 0x10000);
        const auto end = bytes.size() - length;
        if (SegmentEntropy(bytes.first(length)) < 7.5 ||
            (end && (SegmentEntropy(bytes.subspan(end / 2, length)) < 7.5 || SegmentEntropy(bytes.last(length)) < 7.5))) {
            all = false;
            continue;
        }
        if (segment.Flags & PF_X) code = true;
        if (segment.FileSize >= 0x1000) encrypted += segment.FileSize;
    }
    if ((total && all) || (code && encrypted > total / 2))
        throw RelinkerException("SELF load segments look encrypted; provide a decrypted SELF or ELF");
}

}

void PlaceSelfSegments(Bytes data, Image& image) {
    std::vector<std::size_t> loads;
    for (std::size_t i = 0; i < image.Segments.size(); ++i)
        if (image.Segments[i].Type == PT_LOAD) loads.push_back(i);
    SelfLookupBudget budget;
    PlaceRecords(data, image, loads, budget);
    MapLoads(data, image, loads, budget);
    for (const auto& segment : image.Segments) {
        if (segment.ZeroFill || (segment.Type == PT_LOAD && !segment.FileSize)) continue;
        if (!Fits(segment.Source, segment.FileSize, data.size())) throw RelinkerException("SELF segment exceeds input");
    }
    if (image.Phdr) {
        const auto& phdr = image.Segments[*image.Phdr];
        const auto size = image.Segments.size() * EntrySize;
        if (!phdr.Host || !std::ranges::equal(data.subspan(phdr.Source, size), data.subspan(image.Inner + image.Table, size)))
            throw RelinkerException("SELF PT_PHDR does not map the program header table");
    }
    CheckDecrypted(data, image);
}

}
