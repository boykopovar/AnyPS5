#include <relinker/analysis/UnusedNidFilter.hpp>
#include <relinker/analysis/UnusedNidFilter/StrictReachability.hpp>
#include <relinker/analysis/UnusedNidFilter/EhFrameReader.hpp>
#include <relinker/parsing/ElfReader.hpp>
#include <elfpatcher/general/ElfConstants.hpp>
#include <cstring>
#include <sstream>
#include <limits>
#include <optional>

namespace Relinker {

namespace {

class StrictImage {
public:
    explicit StrictImage(const std::vector<std::uint8_t>& bytes) : bytes(bytes), reader(bytes) {
        if (bytes.size() < 64 || bytes[4] != 2 || bytes[5] != 1 || bytes[6] != 1)
            throw RelinkerException("Strict filter: expected a little-endian ELF64 image");
        const auto header = reader.ReadHeader();
        if (header.Machine != 62 || header.ProgramHeaderEntrySize != 56)
            throw RelinkerException("Strict filter: unsupported ELF machine or program header format");
        requireRange(header.ProgramHeaderOffset, static_cast<std::uint64_t>(header.ProgramHeaderCount) * 56);
        headers = reader.ReadProgramHeaders();
        for (const auto& segment : headers) {
            if (segment.Type == Elfpatcher::PT_NULL || segment.Type == Elfpatcher::PT_GNU_STACK) continue;
            requireRange(segment.Offset, segment.FileSize);
            if (segment.MemorySize > std::numeric_limits<VirtualAddress>::max() - segment.MappedAddress)
                throw RelinkerException("Strict filter: segment address overflow", segment.MappedAddress);
            if (segment.Type == 0x61000000) {
                if (hasSceDynlibData) throw RelinkerException("Strict filter: multiple PT_SCE_DYNLIBDATA segments", segment.Offset);
                hasSceDynlibData = true;
                sceTableBase = segment.Offset;
                sceTableSize = segment.FileSize;
            }
            if (segment.Type == 1 && segment.FileSize > segment.MemorySize)
                throw RelinkerException("Strict filter: invalid load segment size", segment.Offset);
            if (segment.Type != 2) continue;
            if (hasDynamic) throw RelinkerException("Strict filter: multiple dynamic segments");
            hasDynamic = true;
            bool terminated = false;
            for (std::uint64_t offset = 0; segment.FileSize - offset >= 16; offset += 16) {
                const auto tag = read<std::int64_t>(segment.Offset + offset);
                if (tag == 0) {
                    terminated = true;
                    break;
                }
                if (tag == 17 || tag == 18 || tag == 19) throw RelinkerException("Strict filter: DT_REL relocations are not supported");
                if (tag == 1 || (tag >= 0x61000000 && tag != 0x6ffffef5 && tag != 0x6100002F && tag != 0x61000031 && tag != 0x61000033 && tag != 0x61000039 && tag != 0x6100003B && tag != 0x6100003F)) continue;
                const auto value = read<std::uint64_t>(segment.Offset + offset + 8);
                const auto [entry, inserted] = tags.emplace(tag, value);
                if (!inserted && entry->second != value)
                    throw RelinkerException("Strict filter: conflicting duplicate dynamic tag", segment.Offset + offset);
            }
            if (!terminated) throw RelinkerException("Strict filter: unterminated dynamic segment", segment.Offset);
        }
    }

