#include <unordered_map>
#include <optional>
#include <relinker/guest/GuestImage.hpp>
#include <relinker/parsing/ElfReader.hpp>
#include <relinker/parsing/RelrRelocations.hpp>
#include <elfpatcher/general/ElfConstants.hpp>
#include <io/BufferUtils.hpp>
#include <io/NativePath.hpp>
#include <algorithm>
#include <bit>
#include <limits>
#include <iterator>
#include <set>
#include <sstream>
#include <utility>
#include <domain/ImportModule.hpp>

namespace Relinker {

namespace {

constexpr std::uint64_t dtVersym = 0x6ffffff0;

struct GuestReaderState {
    const std::filesystem::path& Path;
    const std::vector<std::uint8_t>& Bytes;
    std::vector<Domain::ProgramHeader> Headers;
    std::map<std::uint64_t, std::uint64_t> Loads;
    const Domain::ProgramHeader* Dynamic = nullptr;
    const Domain::ProgramHeader* Dynlib = nullptr;
    const Domain::ProgramHeader* Tls = nullptr;
    const Domain::ProgramHeader* EhFrame = nullptr;
    std::map<std::uint64_t, std::uint64_t> Tags;
    std::vector<std::uint64_t> Needed;
    std::vector<std::uint64_t> ModuleImports;
    std::vector<std::uint64_t> Ps4ModuleImports;
    std::set<std::uint64_t> OwnModules;
    std::vector<std::uint64_t> ModuleExports;
    std::uint64_t StrSize = 0;
    std::uint64_t StrOffset = 0;
    std::string Soname;
    std::vector<std::string> ModuleNames;

    void Fail(const std::string& message) const {
        throw Domain::RelinkerException(Io::Utf8Path(Path) + ": " + message);
    }

    void Range(const std::uint64_t offset, const std::uint64_t size) const {
        if (offset > Bytes.size() || size > Bytes.size() - offset) {
            std::ostringstream message;
            message << "ELF range exceeds file: offset=0x" << std::hex << offset << ", size=0x" << size << ", fileSize=0x" << Bytes.size();
            Fail(message.str());
        }
    }

    void Mapped(const std::uint64_t address, const std::uint64_t size, const std::uint32_t flags) const {
        if (size == 0) {
            for (const auto& header : Headers)
                if (header.Type == 1 && (header.Flags & flags) == flags && address >= header.MappedAddress && address - header.MappedAddress <= header.MemorySize) return;
            Fail("Unmapped or inaccessible guest address " + std::to_string(address));
        }
        if (address > std::numeric_limits<std::uint64_t>::max() - size)
            Fail("Unmapped or inaccessible guest address " + std::to_string(address));
        for (std::uint64_t covered = address; covered < address + size;) {
            const Domain::ProgramHeader* segment = nullptr;
            for (const auto& header : Headers)
                if (header.Type == 1 && (header.Flags & flags) == flags && covered >= header.MappedAddress && covered - header.MappedAddress < header.MemorySize) {
                    segment = &header;
                    break;
                }
            if (segment == nullptr) Fail("Unmapped or inaccessible guest address " + std::to_string(address));
            covered = segment->MappedAddress + segment->MemorySize;
        }
    }

    void RelativeAddress(const std::uint64_t address) const {
        if (address < Loads.begin()->first || address > Loads.rbegin()->second)
            Fail("Relative relocation addend is outside the ELF image " + std::to_string(address));
    }

    std::uint64_t Translate(const std::uint64_t address, const std::uint64_t size) const {
        for (const auto& header : Headers) {
            if (header.Type == 1 && address >= header.MappedAddress && address - header.MappedAddress <= header.FileSize && size <= header.FileSize - (address - header.MappedAddress)) return header.Offset + address - header.MappedAddress;
        }
        Fail("Unmapped ELF address " + std::to_string(address));
        return std::uint64_t{};
    }

    std::optional<std::uint64_t> Value(const std::uint64_t standard, const std::uint64_t sce) const {
        if (Tags.contains(standard) && Tags.contains(sce)) Fail("Missing or ambiguous dynamic tag " + std::to_string(standard));
        if (Tags.contains(standard)) return Tags.at(standard);
        if (Tags.contains(sce)) return Tags.at(sce);
        return std::nullopt;
    }

