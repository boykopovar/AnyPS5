#include <relinker/pipeline/RelinkerPipeline.hpp>
#include <elfpatcher/general/ElfConstants.hpp>
#include <relinker/analysis/PathconfImport.hpp>
#include <relinker/analysis/UnusedNidFilter/PltCompactor.hpp>
#include <relinker/analysis/UnusedNidFilter/EhFrameReader.hpp>
#include <relinker/analysis/SceCodeExtent.hpp>
#include <relinker/analysis/ReplacedPltStubs.hpp>
#include <algorithm>
#include <iterator>
#include <sstream>

#include <cstring>
#include <limits>
#include <map>
#include <set>
#include <tuple>
#include <utility>
#include <domain/ImportModule.hpp>
#include <relinker/parsing/RelrRelocations.hpp>

namespace Relinker {

using namespace Elfpatcher;

namespace {

constexpr std::uint16_t kEtNone = 0;
constexpr std::uint16_t kEtRel = 1;
constexpr std::uint16_t kEtCore = 4;
constexpr std::uint16_t kEtSceDynExec = 0xfe10;
constexpr std::uint16_t kEtSceDynamic = 0xfe18;

constexpr std::uint64_t RelocationWidth(const std::uint32_t type) {
    return type == R_X86_64_PC32 || type == R_X86_64_32 ? 4 : 8;
}

const NidReference* FindPathconfImport(const std::vector<NidReference>& nidRefs) {
    const NidReference* candidate = nullptr;
    for (const auto& ref : nidRefs) {
        if (ref.Addend != 0 || !IsPathconfImportLibrary(ref.Library) || !IsPathconfImportSymbolType(ref.SymbolType) || !IsPathconfImportName(ref.Nid))
            continue;
        const unsigned rank = PathconfRelocationRank(ref.RelocationTypeValue);
        if (rank == 0)
            continue;
        if (!candidate || rank > PathconfRelocationRank(candidate->RelocationTypeValue))
            candidate = &ref;
    }
    return candidate;
}

}

RelinkerPipeline::RelinkerPipeline(std::shared_ptr<IElfReader> elfReader, std::shared_ptr<ISyscallScanner> syscallScanner, std::shared_ptr<ICallSiteResolver> callSiteResolver, std::shared_ptr<IValidationPolicy> validationPolicy, std::shared_ptr<ISysVDynamicSectionBuilder> dynamicSectionBuilder, std::shared_ptr<IUnusedNidFilter> unusedNidFilter, std::uint32_t unusedFilterLevel, Domain::IProgress& progress, const bool functionSymbolRoots, const bool lazyBinding, std::optional<std::vector<CodeRange>> dataTables, const bool preserveExecutablePreinit, const bool rejectDuplicateExecutableExports)
    : elfReader(std::move(elfReader))
    , syscallScanner(std::move(syscallScanner))
    , callSiteResolver(std::move(callSiteResolver))
    , validationPolicy(std::move(validationPolicy))
    , dynamicSectionBuilder(std::move(dynamicSectionBuilder))
    , unusedNidFilter(std::move(unusedNidFilter))
    , unusedFilterLevel(unusedFilterLevel)
    , progress(progress)
    , functionSymbolRoots(functionSymbolRoots)
    , lazyBinding(lazyBinding)
    , rejectDuplicateExecutableExports(rejectDuplicateExecutableExports)
    , knownDataTables(std::move(dataTables))
    , preserveExecutablePreinit(preserveExecutablePreinit)
{
    if (!this->elfReader || !this->syscallScanner || !this->callSiteResolver || !this->validationPolicy || !this->dynamicSectionBuilder || !this->unusedNidFilter) throw RelinkerException("Missing relinker pipeline dependency");
    if (unusedFilterLevel > 2) throw RelinkerException("Unused NID filter level must be 0, 1 or 2");
}

std::string RelinkerPipeline::relocationTypeName(std::uint32_t type) {
    switch (type) {
        case 1: return "R_X86_64_64";
        case 2: return "R_X86_64_PC32";
        case 6: return "R_X86_64_GLOB_DAT";
        case 7: return "R_X86_64_JUMP_SLOT";
        case 10: return "R_X86_64_32";
        case 16: return "R_X86_64_DTPMOD64";
        case 17: return "R_X86_64_DTPOFF64";
        case 18: return "R_X86_64_TPOFF64";
        default: {
            std::ostringstream oss;
            oss << "UNKNOWN(" << type << ")";
            return oss.str();
        }
    }
}

RelinkResult RelinkerPipeline::Relink() {
    const ElfHeader elfHeader = elfReader->ReadHeader();
    const auto inputType = elfHeader.Type;
    if (inputType == kEtRel)
        throw RelinkerException("ET_REL relocatable inputs are not supported");
    if (inputType == kEtNone)
        throw RelinkerException("ET_NONE inputs do not specify an ELF object type");
    if (inputType == kEtCore)
        throw RelinkerException("ET_CORE core dumps are not executable images");
    if (inputType == ET_EXEC)
        throw RelinkerException("ET_EXEC inputs are linked at fixed addresses; conversion requires a position-independent image", 0x10);
    if (inputType != ET_DYN && inputType != kEtSceDynExec && inputType != kEtSceDynamic) {
        std::ostringstream message;
        message << "Unsupported ELF object type 0x" << std::hex << inputType << ": expected ET_DYN, 0xfe10 or 0xfe18";
        throw RelinkerException(message.str(), 0x10);
    }

    auto programHeaders = elfReader->ReadProgramHeaders();

    std::vector<std::uint8_t> textSection;
    VirtualAddress textVAddr = 0;
    std::vector<std::tuple<std::vector<std::uint8_t>, VirtualAddress, FileByteOffset>> executableSegments;
    VirtualAddress gotVAddr = 0;
    ByteCount gotSize = 0;

    for (const auto& ph : programHeaders) {
        if (ph.Type == PT_LOAD && (ph.Flags & ~7u) != 0)
            throw RelinkerException("Unsupported PT_LOAD permission flags", ph.Offset);
        if (ph.Type == PT_LOAD && (ph.Flags & PF_X) != 0) {
            auto segment = elfReader->ReadSegment(ph);
            if (!segment.empty()) {
                if (executableSegments.empty()) {
                    if (unusedFilterLevel != 0) textSection = segment;
                    textVAddr = ph.MappedAddress;
                }
                executableSegments.emplace_back(std::move(segment), ph.MappedAddress, ph.Offset);
            }
        }
    }

    FileByteOffset sceTableBase = 0;
    ByteCount sceTableSize = 0;
    bool hasSceDynlibData = false;
    for (const auto& ph : programHeaders) {
        if (ph.Type != PT_SCE_DYNLIBDATA)
            continue;
        if (hasSceDynlibData)
            throw RelinkerException("Multiple PT_SCE_DYNLIBDATA segments", ph.Offset);
        hasSceDynlibData = true;
        sceTableBase = ph.Offset;
        sceTableSize = ph.FileSize;
    }

    std::vector<DynamicTag> dynTags;
    bool hasDynamicSegment = false;

    for (const auto& ph : programHeaders) {
        if (ph.Type != PT_DYNAMIC)
            continue;
        if (hasDynamicSegment)
            throw RelinkerException("Multiple PT_DYNAMIC segments", ph.Offset);

        hasDynamicSegment = true;
        dynTags = elfReader->ReadDynamicTags(ph);
    }

    if (!hasDynamicSegment)
        throw RelinkerException("No PT_DYNAMIC segment found");

    const std::vector<std::uint8_t>& raw = elfReader->GetRawBytes();

    bool hasEhFrameSegment = false;
    for (const auto& ph : programHeaders) {
        if (ph.Type != PT_GNU_EH_FRAME)
            continue;
        if (hasEhFrameSegment)
            throw RelinkerException("Multiple PT_GNU_EH_FRAME segments", ph.Offset);
        hasEhFrameSegment = true;
    }

    auto hasTag = [&](const std::int64_t tag) {
        for (const auto& t : dynTags)
            if (t.Tag == tag)
                return true;
        return false;
    };

    auto getTagValue = [&](const std::int64_t tag) -> std::uint64_t {
        const char* name = "unknown";
        switch (tag) {
        case DT_OS_STRTAB: name = "DT_OS_STRTAB"; break;
        case DT_STRTAB: name = "DT_STRTAB"; break;
        case DT_OS_STRSZ: name = "DT_OS_STRSZ"; break;
        case DT_STRSZ: name = "DT_STRSZ"; break;
        case DT_OS_SYMTAB: name = "DT_OS_SYMTAB"; break;
        case DT_SYMTAB: name = "DT_SYMTAB"; break;
        case DT_OS_SYMENT: name = "DT_OS_SYMENT"; break;
        case DT_SYMENT: name = "DT_SYMENT"; break;
        case DT_OS_PLTGOT: name = "DT_OS_PLTGOT"; break;
        case DT_PLTGOT: name = "DT_PLTGOT"; break;
        case DT_OS_PLTREL: name = "DT_OS_PLTREL"; break;
        case DT_PLTREL: name = "DT_PLTREL"; break;
        case DT_OS_PLTRELSZ: name = "DT_OS_PLTRELSZ"; break;
        case DT_PLTRELSZ: name = "DT_PLTRELSZ"; break;
        case DT_OS_JMPREL: name = "DT_OS_JMPREL"; break;
        case DT_JMPREL: name = "DT_JMPREL"; break;
        case DT_OS_RELA: name = "DT_OS_RELA"; break;
        case DT_RELA: name = "DT_RELA"; break;
        case DT_OS_RELASZ: name = "DT_OS_RELASZ"; break;
        case DT_RELASZ: name = "DT_RELASZ"; break;
        case DT_OS_RELAENT: name = "DT_OS_RELAENT"; break;
        case DT_RELAENT: name = "DT_RELAENT"; break;
        case DT_OS_SYMTABSZ: name = "DT_OS_SYMTABSZ"; break;
        case DT_PREINIT_ARRAY: name = "DT_PREINIT_ARRAY"; break;
        case DT_PREINIT_ARRAYSZ: name = "DT_PREINIT_ARRAYSZ"; break;
        }
        std::optional<std::uint64_t> value;
        for (const auto& t : dynTags) {
            if (t.Tag != tag)
                continue;
            if (value && *value != t.Value)
                throw RelinkerException(std::string("Conflicting duplicate ") + name + " tags");
            value = t.Value;
        }
        if (value)
            return *value;
        std::ostringstream message;
        message << "Required dynamic tag " << name << " (0x" << std::hex << tag << ") not found";
        throw RelinkerException(message.str());
    };

    auto requireExactlyOneOf = [&](const std::int64_t osTag, const std::int64_t sysvTag, const char* name) {
        const bool hasOs = hasTag(osTag);
        const bool hasSysv = hasTag(sysvTag);
        if (hasOs && hasSysv)
            throw RelinkerException(std::string("Both DT_OS_ and DT_ variants present for ") + name);
        if (!hasOs && !hasSysv) {
            std::ostringstream message;
            message << "Neither DT_OS_ nor DT_ variant present for " << name << " (tags 0x" << std::hex << osTag << " and 0x" << sysvTag << ")";
            throw RelinkerException(message.str());
        }
        return hasOs;
    };

    auto readAsOffset = [&](const std::int64_t osTag, const std::int64_t sysvTag, const char* name) -> FileByteOffset {
        if (requireExactlyOneOf(osTag, sysvTag, name)) {
            const std::uint64_t value = getTagValue(osTag);
            if (value > std::numeric_limits<FileByteOffset>::max() - sceTableBase)
                throw RelinkerException(std::string("Adding PT_SCE_DYNLIBDATA base to ") + name + " overflows", value);
            return sceTableBase + value;
        }
        return elfReader->TranslateVirtualAddress(getTagValue(sysvTag));
    };

    auto readAsSize = [&](const std::int64_t osTag, const std::int64_t sysvTag, const char* name) -> ByteCount {
        requireExactlyOneOf(osTag, sysvTag, name);
        return hasTag(osTag) ? getTagValue(osTag) : getTagValue(sysvTag);
    };

    auto validateSceTableRange = [&](const std::int64_t osTag, const FileByteOffset offset, const ByteCount size, const char* name) {
        if (!hasSceDynlibData || !hasTag(osTag)) return;
        if (size == 0 || offset > raw.size() || size > raw.size() - offset) return;
        if (offset < sceTableBase || offset - sceTableBase > sceTableSize || size > sceTableSize - (offset - sceTableBase))
            throw RelinkerException(std::string(name) + " is outside PT_SCE_DYNLIBDATA", offset);
    };

    const bool hasPltRelocations = hasTag(DT_OS_PLTRELSZ) || hasTag(DT_PLTRELSZ)
        || hasTag(DT_OS_PLTREL) || hasTag(DT_PLTREL)
        || hasTag(DT_OS_JMPREL) || hasTag(DT_JMPREL);
    if (hasPltRelocations || hasTag(DT_OS_PLTGOT) || hasTag(DT_PLTGOT)) {
        gotVAddr = requireExactlyOneOf(DT_OS_PLTGOT, DT_PLTGOT, "DT_PLTGOT")
            ? getTagValue(DT_OS_PLTGOT)
            : getTagValue(DT_PLTGOT);
    }

    const FileByteOffset dynStrTabOffset = readAsOffset(DT_OS_STRTAB, DT_STRTAB, "DT_STRTAB");
    const ByteCount dynStrTabSize = readAsSize(DT_OS_STRSZ, DT_STRSZ, "DT_STRSZ");
    validateSceTableRange(DT_OS_STRTAB, dynStrTabOffset, dynStrTabSize, "Dynamic string table");

    const FileByteOffset dynSymTabOffset = readAsOffset(DT_OS_SYMTAB, DT_SYMTAB, "DT_SYMTAB");
    constexpr std::size_t symEntSize = 24;
    const auto symbolEntrySize = readAsSize(DT_OS_SYMENT, DT_SYMENT, "DT_SYMENT");
    if (symbolEntrySize != symEntSize)
        throw RelinkerException("Unsupported DT_SYMENT value: " + std::to_string(symbolEntrySize) + "; expected 24 bytes");

    FileByteOffset dynJmpRelOffset = 0;
    if (hasPltRelocations) {
        gotSize = readAsSize(DT_OS_PLTRELSZ, DT_PLTRELSZ, "DT_PLTRELSZ");
        const std::int64_t jmprelType = requireExactlyOneOf(DT_OS_PLTREL, DT_PLTREL, "DT_PLTREL")
            ? getTagValue(DT_OS_PLTREL)
            : getTagValue(DT_PLTREL);
        if (jmprelType != DT_RELA)
            throw RelinkerException("Unsupported DT_PLTREL type: " + std::to_string(jmprelType) + "; expected DT_RELA (7)");
        dynJmpRelOffset = readAsOffset(DT_OS_JMPREL, DT_JMPREL, "DT_JMPREL");
        if (gotSize % 24 != 0)
            throw RelinkerException("Invalid DT_PLTRELSZ value: " + std::to_string(gotSize) + " bytes; expected a multiple of 24 bytes");
        validateSceTableRange(DT_OS_JMPREL, dynJmpRelOffset, gotSize, "Jump relocation table");
    }
    const ByteCount dynJmpRelSize = gotSize;

    if (hasTag(DT_REL) || hasTag(DT_RELSZ) || hasTag(DT_RELENT))
        throw RelinkerException("DT_REL relocations are not supported");

    const bool hasRelaTable = hasTag(DT_OS_RELA) || hasTag(DT_RELA)
        || hasTag(DT_OS_RELASZ) || hasTag(DT_RELASZ);
    FileByteOffset dynRelaOffset = 0;
    ByteCount dynRelaSize = 0;
    if (hasRelaTable) {
        dynRelaOffset = readAsOffset(DT_OS_RELA, DT_RELA, "DT_RELA");
        dynRelaSize = readAsSize(DT_OS_RELASZ, DT_RELASZ, "DT_RELASZ");
        validateSceTableRange(DT_OS_RELA, dynRelaOffset, dynRelaSize, "Relocation table");
    }
    constexpr std::size_t relaEntSize = 24;
    if (hasRelaTable || hasTag(DT_OS_RELAENT) || hasTag(DT_RELAENT)) {
        const auto relocationEntrySize = readAsSize(DT_OS_RELAENT, DT_RELAENT, "DT_RELAENT");
        if (relocationEntrySize != relaEntSize)
            throw RelinkerException("Unsupported DT_RELAENT value: " + std::to_string(relocationEntrySize) + "; expected 24 bytes");
    }
    if (dynRelaSize % relaEntSize != 0)
        throw RelinkerException("Invalid DT_RELASZ value: " + std::to_string(dynRelaSize) + " bytes; expected a multiple of 24 bytes");

    std::vector<std::pair<std::uint64_t, std::string>> neededLibraryNamesByStrOffset;
    for (const auto& tag : dynTags)
        if (tag.Tag == DT_NEEDED)
            neededLibraryNamesByStrOffset.emplace_back(tag.Value, std::string());

    std::vector<NidReference> nidRefs;
    std::vector<std::string> neededLibraries;

    const auto relrRelocations = ReadRelrRelocations(raw, programHeaders, dynTags);
    const std::optional<ByteCount> dynSymTabSize = hasTag(DT_OS_SYMTABSZ)
        ? std::optional<ByteCount>(getTagValue(DT_OS_SYMTABSZ)) : std::nullopt;
    std::optional<ByteCount> dynSymTabBound = dynSymTabSize;
    bool dynSymTabBoundExact = dynSymTabSize.has_value();
    std::optional<std::uint32_t> emptyGnuHashFirstSymbol;
    std::optional<ByteCount> maxInferredSymTabBytes;
    if (hasSceDynlibData && hasTag(DT_OS_SYMTAB)) {
        if (dynSymTabOffset < sceTableBase || dynSymTabOffset - sceTableBase > sceTableSize)
            throw RelinkerException("Dynamic symbol table is outside PT_SCE_DYNLIBDATA", dynSymTabOffset);
        const ByteCount sceSymTabSize = sceTableSize - (dynSymTabOffset - sceTableBase);
        if (!dynSymTabBound || sceSymTabSize < *dynSymTabBound) {
            dynSymTabBound = sceSymTabSize;
            dynSymTabBoundExact = false;
        }
    }
    if (!dynSymTabBound && (hasTag(DT_HASH) || hasTag(DT_GNU_HASH))) {
        struct MappedSpan {
            FileByteOffset offset;
            ByteCount available;
        };
        const auto mappedSpanFor = [&](const VirtualAddress address) -> MappedSpan {
            for (const auto& ph : programHeaders) {
                if (ph.Type != PT_LOAD || address < ph.MappedAddress || address - ph.MappedAddress >= ph.FileSize)
                    continue;
                const auto relative = address - ph.MappedAddress;
                if (relative > std::numeric_limits<FileByteOffset>::max() - ph.Offset)
                    throw RelinkerException("Dynamic symbol table: unmapped address", address);
                const auto offset = ph.Offset + relative;
                const auto available = ph.FileSize - relative;
                if (offset > raw.size() || available > raw.size() - offset)
                    throw RelinkerException("Dynamic symbol table: unmapped address", offset);
                return {offset, available};
            }
            throw RelinkerException("Dynamic symbol table: unmapped address", address);
        };
        const auto readHashWord = [&](const FileByteOffset offset) {
            if (offset > raw.size() || raw.size() - offset < 4)
                throw RelinkerException("Dynamic symbol table: unmapped address", offset);
            std::uint32_t word = 0;
            std::memcpy(&word, raw.data() + offset, sizeof(word));
            return word;
        };
        const auto computeMaxSymTabBytes = [&]() -> ByteCount {
            if (hasTag(DT_SYMTAB)) {
                const auto symSpan = mappedSpanFor(getTagValue(DT_SYMTAB));
                if (symSpan.offset != dynSymTabOffset)
                    throw RelinkerException("Dynamic symbol table: unmapped address", dynSymTabOffset);
                return symSpan.available;
            }
            if (dynSymTabOffset > raw.size())
                throw RelinkerException("Dynamic symbol table: unmapped address", dynSymTabOffset);
            return raw.size() - dynSymTabOffset;
        };
        std::uint64_t symbolCount = 0;
        if (hasTag(DT_HASH)) {
            const VirtualAddress hashAddress = getTagValue(DT_HASH);
            const auto hashSpan = mappedSpanFor(hashAddress);
            if (hashSpan.available < 8)
                throw RelinkerException("Dynamic symbol table: unmapped address", hashAddress);
            const auto bucketCount = readHashWord(hashSpan.offset);
            const auto chainCount = readHashWord(hashSpan.offset + 4);
            if (bucketCount == 0 || chainCount == 0)
                throw RelinkerException("Dynamic symbol table: invalid SysV hash header", hashAddress);
            const std::uint64_t hashSize = 8 + static_cast<std::uint64_t>(bucketCount) * 4 + static_cast<std::uint64_t>(chainCount) * 4;
            if (hashSize > std::numeric_limits<VirtualAddress>::max() - hashAddress)
                throw RelinkerException("Dynamic symbol table: invalid SysV hash header", hashAddress);
            if (hashSize > hashSpan.available)
                throw RelinkerException("Dynamic symbol table: unmapped address", hashAddress);
            for (std::uint64_t index = 0; index < bucketCount; ++index) {
                const auto bucket = readHashWord(hashSpan.offset + 8 + index * 4);
                if (bucket >= chainCount)
                    throw RelinkerException("Dynamic symbol table: invalid SysV hash bucket index", hashAddress);
            }
            for (std::uint64_t index = 0; index < chainCount; ++index) {
                const auto chain = readHashWord(hashSpan.offset + 8 + static_cast<std::uint64_t>(bucketCount) * 4 + index * 4);
                if (chain >= chainCount)
                    throw RelinkerException("Dynamic symbol table: invalid SysV hash chain index", hashAddress);
            }
            symbolCount = chainCount;
        } else {
            const VirtualAddress hashAddress = getTagValue(DT_GNU_HASH);
            const auto hashSpan = mappedSpanFor(hashAddress);
            if (hashSpan.available < 16)
                throw RelinkerException("Dynamic symbol table: unmapped address", hashAddress);
            const auto bucketCount = readHashWord(hashSpan.offset);
            const auto firstSymbol = readHashWord(hashSpan.offset + 4);
            const auto bloomCount = readHashWord(hashSpan.offset + 8);
            if (bucketCount == 0 || bloomCount == 0 || firstSymbol == 0)
                throw RelinkerException("Dynamic symbol table: invalid GNU hash header", hashAddress);
            if ((bloomCount & (bloomCount - 1u)) != 0u)
                throw RelinkerException("Dynamic symbol table: GNU hash bloom filter is not a power of two", hashAddress);
            const std::uint64_t bucketOffset = 16 + static_cast<std::uint64_t>(bloomCount) * 8;
            const std::uint64_t chainOffset = bucketOffset + static_cast<std::uint64_t>(bucketCount) * 4;
            if (chainOffset > std::numeric_limits<VirtualAddress>::max() - hashAddress)
                throw RelinkerException("Dynamic symbol table: invalid GNU hash header", hashAddress);
            if (chainOffset > hashSpan.available)
                throw RelinkerException("Dynamic symbol table: unmapped address", hashAddress);
            std::uint64_t lastBucket = 0;
            for (std::uint64_t index = 0; index < bucketCount; ++index) {
                const auto bucket = readHashWord(hashSpan.offset + bucketOffset + index * 4);
                if (bucket != 0 && bucket < firstSymbol)
                    throw RelinkerException("Dynamic symbol table: invalid GNU hash bucket", hashAddress);
                lastBucket = std::max<std::uint64_t>(lastBucket, bucket);
            }
            if (lastBucket != 0) {
                symbolCount = lastBucket;
                for (;;) {
                    if (symbolCount - firstSymbol > (std::numeric_limits<std::uint64_t>::max() - chainOffset) / 4)
                        throw RelinkerException("Dynamic symbol table: invalid GNU hash chain", hashAddress);
                    const std::uint64_t offset = chainOffset + (symbolCount - firstSymbol) * 4;
                    if (offset > std::numeric_limits<VirtualAddress>::max() - hashAddress)
                        throw RelinkerException("Dynamic symbol table: invalid GNU hash chain", hashAddress);
                    if (offset > hashSpan.available || hashSpan.available - offset < 4)
                        throw RelinkerException("Dynamic symbol table: unmapped address", hashAddress + offset);
                    const auto chain = readHashWord(hashSpan.offset + offset);
                    ++symbolCount;
                    if (symbolCount > std::numeric_limits<std::uint32_t>::max() || symbolCount > raw.size() / symEntSize)
                        throw RelinkerException("Dynamic symbol table: invalid GNU hash chain", hashAddress);
                    if ((chain & 1) != 0)
                        break;
                }
            } else {
                symbolCount = firstSymbol;
                emptyGnuHashFirstSymbol = firstSymbol;
            }
        }
        const ByteCount maxSymTabBytes = computeMaxSymTabBytes();
        if (symbolCount > std::numeric_limits<std::uint32_t>::max() || symbolCount > maxSymTabBytes / symEntSize)
            throw RelinkerException("Dynamic symbol table: unmapped address", dynSymTabOffset);
        dynSymTabBound = symbolCount * symEntSize;
        if (emptyGnuHashFirstSymbol)
            maxInferredSymTabBytes = maxSymTabBytes;
        dynSymTabBoundExact = !emptyGnuHashFirstSymbol.has_value();
    }
    validateSceTableRange(DT_OS_SYMTAB, dynSymTabOffset, dynSymTabSize.value_or(0), "Dynamic symbol table");

    if (dynStrTabOffset > raw.size() || dynStrTabSize > raw.size() - dynStrTabOffset)
        throw RelinkerException("Dynamic string table is out of bounds", dynStrTabOffset);

    if (hasPltRelocations && (dynJmpRelOffset > raw.size() || dynJmpRelSize > raw.size() - dynJmpRelOffset))
        throw RelinkerException("Jump relocation table is out of bounds", dynJmpRelOffset);

    if (dynRelaOffset > raw.size() || dynRelaSize > raw.size() - dynRelaOffset)
        throw RelinkerException("Relocation table is out of bounds", dynRelaOffset);

    if (dynRelaSize != 0 && dynJmpRelSize != 0
        && dynRelaOffset < dynJmpRelOffset + dynJmpRelSize && dynJmpRelOffset < dynRelaOffset + dynRelaSize
        && dynRelaOffset % relaEntSize != dynJmpRelOffset % relaEntSize)
        throw RelinkerException("Unaligned overlapping relocation tables", dynJmpRelOffset);

    auto readCStr = [&](FileByteOffset strOff) -> std::string {
        if (strOff >= dynStrTabSize)
            throw RelinkerException("Dynamic string offset is outside DT_STRSZ", strOff);
        if (strOff == 0 && raw[dynStrTabOffset] != 0)
            throw RelinkerException("Dynamic string table does not begin with a NUL byte", dynStrTabOffset);
        std::string result;
        FileByteOffset pos = dynStrTabOffset + strOff;
        const FileByteOffset end = dynStrTabOffset + dynStrTabSize;
        while (pos < end && raw[pos] != 0)
            result.push_back(static_cast<char>(raw[pos++]));
        if (pos == end)
            throw RelinkerException("Dynamic string is not NUL-terminated within DT_STRSZ", strOff);
        return result;
    };

    for (auto& [fst, snd] : neededLibraryNamesByStrOffset) {
        snd = readCStr(fst);
        if (snd.empty() || snd.find_first_of("\\:$\r\n") != std::string::npos)
            throw RelinkerException("Invalid dependency: " + snd, dynStrTabOffset + fst);
        neededLibraries.push_back(snd);
    }

    std::vector<std::uint64_t> moduleImports;
    std::vector<std::uint64_t> ps4ModuleImports;
    std::set<std::uint64_t> ownModules;
    for (const auto& tag : dynTags) {
        if (tag.Tag == 0x61000043 || tag.Tag == 0x6100000d) ownModules.insert(tag.Value >> 48);
        else if (tag.Tag == 0x61000045) moduleImports.push_back(tag.Value);
        else if (tag.Tag == 0x6100000f) ps4ModuleImports.push_back(tag.Value);
    }
    if (!moduleImports.empty() && !ps4ModuleImports.empty())
        throw RelinkerException("Executable mixes PS4 and PS5 needed-module tags");
    std::map<std::uint64_t, std::string> importModules;
    for (const auto value : moduleImports.empty() ? ps4ModuleImports : moduleImports)
        if (!importModules.emplace(value >> 48, readCStr(value & 0xffffffffu)).second)
            throw RelinkerException("Duplicate import module ID");

    auto relaEntryPos = [&](const FileByteOffset relaOff, const ByteCount off) -> FileByteOffset {
        if (relaOff > raw.size() || off > raw.size() - relaOff || relaEntSize > raw.size() - relaOff - off)
            throw RelinkerException("Relocation entry out of bounds", relaOff);
        return relaOff + off;
    };

    bool triedDynsymSectionFallback = false;
    auto expandDynSymTabBoundFromDynsymSection = [&]() {
        if (triedDynsymSectionFallback || !emptyGnuHashFirstSymbol || !maxInferredSymTabBytes)
            return;
        triedDynsymSectionFallback = true;
        const FileByteOffset shoff = elfHeader.SectionHeaderOffset;
        if (shoff == 0 || elfHeader.SectionHeaderEntrySize != kShdrEntrySize)
            return;
        std::uint64_t sectionCount = elfHeader.SectionHeaderCount;
        if (sectionCount == 0) {
            if (shoff > raw.size() || raw.size() - shoff < kShdrEntrySize)
                return;
            std::memcpy(&sectionCount, raw.data() + shoff + kShdrSizeOffset, sizeof(sectionCount));
        }
        if (sectionCount <= 1 || sectionCount > raw.size() / kShdrEntrySize)
            return;
        const ByteCount tableSize = sectionCount * kShdrEntrySize;
        if (shoff > raw.size() || tableSize > raw.size() - shoff)
            return;
        for (std::uint64_t i = 1; i < sectionCount; ++i) {
            const FileByteOffset entryOff = shoff + i * kShdrEntrySize;
            std::uint32_t shType = 0;
            std::memcpy(&shType, raw.data() + entryOff + kShdrTypeOffset, sizeof(shType));
            if (shType != SHT_DYNSYM)
                continue;
            std::uint64_t shOffset = 0;
            std::memcpy(&shOffset, raw.data() + entryOff + kShdrFileOffsetOffset, sizeof(shOffset));
            if (shOffset != dynSymTabOffset)
                continue;
            std::uint64_t shEntSize = 0;
            std::memcpy(&shEntSize, raw.data() + entryOff + kShdrEntSizeOffset, sizeof(shEntSize));
            if (shEntSize != symEntSize)
                throw RelinkerException("Invalid symbol table entry size", entryOff + kShdrEntSizeOffset);
            std::uint64_t shSize = 0;
            std::memcpy(&shSize, raw.data() + entryOff + kShdrSizeOffset, sizeof(shSize));
            if (shSize % symEntSize != 0 || shSize / symEntSize < *emptyGnuHashFirstSymbol)
                throw RelinkerException("Invalid dynamic symbol count", dynSymTabOffset);
            const std::uint64_t count = shSize / symEntSize;
            if (count > std::numeric_limits<std::uint32_t>::max() || count > *maxInferredSymTabBytes / symEntSize)
                throw RelinkerException("Dynamic symbol table: unmapped address", dynSymTabOffset);
            dynSymTabBound = count * symEntSize;
            dynSymTabBoundExact = true;
            return;
        }
    };

    auto symbolEntryPos = [&](const std::uint32_t symIdx) -> FileByteOffset {
        const ByteCount off = static_cast<ByteCount>(symIdx) * symEntSize;
        const FileByteOffset symOff = dynSymTabOffset + off;
        if (symOff < dynSymTabOffset || symOff > raw.size() || raw.size() - symOff < symEntSize)
            throw RelinkerException("Symbol table entry out of bounds", symOff);
        if (dynSymTabBound && (off > *dynSymTabBound || symEntSize > *dynSymTabBound - off)) {
            expandDynSymTabBoundFromDynsymSection();
            if (off > *dynSymTabBound || symEntSize > *dynSymTabBound - off)
                throw RelinkerException("Symbol table entry out of bounds", symOff);
        }
        if (symIdx == 0 && std::any_of(raw.begin() + static_cast<std::ptrdiff_t>(symOff), raw.begin() + static_cast<std::ptrdiff_t>(symOff + symEntSize),
                                       [](const std::uint8_t byte) { return byte != 0; }))
            throw RelinkerException("Dynamic symbol table entry 0 is not a null symbol entry", symOff);
        return symOff;
    };

    auto isZeroSectionSymbol = [&](const std::uint32_t symIdx) {
        const FileByteOffset symOff = symbolEntryPos(symIdx);
        std::uint64_t value = 0;
        std::memcpy(&value, raw.data() + symOff + 8, sizeof(value));
        return (raw[symOff + 4] & 0xf) == 3 && value == 0;
    };

    const auto isTlsRelocation = [](const std::uint32_t type) {
        return type == R_X86_64_DTPMOD64 || type == R_X86_64_DTPOFF64 || type == R_X86_64_TPOFF64;
    };

    const auto tlsSegment = std::find_if(programHeaders.begin(), programHeaders.end(),
                                         [](const ProgramHeader& ph) { return ph.Type == PT_TLS && ph.MemorySize != 0; });
    const bool hasNonEmptyTlsSegment = tlsSegment != programHeaders.end();

    const auto definedTlsSymbolValue = [&](const std::uint32_t symIdx, const FileByteOffset pos) -> std::optional<std::uint64_t> {
        const FileByteOffset symOff = symbolEntryPos(symIdx);
        std::uint16_t section = 0;
        std::memcpy(&section, raw.data() + symOff + 6, sizeof(section));
        const auto type = raw[symOff + 4] & 15;
        if (section == SHN_UNDEF && type != STT_TLS)
            throw RelinkerException("TLS relocation names an undefined symbol that is not STT_TLS", pos);
        if (section == SHN_UNDEF) {
            if ((raw[symOff + 4] >> 4) != STB_LOCAL || (raw[symOff + 5] & 3) != 0) return std::nullopt;
            std::uint32_t nameOff = 0;
            std::uint64_t value = 0;
            std::memcpy(&nameOff, raw.data() + symOff, sizeof(nameOff));
            std::memcpy(&value, raw.data() + symOff + 8, sizeof(value));
            if (value != 0 || !readCStr(nameOff).empty()) return std::nullopt;
            return std::uint64_t{};
        }
        if (type != STT_TLS)
            throw RelinkerException("TLS relocation names a defined symbol that is not STT_TLS", pos);
        if (section >= SHN_LORESERVE)
            throw RelinkerException("Unsupported executable TLS symbol section", pos);
        std::uint64_t value = 0;
        std::memcpy(&value, raw.data() + symOff + 8, sizeof(value));
        std::uint64_t size = 0;
        std::memcpy(&size, raw.data() + symOff + 16, sizeof(size));
        if (hasNonEmptyTlsSegment && (value > tlsSegment->MemorySize || size > tlsSegment->MemorySize - value))
            throw RelinkerException("TLS symbol exceeds TLS segment", pos);
        return value;
    };
    const auto definedTlsSymbol = [&](const std::uint32_t symIdx, const FileByteOffset pos) {
        return definedTlsSymbolValue(symIdx, pos).has_value();
    };

    std::uint64_t ignoredGlobDatAddends = 0;
    struct LocalRelativeRelocation {
        std::uint64_t Target;
        std::int64_t Addend;
    };
    struct LocalAbsoluteRelocation {
        std::uint64_t Target;
        FileByteOffset FileOffset;
        std::uint64_t Value;
    };
    struct LocalWordRelocation {
        std::uint64_t Target;
        FileByteOffset FileOffset;
        std::uint32_t Value;
    };
    std::vector<LocalRelativeRelocation> localRelativeRelocations;
    std::vector<LocalAbsoluteRelocation> localAbsoluteRelocations;
    std::vector<LocalWordRelocation> localWordRelocations;

    const auto writableFileOffset = [&](const std::uint64_t target, const std::uint64_t width) -> std::optional<FileByteOffset> {
        for (const auto& ph : programHeaders) {
            if (ph.Type != PT_LOAD || (ph.Flags & PF_W) == 0) continue;
            if (target < ph.MappedAddress || target - ph.MappedAddress >= ph.FileSize) continue;
            if (ph.FileSize - (target - ph.MappedAddress) < width) continue;
            if (ph.Offset > raw.size() || ph.FileSize > raw.size() - ph.Offset) continue;
            return ph.Offset + (target - ph.MappedAddress);
        }
        return std::nullopt;
    };
    const auto validateDefinedSymbolMapping = [&](const std::uint64_t value, const std::uint8_t symbolType,
                                                   const std::string& name, const FileByteOffset symOff) {
        const std::uint32_t flags = symbolType == STT_FUNC ? PF_X : 0;
        const bool functionRoot = functionSymbolRoots && symbolType == STT_FUNC;
        const bool mapped = std::any_of(programHeaders.begin(), programHeaders.end(), [&](const ProgramHeader& ph) {
            const auto limit = functionRoot ? ph.FileSize : ph.MemorySize;
            return ph.Type == PT_LOAD && (ph.Flags & flags) == flags && value >= ph.MappedAddress && value - ph.MappedAddress < limit;
        });
        if (!mapped)
            throw RelinkerException("Defined local, hidden or internal symbol is not inside a matching PT_LOAD segment: " + name, symOff);
    };
    std::uint32_t localPltRelocationCount = 0;
    auto extractRela = [&](const FileByteOffset relaOff, const ByteCount relaSize, const bool plt) {
        for (ByteCount off = 0; relaSize >= relaEntSize && off <= relaSize - relaEntSize; off += relaEntSize) {
            const FileByteOffset pos = relaEntryPos(relaOff, off);
            if (!plt && pos >= dynJmpRelOffset && pos - dynJmpRelOffset < dynJmpRelSize)
                continue;

            std::uint64_t rOffset = 0, rInfo = 0;
            std::int64_t rAddend = 0;
            std::memcpy(&rOffset, raw.data() + pos, 8);
            std::memcpy(&rInfo, raw.data() + pos + 8, 8);
            std::memcpy(&rAddend, raw.data() + pos + 16, 8);

            const std::uint32_t symIdx = static_cast<std::uint32_t>(rInfo >> 32);
            const std::uint32_t relType = static_cast<std::uint32_t>(rInfo & 0xffffffff);

            if (relType != R_X86_64_NONE && !relrRelocations.empty()) {
                const auto nextRelr = relrRelocations.lower_bound(rOffset);
                if ((nextRelr != relrRelocations.end() && nextRelr->first - rOffset < RelocationWidth(relType))
                    || (nextRelr != relrRelocations.begin() && rOffset - std::prev(nextRelr)->first < 8))
                    throw RelinkerException("RELR target overlaps RELA relocation", rOffset);
            }

            validationPolicy->ValidateRelocationTypeSupported(relType, pos);

            if (plt && relType != R_X86_64_JUMP_SLOT)
                throw RelinkerException("Unsupported PLT relocation type", pos);

            if (relType == R_X86_64_NONE)
                continue;

            if (relType == 8) {
                if (symIdx != 0 && !isZeroSectionSymbol(symIdx))
                    throw RelinkerException("RELATIVE relocation has a nonzero symbol index", pos);
                continue;
            }

            if (isTlsRelocation(relType) && (symIdx == 0 || definedTlsSymbol(symIdx, pos)))
                continue;

            const FileByteOffset symOff = symbolEntryPos(symIdx);
            if (!isTlsRelocation(relType) && (raw[symOff + 4] & 15) == STT_TLS)
                throw RelinkerException("Non-TLS relocation names an STT_TLS symbol", pos);

            std::uint32_t nameOff = 0;
            std::memcpy(&nameOff, raw.data() + symOff, 4);

            const auto name = readCStr(nameOff);
            std::uint16_t section = 0;
            std::memcpy(&section, raw.data() + symOff + 6, sizeof(section));
            const auto binding = static_cast<std::uint8_t>(raw[symOff + 4] >> 4);
            const auto symbolType = static_cast<std::uint8_t>(raw[symOff + 4] & 15);
            const auto visibility = static_cast<std::uint8_t>(raw[symOff + 5] & 3);
            if (section == SHN_UNDEF && binding == STB_LOCAL && visibility != STV_DEFAULT)
                throw RelinkerException("Undefined local symbol has non-default visibility: " + name, symOff);
            if (section != SHN_UNDEF && (binding < STB_GLOBAL || visibility == STV_INTERNAL || visibility == STV_HIDDEN)) {
                if (binding > STB_WEAK || (raw[symOff + 5] & ~3) != 0)
                    throw RelinkerException("Unsupported defined local, hidden or internal symbol attributes: " + name, symOff);
                if (symbolType != STT_NOTYPE && symbolType != STT_OBJECT && symbolType != STT_FUNC && symbolType != STT_SECTION)
                    throw RelinkerException("Unsupported defined local, hidden or internal symbol type: " + name, symOff);
                if (section >= SHN_LORESERVE && section != SHN_ABS)
                    throw RelinkerException("Unsupported defined symbol section: " + name, symOff);
                if (relType == R_X86_64_32)
                    throw RelinkerException("R_X86_64_32 against a defined local, hidden or internal symbol: S + A is a 32-bit absolute address, and conversion does not keep the final load base: " + name, pos);
                if (relType != R_X86_64_64 && relType != R_X86_64_GLOB_DAT && relType != R_X86_64_JUMP_SLOT
                    && relType != R_X86_64_PC32)
                    throw RelinkerException("Unsupported relocation type for defined local, hidden or internal symbol: " + name, pos);
                if (relType == R_X86_64_JUMP_SLOT && rAddend != 0)
                    throw RelinkerException("JUMP_SLOT relocation has a nonzero addend", pos);
                if (relType == R_X86_64_GLOB_DAT && rAddend != 0)
                    ++ignoredGlobDatAddends;
                const std::int64_t effectiveAddend = relType == R_X86_64_64 ? rAddend : 0;
                std::uint64_t value = 0;
                std::memcpy(&value, raw.data() + symOff + 8, sizeof(value));
                if (relType == R_X86_64_PC32 && section == SHN_ABS)
                    throw RelinkerException(
                        "R_X86_64_PC32 against an absolute defined local, hidden or internal symbol: "
                        "S + A - P depends on the final load base: " + name, pos);
                if (relType == R_X86_64_PC32) {
                    if (rOffset > std::numeric_limits<std::uint64_t>::max() - 4)
                        throw RelinkerException("Relocation target address overflow", pos);
                    const auto target = writableFileOffset(rOffset, 4);
                    if (!target)
                        throw RelinkerException("Local relocation target is not inside a writable file-backed PT_LOAD segment", pos);
                    std::int64_t delta = 0;
                    if (value >= rOffset) {
                        const auto magnitude = value - rOffset;
                        if (magnitude > static_cast<std::uint64_t>(std::numeric_limits<std::int64_t>::max()))
                            throw RelinkerException("R_X86_64_PC32 relocation result exceeds the signed 32-bit range: " + name, pos);
                        delta = static_cast<std::int64_t>(magnitude);
                    } else {
                        const auto magnitude = rOffset - value;
                        if (magnitude > static_cast<std::uint64_t>(std::numeric_limits<std::int64_t>::max()))
                            throw RelinkerException("R_X86_64_PC32 relocation result exceeds the signed 32-bit range: " + name, pos);
                        delta = -static_cast<std::int64_t>(magnitude);
                    }
                    if (rAddend > 0 && delta > std::numeric_limits<std::int64_t>::max() - rAddend)
                        throw RelinkerException("R_X86_64_PC32 relocation result exceeds the signed 32-bit range: " + name, pos);
                    if (rAddend < 0 && delta < std::numeric_limits<std::int64_t>::min() - rAddend)
                        throw RelinkerException("R_X86_64_PC32 relocation result exceeds the signed 32-bit range: " + name, pos);
                    const auto result = delta + rAddend;
                    if (result < std::numeric_limits<std::int32_t>::min() || result > std::numeric_limits<std::int32_t>::max())
                        throw RelinkerException("R_X86_64_PC32 relocation result exceeds the signed 32-bit range: " + name, pos);
                    validateDefinedSymbolMapping(value, symbolType, name, symOff);
                    std::uint32_t word = 0;
                    std::memcpy(&word, &result, sizeof(word));
                    localWordRelocations.push_back({rOffset, *target, word});
                    continue;
                }
                std::uint64_t resolved = value;
                if (effectiveAddend >= 0) {
                    const auto add = static_cast<std::uint64_t>(effectiveAddend);
                    if (add > std::numeric_limits<std::uint64_t>::max() - value)
                        throw RelinkerException("Defined symbol relocation address overflow", pos);
                    resolved = value + add;
                } else {
                    const auto sub = static_cast<std::uint64_t>(-(effectiveAddend + 1)) + 1;
                    if (sub > value)
                        throw RelinkerException("Defined symbol relocation address underflow", pos);
                    resolved = value - sub;
                }
                if (rOffset > std::numeric_limits<std::uint64_t>::max() - 8)
                    throw RelinkerException("Relocation target address overflow", pos);
                if (section == SHN_ABS) {
                    std::optional<FileByteOffset> targetFileOffset;
                    for (const auto& ph : programHeaders) {
                        if (ph.Type != PT_LOAD || (ph.Flags & PF_W) == 0) continue;
                        if (rOffset < ph.MappedAddress || rOffset - ph.MappedAddress >= ph.FileSize) continue;
                        if (ph.FileSize - (rOffset - ph.MappedAddress) < 8) continue;
                        if (ph.Offset > raw.size() || ph.FileSize > raw.size() - ph.Offset) continue;
                        targetFileOffset = ph.Offset + (rOffset - ph.MappedAddress);
                        break;
                    }
                    if (!targetFileOffset)
                        throw RelinkerException("Absolute defined symbol relocation target is not inside a writable file-backed PT_LOAD segment", pos);
                    localAbsoluteRelocations.push_back({rOffset, *targetFileOffset, resolved});
                } else {
                    validateDefinedSymbolMapping(value, symbolType, name, symOff);
                    if (resolved > static_cast<std::uint64_t>(std::numeric_limits<std::int64_t>::max()))
                        throw RelinkerException("Defined symbol relocation address exceeds signed 64-bit range", pos);
                    localRelativeRelocations.push_back({rOffset, static_cast<std::int64_t>(resolved)});
                }
                if (plt) ++localPltRelocationCount;
                continue;
            }
            if (name.empty() && (raw.size() - symOff < symEntSize
                                 || std::any_of(raw.begin() + static_cast<std::ptrdiff_t>(symOff), raw.begin() + static_cast<std::ptrdiff_t>(symOff + symEntSize),
                                                [](const std::uint8_t byte) { return byte != 0; })))
                throw RelinkerException("Unnamed import symbol is not a null symbol entry", symOff);
            const bool weak = binding == STB_WEAK;
            const bool function = symbolType == STT_FUNC;
            if (relType == R_X86_64_JUMP_SLOT && rAddend != 0)
                throw RelinkerException("JUMP_SLOT relocation has a nonzero addend", pos);
            if (relType == R_X86_64_GLOB_DAT && rAddend != 0)
                ++ignoredGlobDatAddends;
            nidRefs.push_back({name, Domain::ImportModule(name, importModules, neededLibraries, ownModules), relType, pos, rOffset, relType == R_X86_64_GLOB_DAT ? 0 : rAddend, weak, function, symbolType});
        }
    };

    extractRela(dynRelaOffset, dynRelaSize, false);
    extractRela(dynJmpRelOffset, dynJmpRelSize, true);
    if (ignoredGlobDatAddends != 0) {
        std::ostringstream message;
        message << "GLOB_DAT addends ignored per the x86-64 psABI: " << ignoredGlobDatAddends << "\n";
        progress.Message(message.str());
    }

    auto dataTables = knownDataTables.value_or(std::vector<CodeRange>{});
    std::vector<std::vector<CodeRange>> segmentUnwindRanges(executableSegments.size());
    const bool sceImage = std::any_of(programHeaders.begin(), programHeaders.end(), [](const ProgramHeader& ph) { return ph.Type == PT_SCE_DYNLIBDATA; });
    const bool hasEhFrame = sceImage || std::any_of(programHeaders.begin(), programHeaders.end(), [](const ProgramHeader& ph) { return ph.Type == PT_GNU_EH_FRAME; });
    std::vector<UnusedNidFilter::StrictCodeRegion> unwindFunctions;
    if (hasEhFrame) {
        unwindFunctions = UnusedNidFilter::ReadExceptionFunctions(raw, programHeaders, {}, {});
        if (!knownDataTables) dataTables = DataTableRanges(raw, programHeaders, unwindFunctions, gotVAddr, dynJmpRelSize);
        if (sceImage)
            for (std::size_t index = 0; index < executableSegments.size(); ++index) {
                auto& [segment, segmentVAddr, segmentFileOffset] = executableSegments[index];
                static_cast<void>(segmentFileOffset);
                if (const auto codeEnd = FindSceCodeEnd(segment, segmentVAddr, unwindFunctions, gotVAddr, dynJmpRelSize))
                    segment.resize(*codeEnd - segmentVAddr);
                segmentUnwindRanges[index] = SceUnwindRanges(segment, segmentVAddr, unwindFunctions);
            }
    }

    std::vector<std::vector<ReplacedPltStub>> replacedStubs;
    for (const auto& [segment, segmentVAddr, segmentFileOffset] : executableSegments) {
        static_cast<void>(segmentFileOffset);
        for (const auto& stub : replacedStubs.emplace_back(FindReplacedPltStubs(segment, segmentVAddr, gotVAddr, dynJmpRelSize))) {
            const auto import = std::find_if(nidRefs.begin(), nidRefs.end(), [&](const NidReference& reference) { return reference.RelocationTypeValue == R_X86_64_JUMP_SLOT && reference.RelocationAddress == stub.GotEntry; });
            const std::string_view name = import == nidRefs.end() ? std::string_view{} : std::string_view{import->Nid};
            progress.Message(DescribeReplacedPltStub(stub, {}, name.substr(0, name.find('#'))));
        }
    }

    std::vector<std::vector<std::uint8_t>> scanSegments;
    for (const auto& [segment, segmentVAddr, segmentFileOffset] : executableSegments) {
        static_cast<void>(segmentFileOffset);
        auto& scanSegment = scanSegments.emplace_back(segment);
        for (const auto& table : dataTables)
            if (table.Begin >= segmentVAddr && table.End <= segmentVAddr + scanSegment.size())
                std::fill(scanSegment.begin() + static_cast<std::ptrdiff_t>(table.Begin - segmentVAddr), scanSegment.begin() + static_cast<std::ptrdiff_t>(table.End - segmentVAddr), std::uint8_t{0x90});
    }

    std::vector<RelinkPatch> syscallPatches;
    for (std::size_t index = 0; index < executableSegments.size(); ++index) {
        auto& [segment, segmentVAddr, segmentFileOffset] = executableSegments[index];
        auto& scanSegment = scanSegments[index];
        std::vector<RoutedSyscallStub> segmentRoutedStubs;
        std::vector<std::size_t> syscallTraps;
        try {
            syscallTraps = syscallScanner->ScanCodeSectionForSyscalls(scanSegment, segmentVAddr, scanSegment.size(), {}, segmentUnwindRanges[index], &segmentRoutedStubs);
        } catch (const RelinkerException& error) {
            if (!error.HasFailureOffset) throw;
            const auto cause = DescribeReplacedPltStubReaching(replacedStubs[index], segment, segmentVAddr, error.FailureOffset);
            if (cause.empty()) throw;
            RelinkerException explained(error.what() + cause, error.FailureOffset);
            explained.InputPath = error.InputPath;
            throw explained;
        }
        for (const auto offset : syscallTraps) {
            if (offset > segment.size() || segment.size() - offset < 2u)
                throw RelinkerException("Syscall trap patch exceeds executable segment", segmentVAddr + offset);
            segment[offset] = scanSegment[offset] = 0x0F;
            segment[offset + 1] = scanSegment[offset + 1] = 0x0B;
            syscallPatches.push_back({segmentFileOffset + offset, {0x0F, 0x0B}});
        }

        for (const auto& routed : segmentRoutedStubs) {
            if (routed.SyscallNumber == 191) {
                const auto* pathconfRef = FindPathconfImport(nidRefs);
                if (pathconfRef != nullptr) {
                    const VirtualAddress stubVAddr = segmentVAddr + routed.StubOffset;
                    if (routed.StubOffset + routed.StubLength > segment.size())
                        throw RelinkerException("Syscall route patch exceeds executable segment", stubVAddr);
                    const VirtualAddress targetAddr = pathconfRef->RelocationAddress;
                    const VirtualAddress ripAfterDisp = stubVAddr + 6;
                    const std::int64_t disp = static_cast<std::int64_t>(targetAddr) - static_cast<std::int64_t>(ripAfterDisp);
                    if (disp < std::numeric_limits<std::int32_t>::min() || disp > std::numeric_limits<std::int32_t>::max())
                        throw RelinkerException("Syscall stub relocation distance exceeds 32-bit displacement", stubVAddr);
                    const auto disp32 = static_cast<std::uint32_t>(static_cast<std::int32_t>(disp));
                    std::vector<std::uint8_t> patchBytes = {
                        0xFF, 0x25,
                        static_cast<std::uint8_t>(disp32 & 0xFF),
                        static_cast<std::uint8_t>((disp32 >> 8) & 0xFF),
                        static_cast<std::uint8_t>((disp32 >> 16) & 0xFF),
                        static_cast<std::uint8_t>((disp32 >> 24) & 0xFF),
                        0x90, 0x90, 0x90, 0x90, 0x90, 0x90, 0x90
                    };
                    std::copy(patchBytes.begin(), patchBytes.end(), segment.begin() + static_cast<std::ptrdiff_t>(routed.StubOffset));
                    std::copy(patchBytes.begin(), patchBytes.end(), scanSegment.begin() + static_cast<std::ptrdiff_t>(routed.StubOffset));
                    if (index == 0 && !textSection.empty() && routed.StubOffset + patchBytes.size() <= textSection.size())
                        std::copy(patchBytes.begin(), patchBytes.end(), textSection.begin() + static_cast<std::ptrdiff_t>(routed.StubOffset));
                    syscallPatches.push_back({segmentFileOffset + routed.StubOffset, std::move(patchBytes)});
                    std::ostringstream message;
                    message << "Routing SDK syscall stub 191 at code offset 0x" << std::hex << stubVAddr << '\n';
                    progress.Message(message.str());
                } else if (syscallScanner->TrapsSdkStubs()) {
                    const std::size_t opcodeOffset = routed.StubOffset + 10u;
                    if (opcodeOffset > segment.size() || segment.size() - opcodeOffset < 2u)
                        throw RelinkerException("Syscall trap patch exceeds executable segment", segmentVAddr + opcodeOffset);
                    segment[opcodeOffset] = scanSegment[opcodeOffset] = 0x0F;
                    segment[opcodeOffset + 1] = scanSegment[opcodeOffset + 1] = 0x0B;
                    if (index == 0 && !textSection.empty() && opcodeOffset + 2u <= textSection.size()) {
                        textSection[opcodeOffset] = 0x0F;
                        textSection[opcodeOffset + 1] = 0x0B;
                    }
                    syscallPatches.push_back({segmentFileOffset + opcodeOffset, {0x0F, 0x0B}});
                    std::ostringstream message;
                    message << "Trapping SDK syscall instruction at code offset 0x" << std::hex << segmentVAddr + opcodeOffset << '\n';
                    progress.Message(message.str());
                } else {
                    throw RelinkerException("Homebrew ps5-payload-dev syscall stub 191 cannot be routed: missing libkernel pathconf import; --trap-sdk-syscall-stubs replaces the stub's syscall with UD2", segmentVAddr + routed.StubOffset);
                }
            }
        }
    }


    expandDynSymTabBoundFromDynsymSection();
    std::vector<std::pair<ByteCount, std::string>> exportedSymbols;
    std::vector<VirtualAddress> exportedFunctions;
    const bool symbolTableSized = hasTag(DT_OS_SYMTABSZ);
    if (!symbolTableSized && dynSymTabBoundExact && dynSymTabBound && *dynSymTabBound % symEntSize != 0)
        throw RelinkerException("Invalid executable dynamic symbol table size: dynamic hash tables imply a partial symbol entry");
    if (symbolTableSized || (dynSymTabBoundExact && dynSymTabBound.has_value())) {
        const auto symbolBytes = symbolTableSized ? getTagValue(DT_OS_SYMTABSZ) : *dynSymTabBound;
        if (symbolBytes % symEntSize != 0 || dynSymTabOffset > raw.size() || symbolBytes > raw.size() - dynSymTabOffset)
            throw RelinkerException("Invalid executable dynamic symbol table size");
        std::map<std::string, const std::uint8_t*> exportEntries;
        for (ByteCount off = symEntSize; off < symbolBytes; off += symEntSize) {
            const auto* symbol = raw.data() + dynSymTabOffset + off;
            std::uint16_t section = 0;
            std::memcpy(&section, symbol + 6, sizeof(section));
            if (section == 0 || (symbol[4] >> 4) == 0 || (symbol[5] & 3) == 1 || (symbol[5] & 3) == 2) continue;
            std::uint32_t sourceName = 0;
            std::memcpy(&sourceName, symbol, sizeof(sourceName));
            auto name = readCStr(sourceName);
            name.resize(name.find('#') == std::string::npos ? name.size() : name.find('#'));
            const FileByteOffset entryOffset = dynSymTabOffset + off;
            const auto type = symbol[4] & 15;
            if (name.empty())
                throw RelinkerException("Empty executable export name", entryOffset);
            if ((symbol[4] >> 4) > STB_WEAK || (symbol[5] & ~3) != 0 || (type != STT_NOTYPE && type != STT_OBJECT && type != STT_FUNC && type != STT_TLS))
                throw RelinkerException("Unsupported executable export attributes: " + name, entryOffset);
            const auto [previous, inserted] = exportEntries.emplace(name, symbol);
            if (!inserted) {
                if (std::memcmp(previous->second + 4, symbol + 4, symEntSize - 4) != 0)
                    throw RelinkerException("Conflicting executable exports after stripping #: " + name, entryOffset);
                if (rejectDuplicateExecutableExports)
                    throw RelinkerException("Duplicate Mach-O export: " + name, entryOffset);
                continue;
            }
            std::uint64_t value = 0;
            std::uint64_t size = 0;
            std::memcpy(&value, symbol + 8, sizeof(value));
            std::memcpy(&size, symbol + 16, sizeof(size));
            if (type == STT_TLS) {
                if (section >= SHN_LORESERVE)
                    throw RelinkerException("Unsupported executable TLS export section: " + name, entryOffset);
                const auto tls = std::find_if(programHeaders.begin(), programHeaders.end(),
                                              [](const ProgramHeader& ph) { return ph.Type == PT_TLS; });
                if (tls == programHeaders.end())
                    throw RelinkerException("Executable TLS export has no PT_TLS segment: " + name, entryOffset);
                if (value > tls->MemorySize || size > tls->MemorySize - value)
                    throw RelinkerException("Executable TLS export exceeds PT_TLS: " + name, entryOffset);
            } else if (section != SHN_ABS) {
                if (section >= SHN_LORESERVE)
                    throw RelinkerException("Unsupported executable export section: " + name, entryOffset);
                const std::uint32_t flags = type == STT_FUNC ? PF_X : 0;
                const bool functionRoot = functionSymbolRoots && type == STT_FUNC;
                const auto extent = functionRoot ? 1 : std::max<std::uint64_t>(size, 1);
                const bool mapped = std::any_of(programHeaders.begin(), programHeaders.end(), [&](const ProgramHeader& ph) {
                    return ph.Type == PT_LOAD && (ph.Flags & flags) == flags && value >= ph.MappedAddress &&
                           value - ph.MappedAddress < (functionRoot ? ph.FileSize : ph.MemorySize) && extent <= (functionRoot ? ph.FileSize : ph.MemorySize) - (value - ph.MappedAddress);
                });
                if (!mapped) {
                    std::ostringstream message;
                    message << "Executable export " << name << " at 0x" << std::hex << value
                            << (size > 1 ? " (" + std::to_string(size) + " bytes) does not fit inside " : " is not inside ")
                            << (flags != 0 ? "an executable" : "a") << " PT_LOAD segment";
                    throw RelinkerException(message.str(), entryOffset);
                }
            }
            exportedSymbols.emplace_back(off, std::move(name));
            const auto binding = symbol[4] >> 4;
            if ((binding == STB_GLOBAL || binding == STB_WEAK) && type == STT_FUNC && section != SHN_ABS)
                exportedFunctions.push_back(value);
        }
    }
    for (const auto& function : unwindFunctions) {
        for (const auto target : function.ExtraTargets) exportedFunctions.push_back(target);
    }

    progress.Report({Domain::ProgressStage::Imports, {}, 0, 1});
    const std::size_t originalNidCount = nidRefs.size();
    const auto originalNidRefs = nidRefs;
    { std::ostringstream message; message << "NID input: " << originalNidCount << " references\n"; progress.Message(message.str()); }

    std::map<VirtualAddress, VirtualAddress> localPointers;
    for (const auto& relocation : localRelativeRelocations) {
        if (relocation.Addend < 0) continue;
        const auto target = static_cast<VirtualAddress>(relocation.Addend);
        const auto [it, inserted] = localPointers.emplace(relocation.Target, target);
        if (!inserted && it->second != target)
            throw RelinkerException("Conflicting local defined relocation targets for slot", relocation.Target);
    }
    for (const auto& relocation : localAbsoluteRelocations) {
        const auto [it, inserted] = localPointers.emplace(relocation.Target, relocation.Value);
        if (!inserted && it->second != relocation.Value)
            throw RelinkerException("Conflicting local defined relocation targets for slot", relocation.Target);
    }

    if (unusedFilterLevel == 2) {
        if (executableSegments.size() > 1)
            throw RelinkerException("Strict NID filtering does not support multiple executable segments");
        nidRefs = unusedNidFilter->Filter(nidRefs, raw, textSection, textVAddr, {}, localPointers);
        if (nidRefs.size() > originalNidCount) throw RelinkerException("Strict NID filter increased the reference count");
        { std::ostringstream message; message << "Strict filtering total: " << originalNidCount << " -> " << nidRefs.size() << "; filtered=" << originalNidCount - nidRefs.size() << "\n"; progress.Message(message.str()); }
    } else if (unusedFilterLevel == 1) {
        std::vector<NidReference> pltRefs;
        std::vector<NidReference> nonPltRefs;
        for (const auto& ref : nidRefs) {
            if (ref.RelocationTypeValue == R_X86_64_JUMP_SLOT)
                pltRefs.push_back(ref);
            else
                nonPltRefs.push_back(ref);
        }

        { std::ostringstream message; message << "PLT preservation: " << pltRefs.size() << " -> " << pltRefs.size() << "; filtered=0\n"; progress.Message(message.str()); }
        const std::size_t nonPltCount = nonPltRefs.size();
        if (executableSegments.size() > 1) {
            { std::ostringstream message; message << "CFG/GOT filtering skipped: multiple executable segments are not modeled; "
                      << nonPltCount << " -> " << nonPltCount << "; filtered=0\n"; progress.Message(message.str()); }
        } else {
            nonPltRefs = unusedNidFilter->Filter(nonPltRefs, raw, textSection, textVAddr, exportedFunctions, localPointers);
            if (nonPltRefs.size() > nonPltCount) throw RelinkerException("Unused NID filter increased the reference count");
            { std::ostringstream message; message << "CFG/GOT filtering: " << nonPltCount << " -> " << nonPltRefs.size() << "; filtered=" << nonPltCount - nonPltRefs.size() << "\n"; progress.Message(message.str()); }
        }

        nidRefs.clear();
        nidRefs.reserve(pltRefs.size() + nonPltRefs.size());
        for (auto& ref : pltRefs) nidRefs.push_back(std::move(ref));
        for (auto& ref : nonPltRefs) nidRefs.push_back(std::move(ref));
    } else {
        { std::ostringstream message; message << "Unused NID filtering: disabled; filtered=0\n"; progress.Message(message.str()); }
    }

    { std::ostringstream message; message << "NID total: " << originalNidCount << " -> " << nidRefs.size() << "; filtered=" << originalNidCount - nidRefs.size() << "\n"; progress.Message(message.str()); }

    auto dynamicRefs = nidRefs;
    std::vector<RelinkPatch> patches;
    auto pltCount = static_cast<std::uint32_t>(dynJmpRelSize / relaEntSize);
    if (unusedFilterLevel == 2) {
        auto compacted = UnusedNidFilter::CompactPlt(originalNidRefs, nidRefs, textSection, textVAddr, elfReader->TranslateVirtualAddress(textVAddr), dynJmpRelOffset);
        dynamicRefs = std::move(compacted.References);
        patches = std::move(compacted.Patches);
        { std::ostringstream message; message << "PLT compaction: " << pltCount << " -> " << compacted.SlotCount << "\n"; progress.Message(message.str()); }
        pltCount = compacted.SlotCount;
    } else if (localPltRelocationCount != 0) {
        std::uint32_t remainingPltCount = 0;
        for (const auto& ref : dynamicRefs)
            if (ref.RelocationTypeValue == R_X86_64_JUMP_SLOT) ++remainingPltCount;
        if (remainingPltCount == 0) {
            pltCount = 0;
        } else if (lazyBinding) {
            throw RelinkerException("Cannot mix local, hidden or internal JUMP_SLOT relocations with imported JUMP_SLOT relocations under --lazy-binding");
        } else {
            std::uint32_t slotIndex = 0;
            for (auto& ref : dynamicRefs) {
                if (ref.RelocationTypeValue != R_X86_64_JUMP_SLOT) continue;
                ref.RelocationTableOffset = dynJmpRelOffset + static_cast<std::uint64_t>(slotIndex++) * relaEntSize;
            }
            pltCount = remainingPltCount;
        }
    }
    auto dynSection = dynamicSectionBuilder->BuildDynamicSection(dynamicRefs, neededLibraries, dynJmpRelOffset, pltCount);
    if (preserveExecutablePreinit && inputType == ET_DYN
        && (elfHeader.OsAbi == ELFOSABI_NONE || elfHeader.OsAbi == ELFOSABI_GNU)
        && !hasSceDynlibData) {
        const bool hasPreinitAddress = hasTag(DT_PREINIT_ARRAY);
        const bool hasPreinitSize = hasTag(DT_PREINIT_ARRAYSZ);
        const auto size = hasPreinitSize ? getTagValue(DT_PREINIT_ARRAYSZ) : 0;
        if (size != 0) {
            if (!hasPreinitAddress)
                throw RelinkerException("Nonzero DT_PREINIT_ARRAYSZ requires DT_PREINIT_ARRAY");
            dynSection.PreinitArray = Domain::ExecutablePreinitArray{getTagValue(DT_PREINIT_ARRAY), size};
        }
    }
    for (const auto& ref : dynamicRefs) {
        if (!ref.Library.empty()) continue;
        if (auto declared = Domain::DeclaredImportModule(ref.Nid, importModules, ownModules); !declared.empty()) dynSection.UnmatchedImportModules.insert(std::move(declared));
    }

    for (const auto& [off, name] : exportedSymbols) {
        const auto* symbol = raw.data() + dynSymTabOffset + off;
        const auto nameOffset = static_cast<std::uint32_t>(dynSection.DynStrData.size());
        dynSection.DynStrData.insert(dynSection.DynStrData.end(), name.begin(), name.end());
        dynSection.DynStrData.push_back(0);
        const auto position = dynSection.DynSymData.size();
        dynSection.DynSymData.insert(dynSection.DynSymData.end(), symbol, symbol + symEntSize);
        std::memcpy(dynSection.DynSymData.data() + position, &nameOffset, sizeof(nameOffset));
    }

    auto appendRela = [&](std::vector<std::uint8_t>& buf, std::uint64_t offset, std::uint64_t info, std::int64_t addend) {
        std::size_t pos = buf.size();
        buf.resize(pos + 24);
        std::memcpy(buf.data() + pos, &offset, 8);
        std::memcpy(buf.data() + pos + 8, &info, 8);
        std::memcpy(buf.data() + pos + 16, &addend, 8);
    };

    auto extractLocal = [&](const FileByteOffset relaOff, const ByteCount relaSize, const bool plt) {
        for (ByteCount off = 0; relaSize >= relaEntSize && off <= relaSize - relaEntSize; off += relaEntSize) {
            const FileByteOffset pos = relaEntryPos(relaOff, off);
            if (!plt && pos >= dynJmpRelOffset && pos - dynJmpRelOffset < dynJmpRelSize)
                continue;
            std::uint64_t rOffset = 0, rInfo = 0;
            std::int64_t rAddend = 0;
            std::memcpy(&rOffset, raw.data() + pos, 8);
            std::memcpy(&rInfo, raw.data() + pos + 8, 8);
            std::memcpy(&rAddend, raw.data() + pos + 16, 8);
            const std::uint32_t symIdx = static_cast<std::uint32_t>(rInfo >> 32);
            const std::uint32_t relType = static_cast<std::uint32_t>(rInfo & 0xffffffff);
            if (relType == R_X86_64_RELATIVE) {
                appendRela(dynSection.RelaData, rOffset, static_cast<std::uint64_t>(R_X86_64_RELATIVE), rAddend);
                continue;
            }
            if (!isTlsRelocation(relType))
                continue;
            std::uint64_t offset = 0;
            if (symIdx != 0) {
                const auto value = definedTlsSymbolValue(symIdx, pos);
                if (!value)
                    continue;
                offset = *value;
            }
            if (!hasNonEmptyTlsSegment)
                throw RelinkerException("TLS relocation in an executable without a non-empty PT_TLS segment", pos);
            if (relType == R_X86_64_DTPMOD64 && rAddend != 0)
                throw RelinkerException("DTPMOD64 relocation has a nonzero addend", pos);
            std::int64_t addend = 0;
            if (relType != R_X86_64_DTPMOD64) {
                if (offset > static_cast<std::uint64_t>(std::numeric_limits<std::int64_t>::max()))
                    throw RelinkerException("TLS addend overflow", pos);
                if (rAddend > 0 && offset > static_cast<std::uint64_t>(std::numeric_limits<std::int64_t>::max() - rAddend))
                    throw RelinkerException("TLS addend overflow", pos);
                addend = static_cast<std::int64_t>(offset) + rAddend;
            }
            appendRela(dynSection.RelaData, rOffset, static_cast<std::uint64_t>(relType), addend);
        }
    };

    extractLocal(dynRelaOffset, dynRelaSize, false);
    extractLocal(dynJmpRelOffset, dynJmpRelSize, true);
    for (const auto& [target, addend] : relrRelocations)
        appendRela(dynSection.RelaData, target, R_X86_64_RELATIVE, static_cast<std::int64_t>(addend));
    if (!localRelativeRelocations.empty() || !localAbsoluteRelocations.empty() || !localWordRelocations.empty()) {
        std::map<std::uint64_t, std::uint64_t> relocatedRanges;
        const auto insertRange = [](std::map<std::uint64_t, std::uint64_t>& ranges, std::uint64_t start, std::uint64_t finish) {
            auto next = ranges.lower_bound(start);
            if (next != ranges.begin()) {
                const auto prev = std::prev(next);
                if (prev->second >= start) {
                    start = prev->first;
                    finish = std::max(finish, prev->second);
                    next = ranges.erase(prev);
                }
            }
            while (next != ranges.end() && next->first <= finish) {
                finish = std::max(finish, next->second);
                next = ranges.erase(next);
            }
            ranges.emplace(start, finish);
        };
        const auto insertRelocation = [&insertRange, &relocatedRanges](const std::uint64_t target, const std::uint32_t type) {
            if (type == R_X86_64_NONE) return;
            const std::uint64_t width = RelocationWidth(type);
            const auto end = target <= std::numeric_limits<std::uint64_t>::max() - width
                ? target + width
                : std::numeric_limits<std::uint64_t>::max();
            if (target < end)
                insertRange(relocatedRanges, target, end);
        };
        const auto overlaps = [](const std::map<std::uint64_t, std::uint64_t>& ranges, const std::uint64_t start, const std::uint64_t finish) {
            const auto next = ranges.lower_bound(start);
            return (next != ranges.end() && next->first < finish)
                || (next != ranges.begin() && std::prev(next)->second > start);
        };
        for (const auto& ref : originalNidRefs)
            insertRelocation(ref.RelocationAddress, ref.RelocationTypeValue);
        for (const auto* table : {&dynSection.RelaData, &dynSection.RelaPltData}) {
            for (std::size_t entry = 0; entry + 24 <= table->size(); entry += 24) {
                std::uint64_t target = 0;
                std::uint64_t info = 0;
                std::memcpy(&target, table->data() + entry, sizeof(target));
                std::memcpy(&info, table->data() + entry + 8, sizeof(info));
                insertRelocation(target, static_cast<std::uint32_t>(info));
            }
        }
        for (const auto& relocation : localWordRelocations) {
            if (relocation.Target == 0 || relocation.Target > std::numeric_limits<std::uint64_t>::max() - 4)
                throw RelinkerException("Relocation target address overflow", relocation.Target);
            if (overlaps(relocatedRanges, relocation.Target, relocation.Target + 4))
                throw RelinkerException("Overlapping relocation target for a 32-bit local relocation", relocation.Target);
            insertRange(relocatedRanges, relocation.Target, relocation.Target + 4);
        }
        for (const auto& relocation : localRelativeRelocations) {
            if (overlaps(relocatedRanges, relocation.Target, relocation.Target + 8))
                throw RelinkerException("Overlapping relocation target for defined symbol", relocation.Target);
            insertRange(relocatedRanges, relocation.Target, relocation.Target + 8);
            appendRela(dynSection.RelaData, relocation.Target, R_X86_64_RELATIVE, relocation.Addend);
        }
        std::map<std::uint64_t, std::uint64_t> patchedFileRanges;
        const auto insertPatchRanges = [&insertRange, &patchedFileRanges](const std::vector<RelinkPatch>& existing) {
            for (const auto& patch : existing) {
                if (patch.Bytes.empty()) continue;
                const auto size = static_cast<std::uint64_t>(patch.Bytes.size());
                const auto end = patch.Offset <= std::numeric_limits<std::uint64_t>::max() - size
                    ? patch.Offset + size
                    : std::numeric_limits<std::uint64_t>::max();
                if (patch.Offset < end)
                    insertRange(patchedFileRanges, patch.Offset, end);
            }
        };
        if (!localAbsoluteRelocations.empty() || !localWordRelocations.empty()) {
            insertPatchRanges(patches);
            insertPatchRanges(syscallPatches);
        }
        for (const auto& relocation : localAbsoluteRelocations) {
            if (overlaps(relocatedRanges, relocation.Target, relocation.Target + 8))
                throw RelinkerException("Overlapping relocation target for absolute defined symbol", relocation.Target);
            if (overlaps(patchedFileRanges, relocation.FileOffset, relocation.FileOffset + 8))
                throw RelinkerException("Absolute defined symbol relocation overlaps a relinker patch", relocation.Target);
            insertRange(relocatedRanges, relocation.Target, relocation.Target + 8);
            insertRange(patchedFileRanges, relocation.FileOffset, relocation.FileOffset + 8);
            std::vector<std::uint8_t> bytes(8);
            std::memcpy(bytes.data(), &relocation.Value, sizeof(relocation.Value));
            patches.push_back({relocation.FileOffset, std::move(bytes)});
        }

        for (const auto& relocation : localWordRelocations) {
            const auto end = relocation.FileOffset + 4;
            if (overlaps(patchedFileRanges, relocation.FileOffset, end))
                throw RelinkerException("Local relocation overlaps a relinker patch for the same slot", relocation.Target);
            insertRange(patchedFileRanges, relocation.FileOffset, end);
            std::vector<std::uint8_t> bytes(4);
            std::memcpy(bytes.data(), &relocation.Value, sizeof(relocation.Value));
            patches.push_back({relocation.FileOffset, std::move(bytes)});
        }
    }

    std::vector<CallRegistryEntry> entries;
    entries.reserve(nidRefs.size());
    for (const auto& ref : nidRefs) {
        if (ref.Nid.empty()) continue;
        CallRegistryEntry entry;
        entry.Nid = ref.Nid;
        entry.Library = ref.Library;
        entry.RelocationTypeString = relocationTypeName(ref.RelocationTypeValue);
        entry.RelocationOffset = ref.RelocationTableOffset;
        entry.TargetSection = ".got";
        entry.TargetOffset = ref.RelocationAddress;
        entry.CallSitesResolved = false;
        entry.Weak = ref.Weak;
        entries.push_back(std::move(entry));
    }

    std::vector<CallSiteTargetRange> callSiteTargets;
    callSiteTargets.reserve(entries.size());
    for (const auto& entry : entries)
        callSiteTargets.push_back({entry.TargetOffset, 8});

    for (std::size_t index = 0; index < executableSegments.size(); ++index) {
        const auto& segmentVAddr = std::get<1>(executableSegments[index]);
        auto batchSites = callSiteResolver->ResolveCallSitesBatch(scanSegments[index], segmentVAddr, callSiteTargets, segmentUnwindRanges[index]);
        for (std::size_t entryIndex = 0; entryIndex < entries.size(); ++entryIndex) {
            auto& segmentSites = batchSites[entryIndex];
            auto& entry = entries[entryIndex];
            entry.CallSites.insert(entry.CallSites.end(), segmentSites.begin(), segmentSites.end());
            entry.CallSitesResolved = !entry.CallSites.empty();
        }
    }

    patches.insert(patches.end(), std::make_move_iterator(syscallPatches.begin()), std::make_move_iterator(syscallPatches.end()));
    progress.Report({Domain::ProgressStage::Imports, {}, 1, 1});
    return RelinkResult{std::move(entries), std::move(programHeaders), std::move(dynSection), gotVAddr, std::move(patches)};
}

}