    UnusedNidFilter::StrictReachabilityInput Build(const std::vector<NidReference>& references, const std::vector<std::uint8_t>& text, VirtualAddress textVaddr, const std::map<VirtualAddress, VirtualAddress>& extraPointers = {}) const {
        UnusedNidFilter::StrictReachabilityInput input{text, textVaddr, {reader.ReadHeader().EntryPoint}, {}, {}, {}, {}};
        std::size_t codeSegments = 0;
        for (const auto& segment : headers) {
            if (segment.Type == 1 && (segment.Flags & 1) != 0) {
                ++codeSegments;
                if (segment.MappedAddress != textVaddr || segment.FileSize != text.size() || segment.MemorySize != segment.FileSize || (segment.Flags & 2) != 0)
                    throw RelinkerException("Strict filter: unsupported executable segment layout", segment.MappedAddress);
            }
        }
        if (codeSegments != 1) throw RelinkerException("Strict filter: requires exactly one immutable code segment");
        for (const auto& reference : references) {
            if (reference.RelocationTypeValue != 1 && reference.RelocationTypeValue != 6 && reference.RelocationTypeValue != 7)
                throw RelinkerException("Strict filter: unsupported imported relocation", reference.RelocationAddress);
            if (reference.RelocationAddress > std::numeric_limits<VirtualAddress>::max() - 8)
                throw RelinkerException("Strict filter: imported slot address overflow", reference.RelocationAddress);
            if (!input.ImportSlots.insert(reference.RelocationAddress).second)
                throw RelinkerException("Strict filter: duplicate imported slot", reference.RelocationAddress);
        }
        input.TlsModeled = true;
        for (const auto& segment : headers) {
            if (segment.Type != Elfpatcher::PT_TLS) continue;
            if (segment.MemorySize > std::numeric_limits<VirtualAddress>::max() - segment.MappedAddress)
                throw RelinkerException("Strict filter: PT_TLS segment address overflow", segment.MappedAddress);
            input.TlsImages.push_back({segment.MappedAddress, segment.MappedAddress + segment.MemorySize});
        }

        const auto relaAddress = value(7, 0x6100002F);
        const auto relaSize = value(8, 0x61000031);
        if (relaAddress.has_value() != relaSize.has_value()) throw RelinkerException("Strict filter: incomplete relocation table metadata");
        if (const auto entrySize = value(9, 0x61000033); entrySize && *entrySize != 24)
            throw RelinkerException("Strict filter: invalid RELA entry size");
        if (relaAddress) {
            if (value(9, 0x61000033) != 24 || *relaSize % 24 != 0)
                throw RelinkerException("Strict filter: invalid RELA entry size");
            const auto rela = table(7, 0x6100002F, *relaSize);
            for (std::uint64_t offset = 0; offset < *relaSize; offset += 24) {
                const auto slot = read<std::uint64_t>(*rela + offset);
                const auto info = read<std::uint64_t>(*rela + offset + 8);
                if (static_cast<std::uint32_t>(info) != 8) continue;
                if (const auto symbol = info >> 32; symbol != 0) {
                    const auto size = tags.find(0x6100003F);
                    if (size == tags.end())
                        throw RelinkerException("Strict filter: relative relocation has a symbol", slot);
                    if (size->second % 24 != 0)
                        throw RelinkerException("Strict filter: invalid symbol table size");
                    if (size->second / 24 > bytes.size() / 24)
                        throw RelinkerException("Strict filter: symbol count exceeds image size");
                    const auto symbols = table(6, 0x61000039, size->second);
                    if (!symbols || symbol >= size->second / 24 || (read<std::uint8_t>(*symbols + symbol * 24 + 4) & 15) != 3 || read<std::uint64_t>(*symbols + symbol * 24 + 8) != 0)
                        throw RelinkerException("Strict filter: relative relocation has a symbol", slot);
                }
                const auto target = read<std::uint64_t>(*rela + offset + 16);
                if (target > static_cast<std::uint64_t>(std::numeric_limits<std::int64_t>::max()))
                    throw RelinkerException("Strict filter: relative relocation target address is negative", slot);
                const auto [recorded, inserted] = input.Pointers.emplace(slot, target);
                if (input.ImportSlots.contains(slot) || (!inserted && recorded->second != target))
                    throw RelinkerException("Strict filter: overlapping pointer relocations", slot);

            }
        }
        for (const auto& [slot, target] : extraPointers) {
            if (slot > std::numeric_limits<VirtualAddress>::max() - 8)
                throw RelinkerException("Strict filter: pointer slot address overflow", slot);
            const auto [recorded, inserted] = input.Pointers.emplace(slot, target);
            if (input.ImportSlots.contains(slot) || (!inserted && recorded->second != target))
                throw RelinkerException("Strict filter: overlapping pointer relocations", slot);
        }

        for (const auto tag : {12, 13}) {
            if (const auto entry = value(tag, 0x60000000 + tag); entry && *entry != 0) input.Entries.push_back(*entry);
        }
        for (const auto& [addressTag, sizeTag] : {std::pair{25, 27}, std::pair{26, 28}, std::pair{32, 33}}) {
            const auto array = value(addressTag, 0x60000000 + addressTag);
            const auto size = value(sizeTag, 0x60000000 + sizeTag);
            if (size && !array) throw RelinkerException("Strict filter: incomplete constructor array metadata");
            if (!size || *size == 0) continue;
            if (*size % 8 != 0) throw RelinkerException("Strict filter: invalid constructor array size", *array);
            if (*size > std::numeric_limits<VirtualAddress>::max() - *array)
                throw RelinkerException("Strict filter: constructor array address overflow", *array);
            for (std::uint64_t offset = 0; offset < *size; offset += 8) {
                const auto slot = *array + offset;
                const auto position = input.Pointers.find(slot);
                const auto entry = position == input.Pointers.end() ? read<std::uint64_t>(fileOffset(slot, 8)) : position->second;
                if (entry != 0 && entry != std::numeric_limits<std::uint64_t>::max()) input.Entries.push_back(entry);
            }
        }

        const auto symbolsAddress = value(6, 0x61000039);
        if (symbolsAddress) {
            if (value(11, 0x6100003B) != 24) throw RelinkerException("Strict filter: invalid symbol entry size");
            std::uint64_t count = 0;
            std::optional<MappedRange> symbolsMapping;
            if (const auto size = tags.find(0x6100003F); size != tags.end()) {
                if (size->second % 24 != 0) throw RelinkerException("Strict filter: invalid symbol table size");
                count = size->second / 24;
            } else if (const auto hash = tags.find(4); hash != tags.end()) {
                const auto hashOffset = fileOffset(hash->second, 8);
                const auto nbucket = read<std::uint32_t>(hashOffset);
                const auto nchain = read<std::uint32_t>(hashOffset + 4);
                if (nbucket == 0 || nchain == 0)
                    throw RelinkerException("Strict filter: invalid SysV hash header", hash->second);
                if (static_cast<std::uint64_t>(nbucket) > (std::numeric_limits<std::uint32_t>::max() - 8) / 4 ||
                    static_cast<std::uint64_t>(nchain) > (std::numeric_limits<std::uint32_t>::max() - 8 - static_cast<std::uint64_t>(nbucket) * 4) / 4)
                    throw RelinkerException("Strict filter: invalid SysV hash geometry", hash->second);
                const std::uint64_t hashSize = 8 + static_cast<std::uint64_t>(nbucket) * 4 + static_cast<std::uint64_t>(nchain) * 4;
                const auto start = fileOffset(hash->second, hashSize);
                for (std::uint64_t index = 0; index < nbucket; ++index) {
                    const auto bucket = read<std::uint32_t>(start + 8 + index * 4);
                    if (bucket >= nchain)
                        throw RelinkerException("Strict filter: invalid SysV hash bucket index", hash->second);
                }
                for (std::uint64_t index = 0; index < nchain; ++index) {
                    const auto chain = read<std::uint32_t>(start + 8 + static_cast<std::uint64_t>(nbucket) * 4 + index * 4);
                    if (chain >= nchain)
                        throw RelinkerException("Strict filter: invalid SysV hash chain index", hash->second);
                }
                count = nchain;
            } else if (const auto gnuHash = tags.find(0x6ffffef5); gnuHash != tags.end()) {
                const auto gnuAddress = gnuHash->second;
                const auto header = fileOffset(gnuAddress, 16);
                const auto bucketCount = read<std::uint32_t>(header);
                const auto firstSymbol = read<std::uint32_t>(header + 4);
                const auto bloomCount = read<std::uint32_t>(header + 8);
                if (bucketCount == 0 || bloomCount == 0 || firstSymbol == 0)
                    throw RelinkerException("Strict filter: invalid GNU hash header", gnuAddress);
                if (static_cast<std::uint64_t>(bloomCount) > (std::numeric_limits<std::uint32_t>::max() - 16) / 8 ||
                    static_cast<std::uint64_t>(bucketCount) > (std::numeric_limits<std::uint32_t>::max() - 16 - static_cast<std::uint64_t>(bloomCount) * 8) / 4)
                    throw RelinkerException("Strict filter: invalid GNU hash geometry", gnuAddress);
                const std::uint64_t bucketOffset = 16 + static_cast<std::uint64_t>(bloomCount) * 8;
                const auto chainOffset = bucketOffset + static_cast<std::uint64_t>(bucketCount) * 4;
                if (chainOffset > std::numeric_limits<std::uint64_t>::max() - gnuAddress)
                    throw RelinkerException("Strict filter: invalid GNU hash header", gnuAddress);
                const auto start = fileOffset(gnuAddress, chainOffset);
                std::uint64_t lastBucket = 0;
                for (std::uint64_t index = 0; index < bucketCount; ++index) {
                    const auto bucket = read<std::uint32_t>(start + bucketOffset + index * 4);
                    if (bucket != 0 && bucket < firstSymbol)
                        throw RelinkerException("Strict filter: invalid GNU hash bucket", gnuAddress);
                    lastBucket = std::max(lastBucket, static_cast<std::uint64_t>(bucket));
                }
                if (lastBucket != 0) {
                    count = lastBucket;
                    for (;;) {
                        if (count - firstSymbol > (std::numeric_limits<std::uint64_t>::max() - chainOffset) / 4)
                            throw RelinkerException("Strict filter: invalid GNU hash chain", gnuAddress);
                        const auto offset = chainOffset + (count - firstSymbol) * 4;
                        if (offset > std::numeric_limits<std::uint64_t>::max() - gnuAddress)
                            throw RelinkerException("Strict filter: invalid GNU hash chain", gnuAddress);
                        const auto chain = read<std::uint32_t>(fileOffset(gnuAddress + offset, 4));
                        ++count;
                        if (count > std::numeric_limits<std::uint32_t>::max() || count > bytes.size() / 24)
                            throw RelinkerException("Strict filter: invalid GNU hash chain", gnuAddress);
                        if (chain & 1) break;
                    }
                } else {
                    if (firstSymbol > bytes.size() / 24)
                        throw RelinkerException("Strict filter: symbol count exceeds image size");
                    symbolsMapping = tableRange(6, 0x61000039, static_cast<std::uint64_t>(firstSymbol) * 24);
                    count = reader.ReadDynamicSymbolCount(symbolsMapping->Offset, firstSymbol);
                }
            } else {
                throw RelinkerException("Strict filter: cannot establish dynamic symbol table bounds");
            }
            if (count > bytes.size() / 24) throw RelinkerException("Strict filter: symbol count exceeds image size");
            const auto symbolsSize = count * 24;
            std::uint64_t symbols = 0;
            if (symbolsMapping) {
                if (symbolsSize > symbolsMapping->Available) {
                    if (tags.contains(0x61000039)) {
                        if (hasSceDynlibData)
                            throw RelinkerException("Strict filter: SCE table is outside PT_SCE_DYNLIBDATA", symbolsMapping->Offset);
                        throw RelinkerException("Strict filter: file range out of bounds", symbolsMapping->Offset);
                    }
                    throw RelinkerException("Strict filter: virtual range is not file-backed", *symbolsAddress);
                }
                requireRange(symbolsMapping->Offset, symbolsSize);
                symbols = symbolsMapping->Offset;
            } else {
                symbols = *table(6, 0x61000039, symbolsSize);
            }
            for (std::uint64_t index = 0; index < count; ++index) {
                const auto position = symbols + index * 24;
                const auto section = read<std::uint16_t>(position + 6);
                const auto info = read<std::uint8_t>(position + 4);
                const auto type = info & 15;
                if (type == 10) throw RelinkerException("Strict filter: IFUNC resolver is not modeled", position);
                if (section == 0 || section == Elfpatcher::SHN_ABS || (info >> 4) == 0 || type != 2) continue;
                input.Entries.push_back(read<std::uint64_t>(position + 8));
            }
        }
        input.Functions = UnusedNidFilter::ReadExceptionFunctions(bytes, headers, input.Pointers, input.ImportSlots);
        for (const auto& segment : headers) {
            if (segment.Type != 1 || (segment.Flags & 1) != 0 || (segment.Flags & 6) == 0 || segment.FileSize == 0) continue;
            input.Data.push_back({segment.MappedAddress, reader.ReadSegment(segment)});
        }
        return input;
    }

private:
    const std::vector<std::uint8_t>& bytes;
    ElfReader reader;
    std::vector<ProgramHeader> headers;
    std::map<std::int64_t, std::uint64_t> tags;
    std::uint64_t sceTableBase = 0;
    std::uint64_t sceTableSize = 0;
    bool hasSceDynlibData = false;
    bool hasDynamic = false;