    std::uint64_t Get(const std::uint64_t standard, const std::uint64_t sce) const {
        const auto result = Value(standard, sce);
        if (!result) Fail("Missing or ambiguous dynamic tag " + std::to_string(standard));
        return *result;
    }

    std::uint64_t Table(const std::uint64_t standard, const std::uint64_t sce, const std::uint64_t size) const {
        const auto tagValue = Get(standard, sce);
        if (Tags.contains(standard)) return Translate(tagValue, size);
        if (Dynlib == nullptr || tagValue > Dynlib->FileSize || size > Dynlib->FileSize - tagValue) Fail("SCE table exceeds dynamic data segment");
        return Dynlib->Offset + tagValue;
    }

    std::string String(const std::uint64_t offset) const {
        if (offset >= StrSize) Fail("String offset out of bounds");
        const auto start = Bytes.begin() + static_cast<std::ptrdiff_t>(StrOffset + offset);
        const auto end = Bytes.begin() + static_cast<std::ptrdiff_t>(StrOffset + StrSize);
        const auto zero = std::find(start, end, 0);
        if (zero == end) Fail("Unterminated ELF string");
        return std::string(start, zero);
    }

    void ReadIdentityHeader(const bool fullValidation) {
        Range(0, 64);
        if (Io::ReadU32(Bytes, 0) != 0x464c457f || Bytes[4] != 2 || Bytes[5] != 1 || Bytes[6] != 1 || Io::ReadU16(Bytes, 18) != 62 || Io::ReadU32(Bytes, 20) != 1) Fail("Expected little-endian ELF64 x86-64");
        const auto type = Io::ReadU16(Bytes, 16);
        if (type != 3 && type != 0xfe18) Fail("ELF is not a shared module");
        if (Io::ReadU16(Bytes, 52) != 64 || Io::ReadU16(Bytes, 54) != 56 || Io::ReadU16(Bytes, 56) == 0) Fail("Invalid ELF program header table");
        Range(Io::ReadU64(Bytes, 32), static_cast<std::uint64_t>(Io::ReadU16(Bytes, 56)) * 56);
        Headers = ElfReader(Bytes).ReadProgramHeaders();
        constexpr std::uint32_t sceComment = 0x6fffff00;
        constexpr std::uint32_t sceLibVersion = 0x6fffff01;
        constexpr std::uint32_t note = 4;
        for (const auto& header : Headers) {
            if (header.Type == Elfpatcher::PT_GNU_STACK || header.Type == 0 || header.Type == sceComment || header.Type == sceLibVersion) continue;
            if (header.Type == note && header.MappedAddress == 0 && header.MemorySize == 0) continue;
            if (fullValidation || header.Type == 1 || header.Type == 2 || header.Type == 0x61000000)
                Range(header.Offset, header.FileSize);
            if (header.Type == 1) {
                if (header.FileSize > header.MemorySize || header.MemorySize > std::numeric_limits<std::uint64_t>::max() - header.MappedAddress || (header.Flags & ~7u) != 0) Fail("Invalid load segment");
                if (header.Alignment > 1 && header.Offset % header.Alignment != header.MappedAddress % header.Alignment) Fail("Invalid load segment alignment");
                if (header.MemorySize == 0) continue;
                const auto next = Loads.lower_bound(header.MappedAddress);
                if ((next != Loads.end() && next->first < header.MappedAddress + header.MemorySize) || (next != Loads.begin() && std::prev(next)->second > header.MappedAddress)) Fail("Overlapping load segments");
                Loads.emplace(header.MappedAddress, header.MappedAddress + header.MemorySize);
            }
            if (header.Type == 2) {
                if (Dynamic != nullptr) Fail("Duplicate dynamic segment");
                Dynamic = &header;
            }
            if (header.Type == 0x61000000) {
                if (Dynlib != nullptr) Fail("Duplicate SCE dynamic data");
                Dynlib = &header;
            }
            if (fullValidation && header.Type == 0x6474e550) {
                if (EhFrame != nullptr) Fail("Duplicate EH frame segment");
                EhFrame = &header;
            }
            if (fullValidation && header.Type == 7) {
                if (Tls != nullptr || header.FileSize > header.MemorySize || (header.Alignment > 1 && !std::has_single_bit(header.Alignment))) Fail("Invalid TLS segment");
                Tls = &header;
            }
        }
        if (Loads.empty() || Dynamic == nullptr) Fail("Missing or invalid ELF load/dynamic segments");
        bool terminated = false;
        for (std::uint64_t offset = Dynamic->Offset; Dynamic->Offset + Dynamic->FileSize - offset >= 16; offset += 16) {
            const auto tag = Io::ReadU64(Bytes, offset);
            const auto tagValue = Io::ReadU64(Bytes, offset + 8);
            if (tag == 0) { terminated = true; break; }
            if (tag == 1) Needed.push_back(tagValue);
            else if (tag == 0x61000045) ModuleImports.push_back(tagValue);
            else if (tag == 0x6100000f) Ps4ModuleImports.push_back(tagValue);
            else if (tag == 0x6100000d || tag == 0x61000043) {
                OwnModules.insert(tagValue >> 48);
                ModuleExports.push_back(tagValue);
            }
            else if (tag < 0x60000000 || tag == 0x6ffffef5 || (fullValidation && tag == dtVersym) || tag == 0x6100003f || (tag >= 0x61000027 && tag <= 0x6100003b)
                     || tag == 0x6000000c || tag == 0x6000000d || (tag >= 0x60000019 && tag <= 0x6000001c) || tag == 0x60000020 || tag == 0x60000021) {
                const auto [entry, inserted] = Tags.emplace(tag, tagValue);
                if (!inserted && entry->second != tagValue) Fail("Conflicting duplicate dynamic tag " + std::to_string(tag));
            }
        }
        if (!terminated) Fail("Unterminated dynamic segment");
        if (fullValidation) {
            for (const auto unsupported : {15u, 22u}) {
                if (Tags.contains(unsupported)) Fail("Unsupported dynamic tag " + std::to_string(unsupported));
            }
            if (Tags.contains(30) && (Tags.at(30) & ~(2ull | 8ull | 16ull)) != 0) Fail("Unsupported guest dynamic flags");
        }
        StrSize = Get(10, 0x61000037);
        StrOffset = Table(5, 0x61000035, StrSize);
        if (StrSize == 0 || Bytes[StrOffset] != 0) Fail("Invalid string or symbol table");
        if (Tags.contains(14)) {
            Soname = String(Tags.at(14));
            if (Soname.empty() || Soname.find_first_of("\\:$\r\n") != std::string::npos) Fail("Invalid guest SONAME: " + Soname);
        }
        std::set<std::uint64_t> moduleIds;
        for (const auto tagValue : ModuleExports) {
            const auto name = String(tagValue & 0xffffffffu);
            if (name.empty() || name.find_first_of("/\\:$\r\n") != std::string::npos) Fail("Invalid guest module name: " + name);
            if (!moduleIds.insert(tagValue >> 48).second) Fail("Duplicate export module ID");
            ModuleNames.push_back(name);
        }
    }
};

}

GuestModuleIdentity GuestImageReader::ReadIdentity(const std::filesystem::path& path, const std::vector<std::uint8_t>& bytes) const try {
    GuestReaderState state{path, bytes};
    state.ReadIdentityHeader(false);
    return {std::move(state.Soname), std::move(state.ModuleNames)};
} catch (Domain::RelinkerException& error) {
    if (error.InputPath.empty()) error.InputPath = Io::Utf8Path(path);
    throw;
}

GuestImage GuestImageReader::Read(const std::filesystem::path& path, std::vector<std::uint8_t> bytes, const bool windows, const bool functionSymbolRoots) const try {
    GuestReaderState state{path, bytes};
    state.ReadIdentityHeader(true);
    const auto fail = [&](const std::string& message) { state.Fail(message); };
    const auto mapped = [&](std::uint64_t address, std::uint64_t size, std::uint32_t flags) { state.Mapped(address, size, flags); };
    const auto relativeAddress = [&](std::uint64_t address) { state.RelativeAddress(address); };
    const auto translate = [&](std::uint64_t address, std::uint64_t size) { return state.Translate(address, size); };
    const auto value = [&](std::uint64_t standard, std::uint64_t sce) { return state.Value(standard, sce); };
    const auto get = [&](std::uint64_t standard, std::uint64_t sce) { return state.Get(standard, sce); };
    const auto table = [&](std::uint64_t standard, std::uint64_t sce, std::uint64_t size) { return state.Table(standard, sce, size); };
    const auto string = [&](std::uint64_t offset) { return state.String(offset); };
    const auto& tags = state.Tags;
    const auto& needed = state.Needed;
    const auto& moduleImports = state.ModuleImports;
    const auto& ps4ModuleImports = state.Ps4ModuleImports;
    const auto& ownModules = state.OwnModules;
    const auto* tls = state.Tls;
    GuestImage image;
    image.SourcePath = path;
    image.FunctionSymbolRoots = functionSymbolRoots;
    image.OutputName = path.filename().string() + GuestModuleSuffix;
    image.Symbolic = tags.contains(16) || (tags.contains(30) && (tags.at(30) & 2ull) != 0);
    image.Soname = std::move(state.Soname);
    image.ModuleNames = std::move(state.ModuleNames);
    if (get(11, 0x6100003b) != 24) fail("Invalid string or symbol table");
    std::uint64_t symSize = 0;
    if (tags.contains(0x6100003f)) symSize = tags.at(0x6100003f);
    else if (tags.contains(4)) {
        const auto address = tags.at(4);
        const auto header = translate(address, 8);
        const auto nbucket = Io::ReadU32(bytes, header);
        const auto nchain = Io::ReadU32(bytes, header + 4);
        if (nbucket == 0 || nchain == 0) fail("Invalid SysV hash header");
        const std::uint64_t hashSize = 8 + static_cast<std::uint64_t>(nbucket) * 4 + static_cast<std::uint64_t>(nchain) * 4;
        const auto start = translate(address, hashSize);
        for (std::uint64_t index = 0; index < nbucket; ++index) {
            const auto bucket = Io::ReadU32(bytes, start + 8 + index * 4);
            if (bucket >= nchain) fail("Invalid SysV hash bucket index");
        }
        symSize = static_cast<std::uint64_t>(nchain) * 24;
    } else if (tags.contains(0x6ffffef5)) {
        const auto address = tags.at(0x6ffffef5);
        const auto header = translate(address, 16);
        const auto bucketCount = Io::ReadU32(bytes, header);
        const auto firstSymbol = Io::ReadU32(bytes, header + 4);
        const auto bloomCount = Io::ReadU32(bytes, header + 8);
        if (bucketCount == 0 || bloomCount == 0 || firstSymbol == 0) fail("Invalid GNU hash header");
        const std::uint64_t bucketOffset = 16 + static_cast<std::uint64_t>(bloomCount) * 8;
        const auto chainOffset = bucketOffset + static_cast<std::uint64_t>(bucketCount) * 4;
        if (chainOffset > std::numeric_limits<std::uint64_t>::max() - address) fail("Invalid GNU hash header");
        const auto start = translate(address, chainOffset);
        std::uint64_t lastBucket = 0;
        for (std::uint64_t index = 0; index < bucketCount; ++index) {
            const auto bucket = Io::ReadU32(bytes, start + bucketOffset + index * 4);
            if (bucket != 0 && bucket < firstSymbol) fail("Invalid GNU hash bucket");
            lastBucket = std::max(lastBucket, static_cast<std::uint64_t>(bucket));
        }
        std::uint64_t symbolCount = firstSymbol;
        if (lastBucket != 0) {
            symbolCount = lastBucket;
            for (;;) {
                if (symbolCount - firstSymbol > (std::numeric_limits<std::uint64_t>::max() - chainOffset) / 4) fail("Invalid GNU hash chain");
                const auto offset = chainOffset + (symbolCount - firstSymbol) * 4;
                if (offset > std::numeric_limits<std::uint64_t>::max() - address) fail("Invalid GNU hash chain");
                const auto chain = Io::ReadU32(bytes, translate(address + offset, 4));
                ++symbolCount;
                if (symbolCount > std::numeric_limits<std::uint32_t>::max()) fail("Invalid GNU hash chain");
                if (chain & 1) break;
            }
        } else {
            const auto symbolOffset = table(6, 0x61000039, symbolCount * 24);
            symbolCount = ElfReader(bytes).ReadDynamicSymbolCount(symbolOffset, firstSymbol);
        }
        symSize = symbolCount * 24;
    } else fail("Missing dynamic symbol count");
    if (symSize == 0 || symSize % 24 != 0 || symSize / 24 > std::numeric_limits<std::uint32_t>::max()) fail("Invalid dynamic symbol count");
    const auto symOffset = table(6, 0x61000039, symSize);
    image.Dynamic.DynSymData.assign(bytes.begin() + symOffset, bytes.begin() + symOffset + symSize);
    image.Dynamic.DynStrData.push_back(0);
    std::map<std::uint64_t, std::string> importModules;
    if (!moduleImports.empty() && !ps4ModuleImports.empty()) fail("Guest module mixes PS4 and PS5 needed-module tags");
    for (const auto value : moduleImports.empty() ? ps4ModuleImports : moduleImports)
        if (!importModules.emplace(value >> 48, string(value & 0xffffffffu)).second) fail("Duplicate import module ID");
    std::vector<std::string> neededLibraries;
    for (const auto offset : needed) neededLibraries.push_back(string(offset));
    const bool consoleFileNames = std::any_of(neededLibraries.begin(), neededLibraries.end(),
        [](const std::string& name) { return Domain::ConsoleModuleSuffix(name); });
    std::map<std::string, std::size_t> exports;
    for (std::uint64_t offset = 0; offset < symSize; offset += 24) {
        auto name = string(Io::ReadU32(bytes, symOffset + offset));
        const auto library = Io::ReadU16(bytes, symOffset + offset + 6) == 0 ? Domain::ImportModule(name, importModules, neededLibraries, ownModules) : std::string{};
        std::string unmatchedModule;
        if (Io::ReadU16(bytes, symOffset + offset + 6) == 0 && library.empty()) {
            unmatchedModule = Domain::DeclaredImportModule(name, importModules, ownModules);
            if (!unmatchedModule.empty()) image.Dynamic.UnmatchedImportModules.insert(unmatchedModule);
        }
        const auto qualifiedName = name;
        name = name.substr(0, name.find('#'));
        const auto info = bytes[symOffset + offset + 4];
        const auto visibility = bytes[symOffset + offset + 5];
        const auto section = Io::ReadU16(bytes, symOffset + offset + 6);
        const auto value = Io::ReadU64(bytes, symOffset + offset + 8);
        const auto size = Io::ReadU64(bytes, symOffset + offset + 16);
        const GuestSymbol symbol{name, info, visibility, section, value, size, library, qualifiedName, unmatchedModule};
        if (offset == 0 && (Io::ReadU32(bytes, symOffset) != 0 || info != 0 || visibility != 0 || section != 0 || value != 0 || size != 0 || !name.empty())) fail("Invalid null symbol");
        if (offset == 0) {
            image.Symbols.push_back({{}, 0, 0, 0, 0, 0});
            continue;
        }
        if (offset != 0 && ((info >> 4) > 2 || (visibility & ~3u) != 0 || ((info & 15) != 0 && (info & 15) != 1 && (info & 15) != 2 && info != 3 && (info & 15) != 6))) fail("Unsupported symbol attributes: " + name);
        if (section != 0 && (info >> 4) != 0 && visibility != 1 && visibility != 2) {
            const auto [found, inserted] = exports.emplace(name, image.Symbols.size());
            if (name.empty() || (!inserted && !IdenticalOrdinaryFunctionExport(image.Symbols[found->second], symbol))) fail("Duplicate or empty export after stripping #: " + name);
        }
        if (section >= 0xff00 && (section != AbsoluteSection || (info & 15) == 6)) fail("Unsupported special symbol section: " + name);
        if ((info & 15) == 6 && section != 0 && (tls == nullptr || value > tls->MemorySize || size > tls->MemorySize - value)) fail("TLS symbol exceeds TLS segment: " + name);
        if (section != 0 && section != AbsoluteSection && (info & 15) != 6) {
            const bool functionRoot = functionSymbolRoots && (info & 15) == 2;
            mapped(value, functionRoot ? 1 : std::max<std::uint64_t>(size, 1), (info & 15) == 2 ? 1 : 0);
            if (functionRoot) translate(value, 1);
        }
        if (image.Dynamic.DynStrData.size() > std::numeric_limits<std::uint32_t>::max()) fail("String table too large");
        Io::WriteU32(image.Dynamic.DynSymData, offset, static_cast<std::uint32_t>(image.Dynamic.DynStrData.size()));
        Io::AppendString(image.Dynamic.DynStrData, name);
        if (consoleFileNames && section == 0 && !name.empty() && name == qualifiedName) image.NamedImports.push_back(image.Symbols.size());
        image.Symbols.push_back(symbol);
    }
    std::set<std::string> dependencies;
    for (const auto offset : needed) {
        const auto name = string(offset);
        if (name.empty() || name.find_first_of("\\:$\r\n") != std::string::npos) fail("Invalid dependency: " + name);
        if (dependencies.insert(name).second) image.Dependencies.push_back(name);
    }
    const auto relocationRange = [&](std::uint64_t addressTag, std::uint64_t sceAddressTag, std::uint64_t sizeTag, std::uint64_t sceSizeTag) -> std::pair<std::uint64_t, std::uint64_t> {
        if (!tags.contains(addressTag) && !tags.contains(sceAddressTag) && !tags.contains(sizeTag) && !tags.contains(sceSizeTag)) return {0, 0};
        const auto size = get(sizeTag, sceSizeTag);
        if (size % 24 != 0) fail("Invalid relocation table size");
        return {table(addressTag, sceAddressTag, size), size};
    };
    if (tags.contains(17) || tags.contains(18) || tags.contains(19)) fail("DT_REL relocations are not supported");
    if (tags.contains(7) || tags.contains(0x6100002f) || tags.contains(9) || tags.contains(0x61000033)) {
        if (get(9, 0x61000033) != 24) fail("Invalid RELA entry size");
    }
    const auto [relaOffset, relaSize] = relocationRange(7, 0x6100002f, 8, 0x61000031);
    const auto [pltOffset, pltSize] = relocationRange(23, 0x61000029, 2, 0x6100002d);
    if ((pltSize != 0 || tags.contains(20) || tags.contains(0x6100002b)) && get(20, 0x6100002b) != 7) fail("Unsupported PLT relocation format");
    if (relaSize != 0 && pltSize != 0 && relaOffset < pltOffset + pltSize && pltOffset < relaOffset + relaSize
        && relaOffset % 24 != pltOffset % 24)
        fail("Unaligned overlapping relocation tables");
    std::map<std::uint64_t, std::uint64_t> relocationTargets;
    std::vector<Domain::DynamicTag> relrTags;
    for (const auto& [tag, value] : tags)
        if (tag >= 35 && tag <= 37) relrTags.push_back({static_cast<std::int64_t>(tag), value});
    for (const auto& [target, addend] : ReadRelrRelocations(bytes, state.Headers, relrTags)) {
        mapped(target, 8, 2);
        relativeAddress(addend);
        relocationTargets.emplace(target, target + 8);
        Io::AppendU64(image.Dynamic.RelaData, target);
        Io::AppendU64(image.Dynamic.RelaData, 8);
        Io::AppendU64(image.Dynamic.RelaData, addend);
    }
    std::map<std::uint64_t, std::size_t> relativeEntries;
    const auto copyRelocations = [&](std::uint64_t offset, std::uint64_t size, std::vector<std::uint8_t>& output, bool plt) {
        output.reserve(size);
        for (std::uint64_t index = 0; index < size; index += 24) {
            if (!plt && offset + index >= pltOffset && offset + index - pltOffset < pltSize) continue;
            const auto info = Io::ReadU64(bytes, offset + index + 8);
            const auto relocation = static_cast<std::uint32_t>(info);
            if (relocation == 0) continue;
            const bool tlsDescriptor = relocation == Elfpatcher::R_X86_64_TLSDESC;
            if ((info >> 32) >= image.Symbols.size() || (plt && relocation != 7 && !tlsDescriptor) ||
                (relocation != 1 && relocation != 6 && relocation != 7 && relocation != 8 && relocation != 16 && relocation != 17 && relocation != 18 && !tlsDescriptor))
                fail("Unsupported relocation or symbol index");
            const auto& referencedSymbol = image.Symbols[info >> 32];
            if (relocation != 8 && referencedSymbol.Section == 0 && (referencedSymbol.Info >> 4) == 0 && (referencedSymbol.Visibility & 3) != 0)
                fail("Undefined local symbol has non-default visibility: " + referencedSymbol.Name);
            const auto target = Io::ReadU64(bytes, offset + index);
            const auto addend = Io::ReadU64(bytes, offset + index + 16);
            const std::uint64_t extent = tlsDescriptor ? 16 : 8;
            mapped(target, extent, 2);
            const bool relative = !plt && relocation == 8 && (info >> 32) == 0;
            if (const auto earlier = relativeEntries.find(target); relative && earlier != relativeEntries.end()) {
                relativeAddress(addend);
                Io::WriteU64(output, earlier->second + 16, addend);
                continue;
            }
            const auto next = relocationTargets.lower_bound(target);
            if ((next != relocationTargets.end() && next->first < target + extent) || (next != relocationTargets.begin() && std::prev(next)->second > target)) fail("Overlapping guest relocations");
            relocationTargets.emplace(target, target + extent);
            if (tlsDescriptor) {
                if (Io::ReadU16(bytes, 16) != Elfpatcher::ET_DYN || state.Dynlib != nullptr || tags.contains(Elfpatcher::DT_OS_SYMTAB)) fail("TLS descriptors require a standard ELF guest module");
                const auto symbolIndex = info >> 32;
                if (symbolIndex != 0) {
                    if (referencedSymbol.Section == Elfpatcher::SHN_UNDEF || (referencedSymbol.Info & 15) != Elfpatcher::STT_TLS ||
                        referencedSymbol.Name != referencedSymbol.QualifiedName || addend != 0)
                        fail("Named guest TLS descriptors require a defined TLS symbol and a zero addend");
                    if (const auto versions = tags.find(dtVersym); versions != tags.end()) {
                        const auto versionTable = translate(versions->second, (symbolIndex + 1) * 2);
                        const auto version = Io::ReadU16(bytes, versionTable + symbolIndex * 2);
                        const bool local = (referencedSymbol.Info >> 4) == Elfpatcher::STB_LOCAL;
                        if (version != 1 && (version != 0 || !local)) fail("Versioned guest TLS descriptors are not supported");
                    }
                }
                if (tls == nullptr || referencedSymbol.Value >= tls->MemorySize || addend >= tls->MemorySize - referencedSymbol.Value || target % 8 != 0)
                    fail("Invalid guest TLS descriptor");
                image.Dynamic.RelaData.insert(image.Dynamic.RelaData.end(), bytes.begin() + offset + index, bytes.begin() + offset + index + 24);
                image.HasTlsDescriptors = true;
                continue;
            }
            bool ownTlsBlock = false;
            if (relocation == 8) {
                if ((info >> 32) != 0) {
                    const auto& symbol = image.Symbols[info >> 32];
                    if (symbol.Info == 3) {
                        if (symbol.Value != 0) fail("RELATIVE relocation has a symbol");
                    } else if (symbol.Section == 0 || addend > static_cast<std::uint64_t>(std::numeric_limits<std::int64_t>::max()) || symbol.Value != addend)
                        fail("RELATIVE relocation has a symbol");
                    relativeAddress(addend);
                    Io::AppendU64(output, target);
                    Io::AppendU64(output, relocation);
                    Io::AppendU64(output, addend);
                    continue;
                }
                relativeAddress(addend);
            } else if (relocation == 1 || relocation == 6 || relocation == 7) {
                const auto& symbol = image.Symbols[info >> 32];
                if ((info >> 32) == 0 || (symbol.Info & 15) == 6 || (relocation == 7 && addend != 0) || (symbol.Section == 0 && symbol.Name.empty())) fail("Invalid guest symbol relocation");
            } else {
                const auto& symbol = image.Symbols[info >> 32];
                const bool hasTlsBlock = tls != nullptr && tls->MemorySize != 0;
                const bool sectionTlsBlock = (relocation == 16 || relocation == 17) && symbol.Info == 3 && symbol.Section == 0 && symbol.Value == 0;
                ownTlsBlock = (info >> 32) != 0 && hasTlsBlock && (sectionTlsBlock || OwnTlsSymbol(symbol));
                if (((info >> 32) == 0 && !hasTlsBlock) || ((info >> 32) != 0 && (symbol.Info & 15) != 6 && !ownTlsBlock) || (symbol.Info == 6 && symbol.Section == 0 && symbol.Name.empty() && !ownTlsBlock) || ((symbol.Info & 15) == 6 && symbol.Section != 0 && !hasTlsBlock) || (symbol.Section == 0 && symbol.Name.empty() && (symbol.Info >> 4) != 0) || (relocation == 16 && addend != 0)) fail("Invalid guest TLS relocation");
            }
            const auto position = output.size();
            output.insert(output.end(), bytes.begin() + offset + index, bytes.begin() + offset + index + 24);
            if (ownTlsBlock) Io::WriteU64(output, position + 8, relocation);
            if (relocation == 6 && addend != 0) {
                Io::WriteU64(output, position + 16, 0);
                ++image.IgnoredGlobDatAddends;
            }
            if (relative) relativeEntries.emplace(target, position);
        }
    };
    copyRelocations(relaOffset, relaSize, image.Dynamic.RelaData, false);
    copyRelocations(pltOffset, pltSize, image.Dynamic.RelaPltData, true);
    if (const auto got = value(3, 0x61000027)) image.Got = *got;
    if (const auto init = value(12, 0x6000000c)) {
        image.Init = *init;
        image.HasInit = true;
    }
    if (const auto fini = value(13, 0x6000000d)) {
        image.Fini = *fini;
        image.HasFini = true;
    }
    if (image.HasInit) mapped(image.Init, 1, 1);
    if (image.HasFini) mapped(image.Fini, 1, 1);
    const auto readLifecycleArray = [&](std::uint64_t addressTag, std::uint64_t sceAddressTag, std::uint64_t sizeTag, std::uint64_t sceSizeTag, std::vector<std::uint64_t>& entries) {
        const auto size = value(sizeTag, sceSizeTag);
        if (!size) return;
        const auto address = value(addressTag, sceAddressTag);
        if (*size != 0 && !address) fail("Incomplete guest lifecycle array");
        if (*size == 0) return;
        if (*size % 8 != 0) fail("Unaligned guest lifecycle array size");
        mapped(*address, *size, 4);
        const auto fileOffset = translate(*address, *size);
        auto overlapping = relocationTargets.lower_bound(*address);
        if (overlapping != relocationTargets.begin() && std::prev(overlapping)->second > *address)
            --overlapping;
        const auto arrayEnd = *address + *size;
        for (; overlapping != relocationTargets.end() && overlapping->first < arrayEnd; ++overlapping) {
            if (overlapping->first < *address || (overlapping->first - *address) % 8 != 0)
                fail("Misaligned guest lifecycle relocation");
        }
        std::unordered_map<std::uint64_t, std::vector<std::pair<const std::vector<std::uint8_t>*, std::size_t>>> relocationsAt;
        for (const auto* table : {&image.Dynamic.RelaData, &image.Dynamic.RelaPltData})
            for (std::size_t position = 0; position < table->size(); position += 24)
                relocationsAt[Io::ReadU64(*table, position)].emplace_back(table, position);
        for (std::uint64_t offset = 0; offset < *size; offset += 8) {
            bool relocated = false;
            const auto found = relocationsAt.find(*address + offset);
            if (found != relocationsAt.end()) {
                for (const auto& [table, position] : found->second) {
                    relocated = true;
                    const auto info = Io::ReadU64(*table, position + 8);
                    const auto addend = Io::ReadU64(*table, position + 16);
                    const auto type = static_cast<std::uint32_t>(info);
                    if (type == 8) mapped(addend, 1, 1);
                    else if (type == 1) {
                        const auto& symbol = image.Symbols.at(info >> 32);
                        if ((symbol.Info & 15) != 2 || addend != 0) fail("Invalid guest lifecycle function relocation");
                        if (symbol.Section != 0 && symbol.Section != AbsoluteSection) mapped(symbol.Value, 1, 1);
                    } else fail("Unsupported guest lifecycle relocation");
                }
            }
            if (!relocated && Io::ReadU64(bytes, fileOffset + offset) != 0) fail("Unrelocated guest lifecycle pointer");
            entries.push_back(*address + offset);
        }
    };
    readLifecycleArray(25, 0x60000019, 27, 0x6000001b, image.InitArray);
    readLifecycleArray(26, 0x6000001a, 28, 0x6000001c, image.FiniArray);
    const auto preinitAddress = value(32, 0x60000020);
    const auto preinitSize = value(33, 0x60000021);
    if (preinitAddress && *preinitAddress != 0 && !preinitSize) fail("Incomplete guest lifecycle array");
    if (preinitSize && *preinitSize != 0 && !preinitAddress) fail("Incomplete guest lifecycle array");
    if (preinitSize && *preinitSize != 0 && !image.HasInit) fail("Guest PREINIT_ARRAY has no module initializer");
    image.Headers = std::move(state.Headers);
    image.Bytes = std::move(bytes);
    return image;
} catch (Domain::RelinkerException& error) {
    if (error.InputPath.empty()) error.InputPath = Io::Utf8Path(path);
    throw;
}

}
