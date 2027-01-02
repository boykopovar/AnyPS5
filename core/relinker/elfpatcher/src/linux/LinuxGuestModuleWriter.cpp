#include <elfpatcher/general/GuestModuleWriter.hpp>
#include <elfpatcher/general/AddressDistance.hpp>
#include <elfpatcher/general/ElfConstants.hpp>
#include <codegen/x86/Amd64OnlySubstitutionTable.hpp>
#include <codegen/x86/SharedStubData.hpp>
#include <codegen/x86/StubBodyBuilder.hpp>
#include <io/BufferUtils.hpp>
#include <algorithm>
#include <bit>
#include <limits>
#include <optional>
#include <set>
#include <span>
#include <utility>
#include <vector>

namespace Elfpatcher {

namespace {

constexpr std::uint64_t kGuestLoadAlignmentLimit = 0x80000000;

void validateRelroCoverage(
    const std::vector<Domain::ProgramHeader>& inputHeaders,
    Domain::ProgramHeader& relro
) {
    if (relro.FileSize > relro.MemorySize)
        throw Domain::RelinkerException("PT_GNU_RELRO file size exceeds memory size", relro.MappedAddress);
    if (relro.MemorySize == 0)
        return;
    if (relro.MemorySize > std::numeric_limits<std::uint64_t>::max() - relro.MappedAddress)
        throw Domain::RelinkerException("PT_GNU_RELRO virtual address overflow", relro.MappedAddress);
    constexpr std::uint64_t pageMask = kDefaultLoadAlignment - 1;
    const auto relroStart = relro.MappedAddress & ~pageMask;
    const auto relroEnd = (relro.MappedAddress + relro.MemorySize) & ~pageMask;
    if (relroStart == relroEnd) return;

    std::vector<std::pair<std::uint64_t, std::uint64_t>> mappedRanges;
    std::vector<std::pair<std::uint64_t, std::uint64_t>> paddedRanges;
    for (const auto& header : inputHeaders) {
        if (header.Type != PT_LOAD || header.MemorySize == 0 || header.Flags == 0) continue;
        const auto size = std::max(header.FileSize, header.MemorySize);
        if (size > std::numeric_limits<std::uint64_t>::max() - header.MappedAddress) continue;
        const auto start = header.MappedAddress & ~pageMask;
        const auto endBytes = header.MappedAddress + size;
        if (endBytes > std::numeric_limits<std::uint64_t>::max() - pageMask) continue;
        const auto end = (endBytes + pageMask) & ~pageMask;
        if (start < end)
            mappedRanges.emplace_back(start, end);
        const auto alignment = header.Alignment > pageMask + 1 && std::has_single_bit(header.Alignment) ? header.Alignment : pageMask + 1;
        if (start < end && end <= std::numeric_limits<std::uint64_t>::max() - (alignment - 1))
            paddedRanges.emplace_back(start, (end + alignment - 1) & ~(alignment - 1));
    }
    std::sort(mappedRanges.begin(), mappedRanges.end());
    auto coveredUntil = relroStart;
    for (const auto& [start, end] : mappedRanges) {
        if (start > coveredUntil) break;
        if (end > coveredUntil) coveredUntil = end;
        if (coveredUntil >= relroEnd) return;
    }
    std::sort(paddedRanges.begin(), paddedRanges.end());
    auto paddedUntil = relroStart;
    for (const auto& [start, end] : paddedRanges) {
        if (start > paddedUntil) break;
        if (end > paddedUntil) paddedUntil = end;
    }
    const bool mappedInTail = std::any_of(mappedRanges.begin(), mappedRanges.end(), [&](const auto& range) { return range.first >= coveredUntil && range.first < relroEnd; });
    if (coveredUntil <= relro.MappedAddress || paddedUntil < relroEnd || mappedInTail)
        throw Domain::RelinkerException("PT_GNU_RELRO is not covered by PT_LOAD pages", relro.MappedAddress);
    relro.MemorySize = coveredUntil - relro.MappedAddress;
    relro.FileSize = std::min(relro.FileSize, relro.MemorySize);
}

}

std::vector<std::uint8_t> GuestModuleWriter::WriteLinux(const Relinker::GuestImage& image, const std::vector<std::string>& dependencies, const std::string& runPath, const bool deferInitialization, const std::vector<std::string>& deferredDependencies) const {
    auto bytes = image.Bytes;
    std::vector<Domain::ProgramHeader> headers;
    std::uint64_t end = 0;
    bool hasRelro = false;
    for (auto header : image.Headers) {
        if (header.Type == PT_GNU_RELRO) {
            validateRelroCoverage(image.Headers, header);
            if (header.MemorySize == 0) continue;
            if (hasRelro)
                throw Domain::RelinkerException("Multiple RELRO ranges are not supported on Linux output: the loader only protects one PT_GNU_RELRO segment", header.MappedAddress);
            hasRelro = true;
            headers.push_back(header);
            continue;
        }
        if (header.Type != 1 && header.Type != 7 && header.Type != 0x6474e550 && header.Type != PT_GNU_STACK) continue;
        if (header.Type == 1) {
            if (header.MemorySize == 0) continue;
            end = std::max(end, header.MappedAddress + header.MemorySize);
            if (header.Flags == 0) continue;
            header.Flags |= 4;
        }
        if (header.Type == 7) header.Alignment = std::max<std::uint64_t>(header.Alignment, 1);
        headers.push_back(header);
    }
    const auto lastStack = std::find_if(headers.rbegin(), headers.rend(), [](const auto& header) { return header.Type == PT_GNU_STACK; });
    if (lastStack == headers.rend()) {
        headers.push_back({PT_GNU_STACK, PF_R | PF_W, 0, 0, 0, 0, 0, 16});
    } else {
        auto lastIndex = static_cast<std::size_t>(std::distance(lastStack, headers.rend()) - 1);
        for (std::size_t i = 0; i < lastIndex; ++i) {
            if (headers[i].Type == PT_GNU_STACK) {
                headers.erase(headers.begin() + static_cast<std::ptrdiff_t>(i));
                --i;
                --lastIndex;
            }
        }
    }
    std::vector<Domain::ProgramHeader> loads;
    for (const auto& header : headers)
        if (header.Type == 1) loads.push_back(header);
    std::stable_sort(loads.begin(), loads.end(), [](const auto& left, const auto& right) { return left.MappedAddress < right.MappedAddress; });
    for (std::size_t index = 0, next = 0; index < headers.size(); ++index)
        if (headers[index].Type == 1) headers[index] = loads[next++];
    if (end >std::numeric_limits<std::uint64_t>::max() - 0x4000) throw Domain::RelinkerException("Guest virtual address overflow");
    Io::AlignBuffer(bytes, 0x4000);
    const auto extraOffset = bytes.size();
    const auto extraAddress = Io::AlignUp64(end, 0x4000);
    const auto address = [&] { return extraAddress + bytes.size() - extraOffset; };
    const bool passesModuleArgs = image.HasInit && !deferInitialization;
    std::uint64_t argsSlot = 0;
    std::uint64_t resultSlot = 0;
    if (passesModuleArgs) {
        Io::AlignBuffer(bytes, 8);
        argsSlot = address();
        bytes.insert(bytes.end(), 8, 0);
        resultSlot = address();
        bytes.insert(bytes.end(), 8, 0);
    }
    auto strings = image.Dynamic.DynStrData;
    auto symbols = image.Dynamic.DynSymData;
    constexpr std::uint64_t kGlobDat = 6;
    const auto addString = [&](const std::string& value) {
        if (strings.size() > std::numeric_limits<std::uint32_t>::max()) throw Domain::RelinkerException("Guest string table too large");
        const auto offset = static_cast<std::uint32_t>(strings.size());
        Io::AppendString(strings, value);
        return offset;
    };
    for (const auto index : image.PlatformTlsResolverImports)
        Io::WriteU32(symbols, index * 24, addString("__tls_get_addr"));
    std::optional<std::uint64_t> zeroExportThunk;
    for (std::size_t index = 1; index < image.Symbols.size(); ++index) {
        const auto& symbol = image.Symbols[index];
        if (symbol.Value != 0 || symbol.Section == 0 || symbol.Section >= 0xff00 || (symbol.Info >> 4) == 0 ||
            (symbol.Info & 15) != 2 || symbol.Visibility == 1 || symbol.Visibility == 2) continue;
        if (!zeroExportThunk) {
            zeroExportThunk = address();
            if (*zeroExportThunk > static_cast<std::uint64_t>(std::numeric_limits<std::int32_t>::max()) - 5)
                throw Domain::RelinkerException("Guest export at address 0 exceeds relative branch range");
            bytes.push_back(0xe9);
            Io::AppendU32(bytes, static_cast<std::uint32_t>(-static_cast<std::int32_t>(*zeroExportThunk + 5)));
        }
        Io::WriteU64(symbols, index * 24 + 8, *zeroExportThunk);
    }
    if (!image.BindingAliases.empty()) {
        if (symbols.size() % 24 != 0) throw Domain::RelinkerException("Invalid guest symbol table for binding aliases");
        const auto originalCount = symbols.size() / 24;
        std::set<std::string> names;
        for (std::size_t index = 0; index < originalCount; ++index) {
            const auto offset = Io::ReadU32(symbols, index * 24);
            if (offset >= strings.size()) throw Domain::RelinkerException("Invalid guest binding alias string offset");
            const auto start = strings.begin() + offset;
            const auto end = std::find(start, strings.end(), 0);
            if (end == strings.end()) throw Domain::RelinkerException("Unterminated guest binding alias string");
            if (Io::ReadU16(symbols, index * 24 + 6) != 0) names.emplace(start, end);
        }
        for (const auto& [index, name] : image.BindingAliases) {
            if (index == 0 || index >= originalCount) throw Domain::RelinkerException("Invalid guest binding alias symbol index");
            const auto offset = index * 24;
            const auto visibility = symbols[offset + 5] & 3;
            if (Io::ReadU16(symbols, offset + 6) == 0 || (symbols[offset + 4] >> 4) == 0 || visibility == 1 || visibility == 2)
                throw Domain::RelinkerException("Guest binding alias requires an exported definition");
            if (name.empty() || name.find('\0') != std::string::npos || !names.insert(name).second)
                throw Domain::RelinkerException("Duplicate or empty guest binding alias: " + name);
            if (symbols.size() / 24 >= std::numeric_limits<std::uint32_t>::max()) throw Domain::RelinkerException("Guest binding alias symbol table too large");
            const std::vector<std::uint8_t> symbol(symbols.begin() + offset, symbols.begin() + offset + 24);
            const auto entry = symbols.size();
            symbols.insert(symbols.end(), symbol.begin(), symbol.end());
            Io::WriteU32(symbols, entry, addString(name));
        }
    }
    std::vector<std::uint64_t> needed;
    for (const auto& dependency : dependencies) needed.push_back(addString(dependency));
    if (!image.PlatformTlsResolverImports.empty()) needed.push_back(addString("ld-linux-x86-64.so.2"));
    const auto addUndefinedImport = [&](const std::string& name) {
        const auto nameOffset = addString(name);
        const auto entry = symbols.size();
        symbols.resize(entry + 24, 0);
        Io::WriteU32(symbols, entry, nameOffset);
        symbols[entry + 4] = 0x12;
        Io::WriteU16(symbols, entry + 6, 0);
        return entry / 24;
    };
    auto relaData = image.Dynamic.RelaData;
    std::uint64_t argsImport = 0;
    std::uint64_t resultImport = 0;
    const auto addGlobDat = [&](std::uint64_t slot, std::uint64_t symbol) {
        const auto entry = relaData.size();
        relaData.resize(entry + 24, 0);
        Io::WriteU64(relaData, entry, slot);
        Io::WriteU64(relaData, entry + 8, (symbol << 32) | kGlobDat);
    };
    std::uint64_t lifecycleTable = 0;
    if (deferInitialization) {
        constexpr char exportName[] = "__aps5_guest_lifecycle_nid_no_patch";
        if (std::any_of(image.Symbols.begin(), image.Symbols.end(), [&](const auto& symbol) { return symbol.Name == exportName; }))
            throw Domain::RelinkerException("Reserved guest lifecycle export is already present");
        Io::AlignBuffer(bytes, 8);
        lifecycleTable = address();
        const auto pointer = [&](std::uint64_t target, bool relocate = true) {
            const auto slot = address();
            Io::AppendU64(bytes, 0);
            if (!relocate) return;
            Io::AppendU64(relaData, slot);
            Io::AppendU64(relaData, 8);
            Io::AppendU64(relaData, target);
        };
        Io::AppendU64(bytes, 0x415053354c494658ull);
        pointer(0);
        pointer(image.Init, image.HasInit);
        pointer(image.Fini, image.HasFini);
        Io::AppendU64(bytes, image.InitArray.size());
        Io::AppendU64(bytes, image.FiniArray.size());
        Io::AppendU64(bytes, 0);
        Io::AppendU64(bytes, 0);
        for (const auto slot : image.InitArray) pointer(slot);
        for (const auto slot : image.FiniArray) pointer(slot);
        if (deferredDependencies.size() > Relinker::GuestMaximumDeferredDependencies)
            throw Domain::RelinkerException("Too many deferred guest dependencies: " + std::to_string(deferredDependencies.size()));
        if (!deferredDependencies.empty()) {
            Io::AppendU32(bytes, Relinker::GuestDeferredDependenciesMagic);
            Io::AppendU32(bytes, static_cast<std::uint32_t>(deferredDependencies.size()));
            for (const auto& name : deferredDependencies) Io::AppendString(bytes, name);
        }
        const auto entry = symbols.size();
        symbols.resize(entry + 24, 0);
        Io::WriteU32(symbols, entry, addString(exportName));
        symbols[entry + 4] = 0x11;
        Io::WriteU16(symbols, entry + 6, 1);
        Io::WriteU64(symbols, entry + 8, lifecycleTable);
        Io::WriteU64(symbols, entry + 16, address() - lifecycleTable);
    }
    if (passesModuleArgs) {
        argsImport = addUndefinedImport("__aps5_get_pending_module_args_nid_no_patch");
        resultImport = addUndefinedImport("__aps5_set_module_init_result_nid_no_patch");
        addGlobDat(argsSlot, argsImport);
        addGlobDat(resultSlot, resultImport);
    }
    const auto soname = addString(image.OutputName);
    const auto search = addString(runPath);
    const auto strAddress = address();
    bytes.insert(bytes.end(), strings.begin(), strings.end());
    Io::AlignBuffer(bytes, 8);
    const auto symAddress = address();
    bytes.insert(bytes.end(), symbols.begin(), symbols.end());
    const auto hashAddress = address();
    const auto count = static_cast<std::uint32_t>(symbols.size() / 24);
    const auto bucketCount = std::max<std::uint32_t>(count, 1);
    std::vector<std::uint32_t> buckets(bucketCount), chains(count);
    for (std::uint32_t index = count; index-- > 1;) {
        std::uint32_t hash = 0;
        for (auto offset = Io::ReadU32(symbols, index * 24); offset < strings.size() && strings[offset] != 0; ++offset) {
            hash = (hash << 4u) + strings[offset];
            hash = (hash ^ ((hash & 0xf0000000u) >> 24u)) & 0x0fffffffu;
        }
        chains[index] = buckets[hash % bucketCount];
        buckets[hash % bucketCount] = index;
    }
    Io::AppendU32(bytes, bucketCount);
    Io::AppendU32(bytes, count);
    for (const auto bucket : buckets) Io::AppendU32(bytes, bucket);
    for (const auto chain : chains) Io::AppendU32(bytes, chain);
    Io::AlignBuffer(bytes, 8);
    const auto relaAddress = address();
    bytes.insert(bytes.end(), relaData.begin(), relaData.end());
    const auto pltAddress = address();
    bytes.insert(bytes.end(), image.Dynamic.RelaPltData.begin(), image.Dynamic.RelaPltData.end());
    constexpr std::size_t kArgsDisplacement = 3, kTargetDisplacement = 0x11, kResultDisplacement = 0x19;
    constexpr std::size_t kStubSize = 0x1f;
    const auto stubDisplacement = [](std::uint64_t target, std::uint64_t next) {
        std::int64_t distance = 0;
        if (!SignedDistance(target, next, distance) || distance < std::numeric_limits<std::int32_t>::min() || distance > std::numeric_limits<std::int32_t>::max())
            throw Domain::RelinkerException("Guest initializer exceeds relative branch range");
        return static_cast<std::uint32_t>(static_cast<std::int32_t>(distance));
    };
    const auto lifecycle = [&](std::uint64_t target) {
        if (!image.HasInit) return std::uint64_t{};
        const auto start = address();
        std::vector<std::uint8_t> stub(kStubSize, 0xc3);
        stub[0x00] = 0x50;
        stub[0x01] = 0xff; stub[0x02] = 0x15;
        Io::WriteU32(stub, kArgsDisplacement, stubDisplacement(argsSlot, start + 7));
        stub[0x07] = 0x48; stub[0x08] = 0x8b; stub[0x09] = 0x38;
        stub[0x0a] = 0x48; stub[0x0b] = 0x8b; stub[0x0c] = 0x70; stub[0x0d] = 0x08;
        stub[0x0e] = 0x31; stub[0x0f] = 0xd2;
        stub[0x10] = 0xe8;
        Io::WriteU32(stub, kTargetDisplacement, stubDisplacement(target, start + 0x15));
        stub[0x15] = 0x89; stub[0x16] = 0xc7;
        stub[0x17] = 0xff; stub[0x18] = 0x15;
        Io::WriteU32(stub, kResultDisplacement, stubDisplacement(resultSlot, start + 0x1d));
        stub[0x1d] = 0x58;
        stub[0x1e] = 0xc3;
        bytes.insert(bytes.end(), stub.begin(), stub.end());
        return start;
    };
    const auto finalizer = [&](std::uint64_t target) {
        if (!image.HasFini) return std::uint64_t{};
        const auto start = address();
        std::int64_t distance = 0;
        if (!SignedDistance(target, start + 11, distance) || distance < std::numeric_limits<std::int32_t>::min() || distance > std::numeric_limits<std::int32_t>::max())
            throw Domain::RelinkerException("Guest finaliser exceeds relative branch range");
        bytes.insert(bytes.end(), {0x31, 0xff, 0x31, 0xf6, 0x31, 0xd2, 0xe9});
        Io::AppendU32(bytes, static_cast<std::uint32_t>(distance));
        return start;
    };
    const auto init = deferInitialization ? 0 : lifecycle(image.Init);
    auto fini = deferInitialization ? 0 : finalizer(image.Fini);
    if (deferInitialization && (image.HasFini || !image.FiniArray.empty())) {
        fini = address();
        bytes.insert(bytes.end(), {0x48, 0x83, 0x3d});
        Io::AppendU32(bytes, stubDisplacement(lifecycleTable + 48, address() + 5));
        bytes.push_back(2);
        bytes.insert(bytes.end(), {0x0f, 0x85});
        const auto skip = bytes.size();
        Io::AppendU32(bytes, 0);
        bytes.insert(bytes.end(), {0x48, 0xc7, 0x05});
        Io::AppendU32(bytes, stubDisplacement(lifecycleTable + 48, address() + 8));
        Io::AppendU32(bytes, 4);
        bytes.insert(bytes.end(), {0x48, 0x83, 0xec, 8});
        for (auto slot = image.FiniArray.rbegin(); slot != image.FiniArray.rend(); ++slot) {
            bytes.insert(bytes.end(), {0x48, 0x8b, 0x05});
            Io::AppendU32(bytes, stubDisplacement(*slot, address() + 4));
            bytes.insert(bytes.end(), {0x48, 0x85, 0xc0, 0x74, 8, 0x31, 0xff, 0x31, 0xf6, 0x31, 0xd2, 0xff, 0xd0});
        }
        if (image.HasFini) {
            bytes.insert(bytes.end(), {0x31, 0xff, 0x31, 0xf6, 0x31, 0xd2, 0xe8});
            Io::AppendU32(bytes, stubDisplacement(image.Fini, address() + 4));
        }
        bytes.insert(bytes.end(), {0x48, 0x83, 0xc4, 8});
        Io::WriteU32(bytes, skip, static_cast<std::uint32_t>(bytes.size() - skip - 4));
        bytes.push_back(0xc3);
    }
    Io::AlignBuffer(bytes, 8);
    const auto dynamicOffset = bytes.size();
    const auto dynamicAddress = address();
    const auto tag = [&](std::uint64_t key, std::uint64_t value) { Io::AppendU64(bytes, key); Io::AppendU64(bytes, value); };
    for (const auto offset : needed) tag(1, offset);
    tag(14, soname);
    tag(29, search);
    tag(4, hashAddress);
    tag(5, strAddress);
    tag(10, strings.size());
    tag(6, symAddress);
    tag(11, 24);
    if (!relaData.empty()) {
        tag(7, relaAddress);
        tag(8, relaData.size());
        tag(9, 24);
    }
    if (!image.Dynamic.RelaPltData.empty()) {
        tag(23, pltAddress);
        tag(2, image.Dynamic.RelaPltData.size());
        tag(20, 7);
        tag(3, image.Got);
    }
    if (!deferInitialization && !image.InitArray.empty()) { tag(25, image.InitArray.front()); tag(27, image.InitArray.size() * 8); }
    if (!deferInitialization && !image.FiniArray.empty()) { tag(26, image.FiniArray.front()); tag(28, image.FiniArray.size() * 8); }
    if (init != 0) tag(12, init);
    if (fini != 0) tag(13, fini);
    tag(30, DF_BIND_NOW | (image.Symbolic ? DF_SYMBOLIC : 0));
    tag(0, 0);
    const auto dynamicSize = bytes.size() - dynamicOffset;
    using namespace Codegen::Amd64OnlySubstitutionTable;
    const auto checkedAdd = [](const std::uint64_t left, const std::uint64_t right, const std::uint64_t offset) {
        if (right > std::numeric_limits<std::uint64_t>::max() - left)
            throw Domain::RelinkerException("AMD-only guest stub address overflow", offset);
        return left + right;
    };
    const auto displacement = [](const std::uint64_t target, const std::uint64_t next, const std::uint64_t offset) {
        if (target >= next) {
            const auto distance = target - next;
            if (distance > static_cast<std::uint64_t>(std::numeric_limits<std::int32_t>::max()))
                throw Domain::RelinkerException("AMD-only guest stub exceeds rel32 range", offset);
            return static_cast<std::int32_t>(distance);
        }
        const auto distance = next - target;
        if (distance > static_cast<std::uint64_t>(std::numeric_limits<std::int32_t>::max()) + 1)
            throw Domain::RelinkerException("AMD-only guest stub exceeds rel32 range", offset);
        return static_cast<std::int32_t>(-static_cast<std::int64_t>(distance));
    };
    std::optional<std::uint64_t> sharedDataAddress;
    if (Codegen::UsesSharedStubData(image.Trampolines)) {
        bytes.resize(Io::AlignUp(bytes.size(), kStubAlignment), kTrapFill);
        sharedDataAddress = checkedAdd(extraAddress, bytes.size() - extraOffset, 0);
        const auto shared = Codegen::SharedStubData();
        bytes.insert(bytes.end(), shared.begin(), shared.end());
    }
    for (const auto& site : image.Trampolines) {
        if (site.OriginalBytes.size() != site.Length ||
            (site.InPlace ? site.Body.size() != site.Length :
             site.Length < kJmpRel32.Size ||
             site.Body.size() < kJmpRel32.Size ||
             site.ReturnBranchOffset > site.Body.size() - kJmpRel32.Size ||
             site.Body[site.ReturnBranchOffset] != kJmpRel32.Bytes[0]))
            throw Domain::RelinkerException("Invalid AMD-only guest trampoline site", site.Offset);
        if (site.Offset > image.Bytes.size() || site.Length > image.Bytes.size() - site.Offset)
            throw Domain::RelinkerException("AMD-only guest instruction is outside the original image", site.Offset);
        const auto mapped = std::any_of(image.Headers.begin(), image.Headers.end(), [&](const auto& header) {
            if (header.Type != 1 || (header.Flags & 1) == 0 ||
                site.Address < header.MappedAddress || site.Offset < header.Offset)
                return false;
            const auto addressDelta = site.Address - header.MappedAddress;
            const auto offsetDelta = site.Offset - header.Offset;
            return addressDelta == offsetDelta && addressDelta <= header.FileSize &&
                   site.Length <= header.FileSize - addressDelta;
        });
        if (!mapped)
            throw Domain::RelinkerException("AMD-only guest instruction is outside an executable segment", site.Offset);
        if (!std::equal(site.OriginalBytes.begin(), site.OriginalBytes.end(),
                        bytes.begin() + static_cast<std::ptrdiff_t>(site.Offset)))
            throw Domain::RelinkerException("AMD-only guest site bytes changed before patching", site.Offset);
        if (site.InPlace) {
            std::copy(site.Body.begin(), site.Body.end(), bytes.begin() + static_cast<std::ptrdiff_t>(site.Offset));
            continue;
        }
        bytes.resize(Io::AlignUp(bytes.size(), kStubAlignment), kTrapFill);
        const auto stubOffset = bytes.size();
        const auto stubAddress = checkedAdd(extraAddress, stubOffset - extraOffset, site.Offset);
        checkedAdd(stubAddress, site.Body.size(), site.Offset);
        const auto returnAddress = checkedAdd(site.Address, site.Length, site.Offset);
        const auto stubReturn = checkedAdd(stubAddress, site.ReturnBranchOffset + kJmpRel32.Size, site.Offset);
        const auto siteNext = checkedAdd(site.Address, kJmpRel32.Size, site.Offset);
        const auto returnDisplacement = displacement(returnAddress, stubReturn, site.Offset);
        const auto siteDisplacement = displacement(stubAddress, siteNext, site.Offset);
        bytes.insert(bytes.end(), site.Body.begin(), site.Body.end());
        Codegen::ApplyStubRelocations(std::span<std::uint8_t>(bytes.data() + stubOffset, site.ReturnBranchOffset), site.Relocations, site.Address, stubAddress, site.Offset, sharedDataAddress);
        Io::WriteU32(bytes, stubOffset + site.ReturnBranchOffset + 1,
                     static_cast<std::uint32_t>(returnDisplacement));
        std::fill_n(bytes.begin() + static_cast<std::ptrdiff_t>(site.Offset), site.Length, kNop1.Bytes[0]);
        bytes[static_cast<std::size_t>(site.Offset)] = kJmpRel32.Bytes[0];
        Io::WriteU32(bytes, static_cast<std::size_t>(site.Offset + 1),
                     static_cast<std::uint32_t>(siteDisplacement));
    }
    const auto phOffset = bytes.size();
    const auto phCount = headers.size() + 2;
    if (phCount > std::numeric_limits<std::uint16_t>::max()) throw Domain::RelinkerException("Too many guest program headers");
    const auto extraSize = bytes.size() + phCount * 56 - extraOffset;
    const auto sources = headers;
    std::vector<std::size_t> order;
    for (std::size_t index = 0; index < headers.size(); ++index)
        if (headers[index].Type == 1) order.push_back(index);
    std::vector<std::vector<std::uint8_t>> prefixes(headers.size());
    std::vector<bool> moved(headers.size(), false);
    std::vector<std::uint64_t> copyStarts(headers.size(), 0);
    auto cursor = static_cast<std::uint64_t>(bytes.size() + phCount * 56);
    for (std::size_t position = 0; position < order.size(); ++position) {
        auto& load = headers[order[position]];
        const auto prefix = load.MappedAddress % kDefaultLoadAlignment;
        const bool congruent = load.Offset % kDefaultLoadAlignment == prefix;
        if (congruent && prefix == 0) continue;
        const auto pageStart = load.MappedAddress - prefix;
        std::vector<std::uint8_t> page(static_cast<std::size_t>(prefix), 0);
        std::vector<bool> covered(static_cast<std::size_t>(prefix), false);
        for (std::size_t below = 0; below < position; ++below) {
            const auto& other = sources[order[below]];
            const auto start = std::max(other.MappedAddress, pageStart);
            const auto end = std::min(other.MappedAddress + other.MemorySize, load.MappedAddress);
            for (auto address = start; address < end; ++address) {
                const auto relative = address - other.MappedAddress;
                covered[static_cast<std::size_t>(address - pageStart)] = true;
                page[static_cast<std::size_t>(address - pageStart)] = relative < other.FileSize ? bytes[static_cast<std::size_t>(other.Offset + relative)] : 0;
            }
        }
        const auto mapped = load.Offset - prefix;
        bool differs = !congruent;
        for (std::size_t index = 0; index < page.size() && !differs; ++index)
            differs = covered[index] && bytes[static_cast<std::size_t>(mapped) + index] != page[index];
        if (!differs) continue;
        const auto alignment = std::max<std::uint64_t>(load.Alignment, kDefaultLoadAlignment);
        if (alignment >= kGuestLoadAlignmentLimit)
            throw Domain::RelinkerException("Guest PT_LOAD alignment is too large to place after a shared page", load.MappedAddress);
        const auto start = Io::AlignUp64(cursor, alignment) + load.MappedAddress % alignment - prefix;
        load.Offset = start + prefix;
        cursor = load.Offset + load.FileSize;
        copyStarts[order[position]] = start;
        prefixes[order[position]] = std::move(page);
        moved[order[position]] = true;
    }
    headers.push_back({1, 7, extraOffset, extraAddress, extraAddress, extraSize, extraSize, 0x4000});
    headers.push_back({2, 6, dynamicOffset, dynamicAddress, dynamicAddress, dynamicSize, dynamicSize, 8});
    for (const auto& header : headers) {
        Io::AppendU32(bytes, header.Type);
        Io::AppendU32(bytes, header.Flags);
        Io::AppendU64(bytes, header.Offset);
        Io::AppendU64(bytes, header.MappedAddress);
        Io::AppendU64(bytes, header.PhysicalAddress);
        Io::AppendU64(bytes, header.FileSize);
        Io::AppendU64(bytes, header.MemorySize);
        Io::AppendU64(bytes, header.Alignment);
    }
    for (const auto index : order) {
        if (!moved[index]) continue;
        if (bytes.size() > copyStarts[index])
            throw Domain::RelinkerException("Guest load copy overlaps the output", sources[index].MappedAddress);
        bytes.resize(static_cast<std::size_t>(copyStarts[index]), 0);
        bytes.insert(bytes.end(), prefixes[index].begin(), prefixes[index].end());
        const auto offset = bytes.size();
        bytes.resize(offset + static_cast<std::size_t>(sources[index].FileSize));
        std::copy_n(bytes.begin() + static_cast<std::ptrdiff_t>(sources[index].Offset), static_cast<std::size_t>(sources[index].FileSize), bytes.begin() + static_cast<std::ptrdiff_t>(offset));
    }
    std::fill_n(bytes.begin() + 7, 9, std::uint8_t{0});
    Io::WriteU16(bytes, 16, 3);
    Io::WriteU64(bytes, 24, 0);
    Io::WriteU64(bytes, 32, phOffset);
    Io::WriteU64(bytes, 40, 0);
    Io::WriteU16(bytes, 56, static_cast<std::uint16_t>(phCount));
    Io::WriteU16(bytes, 58, 0);
    Io::WriteU16(bytes, 60, 0);
    Io::WriteU16(bytes, 62, 0);
    return bytes;
}

}