    void requireRange(std::uint64_t offset, std::uint64_t size) const {
        if (offset > bytes.size() || size > bytes.size() - offset) throw RelinkerException("Strict filter: file range out of bounds", offset);
    }

    template<typename TValue>
    TValue read(std::uint64_t offset) const {
        requireRange(offset, sizeof(TValue));
        TValue result;
        std::memcpy(&result, bytes.data() + offset, sizeof(result));
        return result;
    }

    struct MappedRange {
        std::uint64_t Offset = 0;
        std::uint64_t Available = 0;
    };

    MappedRange fileRange(VirtualAddress address, std::uint64_t size) const {
        for (const auto& segment : headers)
            if (segment.Type == 1 && address >= segment.MappedAddress && address - segment.MappedAddress <= segment.FileSize && size <= segment.FileSize - (address - segment.MappedAddress)) {
                const auto offsetInSegment = address - segment.MappedAddress;
                return {segment.Offset + offsetInSegment, segment.FileSize - offsetInSegment};
            }
        throw RelinkerException("Strict filter: virtual range is not file-backed", address);
    }

    std::uint64_t fileOffset(VirtualAddress address, std::uint64_t size) const {
        return fileRange(address, size).Offset;
    }

    std::optional<std::uint64_t> value(std::int64_t standardTag, std::int64_t osTag) const {
        const auto standard = tags.find(standardTag);
        const auto os = tags.find(osTag);
        if (standard != tags.end() && os != tags.end()) throw RelinkerException("Strict filter: conflicting standard and OS dynamic tags");
        if (standard != tags.end()) return standard->second;
        if (os != tags.end()) return os->second;
        return std::nullopt;
    }

    std::optional<MappedRange> tableRange(std::int64_t standardTag, std::int64_t osTag, std::uint64_t size) const {
        const auto address = value(standardTag, osTag);
        if (!address) return std::nullopt;
        if (!tags.contains(osTag)) return fileRange(*address, size);
        if (*address > std::numeric_limits<std::uint64_t>::max() - sceTableBase)
            throw RelinkerException("Strict filter: SCE table file offset overflow", *address);
        if (hasSceDynlibData && (*address > sceTableSize || size > sceTableSize - *address))
            throw RelinkerException("Strict filter: SCE table is outside PT_SCE_DYNLIBDATA", sceTableBase + *address);
        const auto offset = sceTableBase + *address;
        requireRange(offset, size);
        return MappedRange{offset, hasSceDynlibData ? sceTableSize - *address : bytes.size() - offset};
    }

    std::optional<std::uint64_t> table(std::int64_t standardTag, std::int64_t osTag, std::uint64_t size) const {
        const auto range = tableRange(standardTag, osTag, size);
        return range ? std::optional<std::uint64_t>{range->Offset} : std::nullopt;
    }
};

class StrictNidFilter : public IUnusedNidFilter {
    Domain::IProgress& progress;

public:
    explicit StrictNidFilter(Domain::IProgress& progress) : progress(progress) {}
    std::vector<NidReference> Filter(const std::vector<NidReference>& nidRefs, const std::vector<std::uint8_t>& elfBytes, const std::vector<std::uint8_t>& textSection, VirtualAddress textVAddr, const std::vector<VirtualAddress>&, const std::map<VirtualAddress, VirtualAddress>& extraPointers) override {
        const StrictImage image(elfBytes);
        const auto input = image.Build(nidRefs, textSection, textVAddr, extraPointers);
        const auto analysis = UnusedNidFilter::AnalyzeStrictReachability(input);
        std::vector<NidReference> result;
        result.reserve(nidRefs.size());
        for (const auto& reference : nidRefs) {
            const bool onlyIndirect = reference.RelocationTypeValue == Elfpatcher::R_X86_64_64 && !analysis.DirectImportSlots.contains(reference.RelocationAddress);
            if (onlyIndirect || analysis.ImportSlots.contains(reference.RelocationAddress)) result.push_back(reference);
        }
        { std::ostringstream message; message << "Strict reachability: " << analysis.InstructionCount << " instructions; conservative indirect transfers=" << analysis.IndirectTransfers << "\n"; progress.Message(message.str()); }
        { std::ostringstream message; message << "Function graph: " << analysis.LiveRegions << "/" << analysis.TotalRegions << " live regions; address-taken roots=" << analysis.AddressTakenRoots << "; unwind functions=" << input.Functions.size() << "\n"; progress.Message(message.str()); }
        return result;
    }
};

}

std::shared_ptr<IUnusedNidFilter> MakeStrictUnusedNidFilter(Domain::IProgress& progress) {
    return std::make_shared<StrictNidFilter>(progress);
}

}
