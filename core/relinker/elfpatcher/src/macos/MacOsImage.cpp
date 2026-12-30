#include <elfpatcher/macos/MacOsImage.hpp>
#include <elfpatcher/macos/MacOsCodeSignature.hpp>
#include <elfpatcher/general/ElfConstants.hpp>
#include <elfpatcher/general/ProgramHeaderLayoutBuilder.hpp>
#include <elfpatcher/windows/WindowsStubEmitter.hpp>
#include <elfpatcher/windows/WindowsTrampolineBuilder.hpp>
#include <codegen/x86/X64InstructionDecoder.hpp>
#include <relinker/analysis/CodeInstructionCollector.hpp>
#include <io/BufferUtils.hpp>
#include <algorithm>
#include <bit>
#include <iomanip>
#include <initializer_list>
#include <limits>
#include <map>
#include <memory>
#include <optional>
#include <set>
#include <sstream>
#include <string_view>

namespace Elfpatcher::MacOs {

namespace {

using Windows::LoadRva;

constexpr std::uint64_t PageSize = 0x1000;
constexpr std::uint64_t LowReserveEnd = 0x100000000;
constexpr std::uint64_t UserAddressEnd = 0x7fffffe00000;

constexpr std::uint32_t MhMagic64 = 0xfeedfacf;
constexpr std::uint32_t CpuTypeX8664 = 0x01000007;
constexpr std::uint32_t CpuSubtypeX8664All = 3;
constexpr std::uint32_t MhExecute = 2;
constexpr std::uint32_t MhDylib = 6;
constexpr std::uint32_t MhNoUndefs = 0x1;
constexpr std::uint32_t MhDyldLink = 0x4;
constexpr std::uint32_t MhTwoLevel = 0x80;
constexpr std::uint32_t MhWeakDefines = 0x8000;

constexpr std::uint32_t LcSegment64 = 0x19;
constexpr std::uint32_t LcSymtab = 0x2;
constexpr std::uint32_t LcDysymtab = 0xb;
constexpr std::uint32_t LcLoadDylib = 0xc;
constexpr std::uint32_t LcIdDylib = 0xd;
constexpr std::uint32_t LcLoadDylinker = 0xe;
constexpr std::uint32_t LcUuid = 0x1b;
constexpr std::uint32_t LcRpath = 0x8000001c;
constexpr std::uint32_t LcDyldInfoOnly = 0x80000022;
constexpr std::uint32_t LcMain = 0x80000028;
constexpr std::uint32_t LcBuildVersion = 0x32;
constexpr std::uint32_t LcCodeSignature = 0x1d;

constexpr std::uint32_t VmProtRead = 1;
constexpr std::uint32_t VmProtWrite = 2;
constexpr std::uint32_t VmProtExecute = 4;

constexpr std::uint32_t SectionModInitFuncPointers = 0x9;

constexpr std::uint8_t RebaseTypePointer = 1;
constexpr std::uint8_t RebaseOpcodeDone = 0x00;
constexpr std::uint8_t RebaseOpcodeSetTypeImm = 0x10;
constexpr std::uint8_t RebaseOpcodeSetSegmentAndOffsetUleb = 0x20;
constexpr std::uint8_t RebaseOpcodeDoRebaseImmTimes = 0x50;

constexpr std::uint8_t BindTypePointer = 1;
constexpr std::uint8_t BindSpecialDylibFlatLookup = 0x0e;
constexpr std::uint8_t BindSymbolFlagsWeakImport = 0x1;
constexpr std::uint8_t BindOpcodeDone = 0x00;
constexpr std::uint8_t BindOpcodeSetDylibSpecialImm = 0x30;
constexpr std::uint8_t BindOpcodeSetSymbolTrailingFlagsImm = 0x40;
constexpr std::uint8_t BindOpcodeSetTypeImm = 0x50;
constexpr std::uint8_t BindOpcodeSetAddendSleb = 0x60;
constexpr std::uint8_t BindOpcodeSetSegmentAndOffsetUleb = 0x70;
constexpr std::uint8_t BindOpcodeDoBind = 0x90;

constexpr std::uint64_t MetaVersion = 2;
constexpr std::size_t MetaLoadBias = 0x08;
constexpr std::size_t MetaAllocateSlot = 0x10;
constexpr std::size_t MetaRegisterSlot = 0x18;
constexpr std::size_t MetaTlsDescriptor = 0x20;
constexpr std::size_t MetaTlsKey = MetaTlsDescriptor + 0x28;
constexpr std::size_t MetaCxaAtexitSlot = 0x50;
constexpr std::size_t MetaHeaderCount = 0x58;
constexpr std::size_t MetaHeaders = 0x60;

constexpr std::uint8_t EntryStub[] = {
    0x31, 0xc9, 0x48, 0x83, 0x3c, 0xca, 0x00, 0x74, 0x05, 0x48, 0xff, 0xc1, 0xeb, 0xf4, 0x48, 0x8d,
    0x44, 0x0f, 0x03, 0x48, 0xc1, 0xe0, 0x03, 0x48, 0x29, 0xc4, 0x48, 0x83, 0xe4, 0xf0, 0x48, 0x89,
    0x3c, 0x24, 0x45, 0x31, 0xc0, 0x49, 0x39, 0xf8, 0x74, 0x0e, 0x4e, 0x8b, 0x0c, 0xc6, 0x4e, 0x89,
    0x4c, 0xc4, 0x08, 0x49, 0xff, 0xc0, 0xeb, 0xed, 0x48, 0xc7, 0x44, 0xfc, 0x08, 0x00, 0x00, 0x00,
    0x00, 0x4c, 0x8d, 0x54, 0xfc, 0x10, 0x45, 0x31, 0xc0, 0x49, 0x39, 0xc8, 0x74, 0x0d, 0x4e, 0x8b,
    0x0c, 0xc2, 0x4f, 0x89, 0x0c, 0xc2, 0x49, 0xff, 0xc0, 0xeb, 0xee, 0x49, 0xc7, 0x04, 0xca, 0x00,
    0x00, 0x00, 0x00, 0x48, 0x89, 0xe6, 0x48, 0x8d, 0x3d, 0x00, 0x00, 0x00, 0x00, 0x48, 0x83, 0xec,
    0x10, 0x0f, 0xae, 0x1c, 0x24, 0xc7, 0x44, 0x24, 0x04, 0xc0, 0x9f, 0x00, 0x00, 0x0f, 0xae, 0x54,
    0x24, 0x04, 0xff, 0x15, 0x00, 0x00, 0x00, 0x00, 0x0f, 0xae, 0x14, 0x24, 0x48, 0x83, 0xc4, 0x10,
    0x0f, 0x0b,
};
constexpr std::size_t EntryStubEntryDisplacement = 0x69;
constexpr std::size_t EntryStubStartDisplacement = 0x84;

struct MacOsTracePrologue {
    std::vector<std::uint8_t> Bytes;
    std::size_t EntryDisplacement;
};

MacOsTracePrologue BuildTracePrologue(const std::uint32_t prologueRva, const std::uint32_t tableRva, const std::uint32_t tableEndRva, const std::uint32_t functionSlotRva) {
    std::vector<std::uint8_t> code = {0x57, 0x56, 0x52, 0x51, 0x53, 0x41, 0x54, 0x48, 0x83, 0xec, 0x08};
    const auto rip = [&](const std::initializer_list<std::uint8_t> opcode, const std::uint32_t target) {
        code.insert(code.end(), opcode);
        const auto displacement = static_cast<std::int64_t>(target) - static_cast<std::int64_t>(prologueRva + code.size() + 4);
        if (displacement < std::numeric_limits<std::int32_t>::min() || displacement > std::numeric_limits<std::int32_t>::max())
            throw Domain::RelinkerException("Import trace stub exceeds rel32 range");
        Io::AppendU32(code, static_cast<std::uint32_t>(displacement));
    };
    rip({0x48, 0x8d, 0x1d}, tableRva);
    rip({0x4c, 0x8d, 0x25}, tableEndRva);
    const auto loop = code.size();
    code.insert(code.end(), {0x4c, 0x39, 0xe3, 0x73, 0x00});
    const auto exit = code.size();
    code.insert(code.end(), {0x48, 0x8b, 0x03, 0x48, 0x8b, 0x3c, 0x03, 0x48, 0x85, 0xff, 0x74, 0x00});
    const auto nullSlot = code.size() - 1;
    code.insert(code.end(), {0x48, 0x8b, 0x73, 0x08, 0x48, 0x01, 0xde, 0x48, 0x8b, 0x53, 0x10, 0x48, 0x01, 0xda});
    rip({0xff, 0x15}, functionSlotRva);
    code.insert(code.end(), {0x48, 0x8b, 0x0b, 0x48, 0x89, 0x04, 0x0b});
    code[nullSlot] = static_cast<std::uint8_t>(code.size() - (nullSlot + 1));
    code.insert(code.end(), {0x48, 0x83, 0xc3, 0x18, 0xeb});
    const auto back = static_cast<std::int64_t>(loop) - static_cast<std::int64_t>(code.size() + 1);
    if (back < -128 || back > 127)
        throw Domain::RelinkerException("Import trace loop exceeds rel8 range");
    code.push_back(static_cast<std::uint8_t>(static_cast<std::int8_t>(back)));
    if (code.size() - exit > 127)
        throw Domain::RelinkerException("Import trace loop exceeds rel8 range");
    code[exit - 1] = static_cast<std::uint8_t>(code.size() - exit);
    code.insert(code.end(), {0x48, 0x83, 0xc4, 0x08, 0x41, 0x5c, 0x5b, 0x59, 0x5a, 0x5e, 0x5f, 0xe9, 0x00, 0x00, 0x00, 0x00});
    const auto entry = code.size() - 4;
    return {std::move(code), entry};
}

struct Section {
    std::string Name;
    std::uint64_t Offset;
    std::uint64_t Size;
    std::uint32_t Flags;
    std::uint32_t AlignShift;
};

struct Segment {
    std::string Name;
    std::uint64_t Rva;
    std::uint64_t MemorySize;
    std::uint32_t Protection;
    std::vector<std::uint8_t> Data;
    std::vector<Section> Sections;
    std::uint64_t FileOffset = 0;
    bool PatchedAtStartup = false;
};

std::uint64_t AlignUp(const std::uint64_t value, const std::uint64_t alignment) {
    return (value + alignment - 1) & ~(alignment - 1);
}

struct ProtectedRange {
    std::uint32_t Rva;
    std::uint32_t Size;
};

std::vector<ProtectedRange> RelroRanges(const std::vector<Domain::ProgramHeader>& headers, const Windows::WindowsLoadImage& image) {
    std::vector<ProtectedRange> ranges;
    for (const auto& header : headers) {
        if (header.Type != PT_GNU_RELRO || header.MemorySize == 0 || !HasWritableLoadCoverage(headers, header)) continue;
        const auto start = header.MappedAddress & ~(PageSize - 1);
        const auto end = (header.MappedAddress + header.MemorySize) & ~(PageSize - 1);
        if (start >= end) continue;
        const auto rva = image.GetRva(header.MappedAddress);
        if ((rva & (PageSize - 1)) != (header.MappedAddress & (PageSize - 1)))
            throw Domain::RelinkerException("PT_SCE_RELRO is not page-congruent in the Mach-O image", header.MappedAddress);
        if (end - start > std::numeric_limits<std::uint32_t>::max())
            throw Domain::RelinkerException("PT_SCE_RELRO exceeds 4 GiB", header.MappedAddress);
        ranges.push_back({static_cast<std::uint32_t>(rva - (header.MappedAddress - start)), static_cast<std::uint32_t>(end - start)});
    }
    return ranges;
}

void AppendUleb(std::vector<std::uint8_t>& out, std::uint64_t value) {
    do {
        std::uint8_t byte = value & 0x7f;
        value >>= 7;
        if (value != 0) byte |= 0x80;
        out.push_back(byte);
    } while (value != 0);
}

std::size_t UlebSize(std::uint64_t value) {
    std::size_t size = 1;
    while (value >>= 7) ++size;
    return size;
}

void AppendSleb(std::vector<std::uint8_t>& out, std::int64_t value) {
    for (bool more = true; more;) {
        std::uint8_t byte = value & 0x7f;
        value >>= 7;
        more = !((value == 0 && (byte & 0x40) == 0) || (value == -1 && (byte & 0x40) != 0));
        if (more) byte |= 0x80;
        out.push_back(byte);
    }
}

void AppendCString(std::vector<std::uint8_t>& out, const std::string& text) {
    out.insert(out.end(), text.begin(), text.end());
    out.push_back(0);
}

void AppendName16(std::vector<std::uint8_t>& out, const std::string& name) {
    if (name.size() > 16) throw Domain::RelinkerException("Mach-O segment or section name is too long: " + name);
    out.insert(out.end(), name.begin(), name.end());
    out.insert(out.end(), 16 - name.size(), 0);
}

void PadTo(std::vector<std::uint8_t>& out, const std::size_t alignment) {
    while (out.size() % alignment != 0) out.push_back(0);
}

void FitDyldSegmentLimit(std::vector<Windows::PeSection>& sections, const std::size_t limit) {
    while (sections.size() > limit) {
        auto best = sections.end();
        std::uint64_t bestGap = 0;
        for (auto section = sections.begin(); std::next(section) != sections.end(); ++section) {
            const auto next = std::next(section);
            if (section->Name == ".amdstub" || next->Name == ".amdstub" || section->Characteristics != next->Characteristics ||
                section->Rva + section->MemorySize() != next->Rva)
                continue;
            const auto gap = next->Rva - section->Rva - section->Data.size();
            if (best == sections.end() || gap < bestGap) {
                best = section;
                bestGap = gap;
            }
        }
        if (best == sections.end()) return;
        const auto next = std::next(best);
        const auto memorySize = next->Rva + next->MemorySize() - best->Rva;
        if (!next->Data.empty()) {
            best->Data.resize(next->Rva - best->Rva);
            best->Data.insert(best->Data.end(), next->Data.begin(), next->Data.end());
        }
        best->VirtualSize = static_cast<std::uint32_t>(memorySize);
        sections.erase(next);
    }
}

std::pair<std::uint8_t, std::uint64_t> Locate(const std::vector<Segment>& segments, const std::uint64_t rva, const std::uint64_t size) {
    for (std::size_t index = 0; index < segments.size(); ++index) {
        const auto& segment = segments[index];
        if (segment.MemorySize == 0 || rva < segment.Rva || rva - segment.Rva >= segment.MemorySize || size > segment.MemorySize - (rva - segment.Rva)) continue;
        if (index > 15) throw Domain::RelinkerException("Too many Mach-O segments for dyld opcodes", rva);
        if ((segment.Protection & VmProtWrite) == 0) throw Domain::RelinkerException("Mach-O fixup target is not in a writable segment", rva);
        return {static_cast<std::uint8_t>(index), rva - segment.Rva};
    }
    throw Domain::RelinkerException("Mach-O fixup target is outside the image", rva);
}

Segment& SegmentAt(std::vector<Segment>& segments, const std::uint64_t rva, const std::uint64_t size) {
    for (auto& segment : segments) {
        if (rva < segment.Rva || rva - segment.Rva + size > segment.MemorySize) continue;
        if (rva - segment.Rva + size > segment.Data.size()) segment.Data.resize(rva - segment.Rva + size);
        return segment;
    }
    throw Domain::RelinkerException("Mach-O image patch is outside the image data", rva);
}

void AppendDylibCommand(std::vector<std::uint8_t>& out, const std::uint32_t cmd, const std::string& path) {
    const auto size = static_cast<std::uint32_t>(AlignUp(24 + path.size() + 1, 8));
    const auto start = out.size();
    Io::AppendU32(out, cmd);
    Io::AppendU32(out, size);
    Io::AppendU32(out, 24);
    Io::AppendU32(out, 2);
    Io::AppendU32(out, 0x10000);
    Io::AppendU32(out, 0x10000);
    AppendCString(out, path);
    out.resize(start + size, 0);
}

void AppendPathCommand(std::vector<std::uint8_t>& out, const std::uint32_t cmd, const std::string& path) {
    const auto size = static_cast<std::uint32_t>(AlignUp(12 + path.size() + 1, 8));
    const auto start = out.size();
    Io::AppendU32(out, cmd);
    Io::AppendU32(out, size);
    Io::AppendU32(out, 12);
    AppendCString(out, path);
    out.resize(start + size, 0);
}

constexpr std::uint8_t NoGsRegister = 0xff;
constexpr std::uint8_t StackRegister = 4;
constexpr std::int32_t GsStubStackShift = 0x88;

struct GsRewrite {
    std::vector<std::uint8_t> Replay;
    std::uint8_t Scratch;
    std::uint8_t Base;
    std::uint8_t Index;
    std::uint8_t Scale;
    std::int32_t Displacement;
};

struct GsTrap {
    std::uint32_t Rva;
    std::size_t Length;
    std::optional<Domain::FileByteOffset> Entry;
    std::optional<GsRewrite> Rewrite;
};

std::optional<GsRewrite> PlanGsRewrite(const std::uint8_t* bytes, const Codegen::DecodedInstructionInfo& info) {
    if (info.Length < 5 || info.Length > 15 || info.HasRipRelativeDisp || info.AddressSize32) return std::nullopt;
    GsRewrite rewrite{{}, 0, NoGsRegister, NoGsRegister, 0, 0};
    std::uint8_t rex = 0;
    bool vectorPrefix = false;
    for (std::size_t index = 0; index < info.OpcodeOffset; ++index) {
        const auto prefix = bytes[index];
        if (prefix == 0x65) continue;
        if (prefix == 0x66 || prefix == 0xf3) vectorPrefix = true;
        if (prefix >= 0x40 && prefix <= 0x4f && index + 1 == info.OpcodeOffset) rex = prefix;
        else if (prefix == 0x66 || prefix == 0xf0 || prefix == 0xf2 || prefix == 0xf3) rewrite.Replay.push_back(prefix);
        else return std::nullopt;
    }
    const auto opcode = info.Opcode;
    const auto group = info.ModRmRegField;
    const auto opcodeBytes = info.IsTwoByteOpcode ? std::size_t{2} : std::size_t{1};
    if (info.OpcodeOffset + opcodeBytes > info.Length || bytes[info.OpcodeOffset + opcodeBytes - 1] != opcode ||
        (info.IsTwoByteOpcode && bytes[info.OpcodeOffset] != 0x0f)) return std::nullopt;
    std::optional<std::uint8_t> registerOperand;
    if (!info.IsTwoByteOpcode && opcode >= 0xa0 && opcode <= 0xa3) {
        if (info.Length - info.OpcodeOffset != 9) return std::nullopt;
        std::uint64_t address = 0;
        for (unsigned byte = 0; byte < 8; ++byte) address |= static_cast<std::uint64_t>(bytes[info.OpcodeOffset + 1 + byte]) << (byte * 8);
        const auto signedAddress = std::bit_cast<std::int64_t>(address);
        if (signedAddress < std::numeric_limits<std::int32_t>::min() || signedAddress > std::numeric_limits<std::int32_t>::max()) return std::nullopt;
        rewrite.Displacement = static_cast<std::int32_t>(signedAddress);
        rewrite.Scratch = 3;
        if (rex != 0) rewrite.Replay.push_back(static_cast<std::uint8_t>(rex & 0xf8));
        rewrite.Replay.push_back(static_cast<std::uint8_t>(0x88 + ((opcode & 2) == 0 ? 2 : 0) + (opcode & 1)));
        rewrite.Replay.push_back(rewrite.Scratch);
        return rewrite;
    }
    if (!info.HasModRm || (info.ModRmByte >> 6) == 3 || info.ModRmOffset <= info.OpcodeOffset) return std::nullopt;
    const auto byteRegister = [&](const bool byteOperand) {
        return static_cast<std::uint8_t>(byteOperand && rex == 0 && group >= 4 ? group - 4 : group | ((rex & 4) << 1));
    };
    if (!info.IsTwoByteOpcode) {
        if (opcode <= 0x3b && (opcode & 7) <= 3) registerOperand = byteRegister((opcode & 1) == 0);
        else if (opcode >= 0x84 && opcode <= 0x8b) registerOperand = byteRegister((opcode & 1) == 0);
        else if (opcode == 0x80 || opcode == 0x81 || opcode == 0x83) {}
        else if ((opcode == 0xc0 || opcode == 0xc1 || (opcode >= 0xd0 && opcode <= 0xd3)) && group != 6) {}
        else if ((opcode == 0xc6 || opcode == 0xc7) && group == 0) {}
        else if ((opcode == 0xf6 || opcode == 0xf7) && group != 1) {}
        else if ((opcode == 0xfe || opcode == 0xff) && group <= 1) {}
        else return std::nullopt;
    } else {
        if ((opcode >= 0x40 && opcode <= 0x4f) || opcode == 0xaf || opcode == 0xb1 || opcode == 0xc1 ||
            opcode == 0xb6 || opcode == 0xb7 || opcode == 0xbe || opcode == 0xbf) registerOperand = byteRegister(false);
        else if (opcode == 0xb0 || opcode == 0xc0) registerOperand = byteRegister(true);
        else if ((opcode >= 0x90 && opcode <= 0x9f) || opcode == 0x10 || opcode == 0x11 || opcode == 0x28 || opcode == 0x29) {}
        else if (vectorPrefix && (opcode == 0x6e || opcode == 0x6f || opcode == 0x7e || opcode == 0x7f || opcode == 0xd6)) {}
        else return std::nullopt;
    }
    const auto mod = info.ModRmByte >> 6;
    const auto rm = info.ModRmByte & 7;
    auto position = info.ModRmOffset + 1;
    rewrite.Base = static_cast<std::uint8_t>(rm | ((rex & 1) << 3));
    bool displacement32 = mod == 2;
    if (rm == 4) {
        if (position >= info.Length) return std::nullopt;
        const auto sib = bytes[position++];
        rewrite.Base = static_cast<std::uint8_t>((sib & 7) | ((rex & 1) << 3));
        rewrite.Index = static_cast<std::uint8_t>(((sib >> 3) & 7) | ((rex & 2) << 2));
        if (rewrite.Index == StackRegister) rewrite.Index = NoGsRegister;
        rewrite.Scale = static_cast<std::uint8_t>(sib >> 6);
        if (mod == 0 && (sib & 7) == 5) {
            rewrite.Base = NoGsRegister;
            displacement32 = true;
        }
    } else if (mod == 0 && rm == 5) {
        return std::nullopt;
    }
    if (mod == 1) {
        if (position >= info.Length) return std::nullopt;
        rewrite.Displacement = std::bit_cast<std::int8_t>(bytes[position++]);
    }
    if (displacement32) {
        if (position + 4 > info.Length) return std::nullopt;
        std::uint32_t value = 0;
        for (unsigned byte = 0; byte < 4; ++byte) value |= static_cast<std::uint32_t>(bytes[position++]) << (byte * 8);
        rewrite.Displacement = std::bit_cast<std::int32_t>(value);
    }
    if (registerOperand && *registerOperand == StackRegister) return std::nullopt;
    bool chosen = false;
    for (const std::uint8_t candidate : {std::uint8_t{3}, std::uint8_t{6}, std::uint8_t{7}}) {
        if (candidate == rewrite.Base || candidate == rewrite.Index || (registerOperand && candidate == *registerOperand)) continue;
        rewrite.Scratch = candidate;
        chosen = true;
        break;
    }
    if (!chosen) return std::nullopt;
    if (rex != 0) rewrite.Replay.push_back(static_cast<std::uint8_t>(rex & 0xfc));
    rewrite.Replay.insert(rewrite.Replay.end(), bytes + info.OpcodeOffset, bytes + info.ModRmOffset);
    rewrite.Replay.push_back(static_cast<std::uint8_t>((info.ModRmByte & 0x38) | rewrite.Scratch));
    rewrite.Replay.insert(rewrite.Replay.end(), bytes + position, bytes + info.Length);
    return rewrite;
}

void EmitGsStub(Windows::WindowsStubEmitter& code, const GsRewrite& rewrite, const std::uint32_t keySlotRva, const std::uint32_t resumeRva) {
    const auto scratch = rewrite.Scratch;
    code.Emit({0x48, 0x8d, 0x64, 0x24, 0x80});
    code.Emit({static_cast<std::uint8_t>(0x50 | scratch)});
    code.Rip({0x48, 0x8b, static_cast<std::uint8_t>(0x05 | (scratch << 3))}, keySlotRva);
    code.Emit({0x48, 0x8b, static_cast<std::uint8_t>((scratch << 3) | scratch)});
    code.Emit({0x65, 0x48, 0x8b, static_cast<std::uint8_t>(0x04 | (scratch << 3)), static_cast<std::uint8_t>(0xc5 | (scratch << 3)), 0, 0, 0, 0});
    if (rewrite.Index != NoGsRegister) {
        code.Emit({static_cast<std::uint8_t>(0x48 | ((rewrite.Index >> 3) << 1)), 0x8d, static_cast<std::uint8_t>(0x84 | (scratch << 3)),
                   static_cast<std::uint8_t>((rewrite.Scale << 6) | ((rewrite.Index & 7) << 3) | scratch)});
        code.U32(static_cast<std::uint32_t>(rewrite.Displacement));
    } else if (rewrite.Displacement != 0) {
        code.Emit({0x48, 0x8d, static_cast<std::uint8_t>(0x80 | (scratch << 3) | scratch)});
        code.U32(static_cast<std::uint32_t>(rewrite.Displacement));
    }
    if (rewrite.Base != NoGsRegister) {
        code.Emit({static_cast<std::uint8_t>(0x48 | (rewrite.Base >> 3)), 0x8d, static_cast<std::uint8_t>(0x84 | (scratch << 3)),
                   static_cast<std::uint8_t>((scratch << 3) | (rewrite.Base & 7))});
        code.U32(static_cast<std::uint32_t>(rewrite.Base == StackRegister ? GsStubStackShift : 0));
    }
    for (const auto byte : rewrite.Replay) code.Emit({byte});
    code.Emit({static_cast<std::uint8_t>(0x58 | scratch)});
    code.Emit({0x48, 0x8d, 0xa4, 0x24, 0x80, 0, 0, 0});
    code.Rip({0xe9}, resumeRva);
}

struct TlsAccess {
    std::uint32_t Rva;
    std::size_t Length;
    bool StoreImmediate;
    std::uint32_t Immediate;
    std::uint8_t Register;
    std::uint32_t Displacement;
    std::uint8_t AluOpcode;
};

bool IsAluReadOpcode(std::uint8_t opcode) {
    return opcode == 0x03 || opcode == 0x0b || opcode == 0x13 || opcode == 0x1b || opcode == 0x23 || opcode == 0x2b || opcode == 0x33 || opcode == 0x3b;
}

struct TlsScan {
    const Domain::ProgramHeader* Tls = nullptr;
    std::vector<TlsAccess> Accesses;
    std::set<std::uint32_t> BranchTargets;
    std::vector<GsTrap> GsTraps;
};

TlsScan ScanTls(const std::vector<std::uint8_t>& source, const std::vector<Domain::ProgramHeader>& headers, const Windows::WindowsLoadImage& image, const std::function<void(std::string_view)>& message, const bool functionSymbolRoots, const std::optional<std::vector<Domain::VirtualAddress>>& tailEntries) {
    TlsScan scan;
    const Codegen::X64InstructionDecoder decoder;
    std::vector<Domain::VirtualAddress> entryRoots;
    const auto instructions = Relinker::CodeInstructionCollector().Collect(source, headers, {}, &entryRoots, message, functionSymbolRoots, tailEntries);
    for (const auto& header : headers) {
        if (header.Type == 7) {
            if (scan.Tls != nullptr) throw Domain::RelinkerException("Multiple ELF TLS segments");
            scan.Tls = &header;
        }
        if (header.Type != 1 || (header.Flags & 1) == 0) continue;
        std::uint64_t decodedEnd = 0;
        for (auto instruction = std::lower_bound(instructions.begin(), instructions.end(), header.MappedAddress); instruction != instructions.end() && *instruction - header.MappedAddress < header.FileSize; ++instruction) {
            const auto offset = *instruction - header.MappedAddress;
            const auto* bytes = source.data() + header.Offset + offset;
            const auto info = decoder.DecodeInstruction(bytes, header.FileSize - offset);
            const auto rva = image.GetRva(header.MappedAddress + offset, info.Length);
            const bool insidePrevious = *instruction < decodedEnd;
            decodedEnd = std::max(decodedEnd, *instruction + info.Length);
            if (info.HasBranchTarget && !info.HasRipRelativeDisp) {
                const auto target = static_cast<std::int64_t>(rva) + static_cast<std::int64_t>(info.Length) + info.BranchDisp;
                if (target >= 0 && target <= std::numeric_limits<std::uint32_t>::max()) scan.BranchTargets.insert(static_cast<std::uint32_t>(target));
            }
            if (info.SegmentPrefix == 0 || (insidePrevious && info.SegmentPrefix != 0x64)) continue;
            if (info.SegmentPrefix == 0x65) {
                if (info.HasMemoryOperand) {
                    const auto entry = std::upper_bound(entryRoots.begin(), entryRoots.end(), *instruction);
                    scan.GsTraps.push_back({rva, info.Length, entry != entryRoots.end() && *entry - *instruction < info.Length ? std::optional<Domain::FileByteOffset>(header.Offset + *entry - header.MappedAddress) : std::nullopt, PlanGsRewrite(bytes, info)});
                }
                continue;
            }
            const auto position = info.OpcodeOffset;
            bool hasOperandSizePrefix = false;
            bool supportedPrefixes = info.SegmentPrefix == 0x64;
            for (std::size_t prefix = 0; prefix < position; ++prefix) {
                const auto value = bytes[prefix];
                if (value == 0x66) hasOperandSizePrefix = true;
                else if (value != 0x64 && !(prefix + 1 == position && value >= 0x40 && value <= 0x4f)) supportedPrefixes = false;
            }
            const auto loadRegister = info.Length - position == 7 ? static_cast<std::uint8_t>(((bytes[position + 1] >> 3) & 7) | ((info.RexPrefix & 4) << 1)) : std::uint8_t{4};
            const bool loadValue = supportedPrefixes && (info.RexPrefix == 0x48 || info.RexPrefix == 0x4c) && loadRegister != 4 && bytes[position] == 0x8b && (bytes[position + 1] & 0xc7) == 0x04 && bytes[position + 2] == 0x25;
            const bool storeImmediate = supportedPrefixes && !hasOperandSizePrefix && (info.RexPrefix == 0 || info.RexPrefix == 0x40) && info.Length - position == 11 && bytes[position] == 0xc7 && bytes[position + 1] == 0x04 && bytes[position + 2] == 0x25 && Io::ReadU32(source, header.Offset + offset + position + 3) == 0x28;
            const bool aluRead = supportedPrefixes && (info.RexPrefix == 0x48 || info.RexPrefix == 0x4c) && loadRegister != 4 && IsAluReadOpcode(bytes[position]) && (bytes[position + 1] & 0xc7) == 0x04 && bytes[position + 2] == 0x25;
            if (!loadValue && !storeImmediate && !aluRead) {
                if (insidePrevious) continue;
                std::ostringstream message;
                message << "Unsupported macOS guest TLS instruction (bytes:" << std::hex << std::setfill('0');
                for (std::size_t index = 0; index < info.Length; ++index) message << ' ' << std::setw(2) << static_cast<unsigned int>(bytes[index]);
                message << ')';
                throw Domain::RelinkerException(message.str(), header.Offset + offset);
            }
            const auto entry = std::upper_bound(entryRoots.begin(), entryRoots.end(), *instruction);
            if (entry != entryRoots.end() && *entry - *instruction < info.Length)
                throw Domain::RelinkerException("TLS rewrite would overwrite an executable entry point", header.Offset + *entry - header.MappedAddress);
            scan.Accesses.push_back({rva, info.Length, storeImmediate, storeImmediate ? Io::ReadU32(source, header.Offset + offset + position + 7) : 0, storeImmediate ? std::uint8_t{0} : loadRegister, storeImmediate ? 0 : Io::ReadU32(source, header.Offset + offset + position + 3), aluRead ? bytes[position] : std::uint8_t{0}});
        }
    }
    return scan;
}

class TrieBuilder {
public:
    explicit TrieBuilder(const std::vector<MacOsExport>& exports) {
        for (const auto& entry : exports) Insert(entry);
    }

    std::vector<std::uint8_t> Build() {
        std::vector<Node*> order;
        Collect(&root, order);
        for (bool changed = true; changed;) {
            changed = false;
            std::uint64_t offset = 0;
            for (auto* node : order) {
                if (node->Offset != offset) {
                    node->Offset = offset;
                    changed = true;
                }
                offset += NodeSize(*node);
            }
        }
        std::vector<std::uint8_t> out;
        for (auto* node : order) {
            const auto terminal = TerminalBytes(*node);
            AppendUleb(out, terminal.size());
            out.insert(out.end(), terminal.begin(), terminal.end());
            if (node->Children.size() > 255) throw Domain::RelinkerException("Mach-O export trie node has too many children");
            out.push_back(static_cast<std::uint8_t>(node->Children.size()));
            for (const auto& [label, child] : node->Children) {
                AppendCString(out, label);
                AppendUleb(out, child->Offset);
            }
        }
        PadTo(out, 8);
        return out;
    }

private:
    struct Node {
        std::vector<std::pair<std::string, std::unique_ptr<Node>>> Children;
        std::optional<MacOsExport> Export;
        std::uint64_t Offset = 0;
    };

    Node root;

    void Insert(const MacOsExport& entry) {
        Node* node = &root;
        std::string_view rest = entry.Symbol;
        while (!rest.empty()) {
            bool descended = false;
            for (auto& [label, child] : node->Children) {
                std::size_t common = 0;
                while (common < label.size() && common < rest.size() && label[common] == rest[common]) ++common;
                if (common == 0) continue;
                if (common < label.size()) {
                    auto middle = std::make_unique<Node>();
                    middle->Children.emplace_back(label.substr(common), std::move(child));
                    label.resize(common);
                    child = std::move(middle);
                }
                node = child.get();
                rest.remove_prefix(common);
                descended = true;
                break;
            }
            if (!descended) {
                node->Children.emplace_back(std::string(rest), std::make_unique<Node>());
                node = node->Children.back().second.get();
                rest = {};
            }
        }
        if (node->Export) throw Domain::RelinkerException("Duplicate Mach-O export: " + entry.Symbol);
        node->Export = entry;
    }

    static void Collect(Node* node, std::vector<Node*>& order) {
        order.push_back(node);
        for (auto& [label, child] : node->Children) Collect(child.get(), order);
    }

    static std::vector<std::uint8_t> TerminalBytes(const Node& node) {
        std::vector<std::uint8_t> bytes;
        if (!node.Export) return bytes;
        AppendUleb(bytes, node.Export->Flags);
        AppendUleb(bytes, node.Export->Value);
        return bytes;
    }

    static std::uint64_t NodeSize(const Node& node) {
        const auto terminal = TerminalBytes(node).size();
        std::uint64_t size = UlebSize(terminal) + terminal + 1;
        for (const auto& [label, child] : node.Children) size += label.size() + 1 + UlebSize(child->Offset);
        return size;
    }
};

struct RvaRange {
    std::uint64_t Begin;
    std::uint64_t End;
};

std::vector<RvaRange> TrampolineRanges(const std::vector<Codegen::TrampolineSite>& sites, const Windows::WindowsLoadImage& image) {
    std::vector<RvaRange> ranges;
    ranges.reserve(sites.size());
    for (const auto& site : sites) {
        const std::uint64_t begin = image.GetRva(site.Address, site.Length);
        ranges.push_back({begin, begin + site.Length});
    }
    std::sort(ranges.begin(), ranges.end(), [](const auto& left, const auto& right) { return left.Begin < right.Begin; });
    std::vector<RvaRange> ascending;
    ascending.reserve(ranges.size());
    for (const auto& range : ranges)
        if (ascending.empty() || range.End > ascending.back().End) ascending.push_back(range);
    return ascending;
}

std::optional<std::uint64_t> FirstOverlap(const std::vector<RvaRange>& ranges, const std::uint64_t begin, const std::uint64_t length) {
    const auto range = std::upper_bound(ranges.begin(), ranges.end(), begin, [](const std::uint64_t value, const auto& candidate) { return value < candidate.End; });
    if (range == ranges.end() || range->Begin >= begin + length) return std::nullopt;
    return range->Begin;
}

}

std::uint64_t GuestTlsBlockSize(const Domain::ProgramHeader& tls) {
    const auto alignment = std::max<std::uint64_t>(tls.Alignment, 1);
    if (tls.FileSize > tls.MemorySize || !std::has_single_bit(alignment) || alignment > 8192 || tls.MemorySize > 0x7fff0000u)
        throw Domain::RelinkerException("Invalid or unsupported ELF TLS layout", tls.Offset);
    return AlignUp(tls.MemorySize, alignment);
}

std::vector<std::uint8_t> WriteMacOsImage(MacOsImageInput& input) {
    auto& image = *input.Image;
    const auto& headers = *input.Headers;
    const auto imageBase = image.GetImageBase();
    const auto tls = ScanTls(*input.Source, headers, image, input.Message, input.FunctionSymbolRoots, input.TailEntries);
    const bool hasTls = tls.Tls != nullptr && (tls.Tls->MemorySize != 0 || !tls.Accesses.empty());
    if (!hasTls && !tls.Accesses.empty()) throw Domain::RelinkerException("Guest TLS access without a non-empty PT_TLS");
    if (!hasTls && !input.TlsModuleSlots.empty()) throw Domain::RelinkerException("Guest TLS module relocation without a non-empty PT_TLS");

    std::vector<Segment> segments;
    if (input.Executable) segments.push_back({"__PAGEZERO", 0, 0, 0, {}, {}});
    segments.push_back({"__TEXT", 0, LoadRva, VmProtRead | VmProtExecute, {}, {}});
    const auto guestSegments = segments.size();
    auto sections = image.BuildSections();
    const auto trampolineRanges = input.Trampolines != nullptr ? TrampolineRanges(*input.Trampolines, image) : std::vector<RvaRange>{};
    for (const auto& trap : tls.GsTraps) {
        const auto target = tls.BranchTargets.upper_bound(trap.Rva);
        if (target != tls.BranchTargets.end() && *target < trap.Rva + trap.Length)
            throw Domain::RelinkerException("Branch enters a guest GS instruction", *target);
        if (trap.Entry)
            throw Domain::RelinkerException("GS trap would overwrite an executable entry point", *trap.Entry);
        if (const auto siteRva = FirstOverlap(trampolineRanges, trap.Rva, trap.Length))
            throw Domain::RelinkerException("AMD-only instruction is also a guest GS access", *siteRva);
        const auto section = std::find_if(sections.begin(), sections.end(), [&](const auto& candidate) {
            return trap.Rva >= candidate.Rva && trap.Rva - candidate.Rva < candidate.Data.size();
        });
        if (section == sections.end()) throw Domain::RelinkerException("Guest GS instruction is outside the image", trap.Rva);
        const auto offset = trap.Rva - section->Rva;
        if (trap.Length > section->Data.size() - offset) throw Domain::RelinkerException("Guest GS instruction crosses a section boundary", trap.Rva);
        if (trap.Rewrite) continue;
        std::fill_n(section->Data.begin() + offset, trap.Length, 0x90);
        std::copy(std::begin(kStubOpUd2), std::end(kStubOpUd2), section->Data.begin() + offset);
    }
    if (input.Trampolines != nullptr && !input.Trampolines->empty()) {
        for (const auto& access : tls.Accesses) {
            if (const auto siteRva = FirstOverlap(trampolineRanges, access.Rva, access.Length))
                throw Domain::RelinkerException("AMD-only instruction is also a guest TLS access", *siteRva);
        }
        auto stubRva = Windows::AlignRva(image.GetEndRva());
        Windows::WindowsTrampolineBuilder().Build(*input.Trampolines, image, sections, stubRva);
    }
    FitDyldSegmentLimit(sections, 16 - guestSegments - 2);
    std::uint64_t guestEnd = image.GetEndRva();
    for (auto& section : sections) {
        std::uint32_t protection = 0;
        if (section.Characteristics & Windows::SectionRead) protection |= VmProtRead;
        if (section.Characteristics & Windows::SectionWrite) protection |= VmProtWrite;
        if (section.Characteristics & Windows::SectionExecute) protection |= VmProtExecute;
        auto name = section.Name == ".amdstub" ? std::string("__AMDSTUB") : "__ELF" + std::to_string(segments.size() - guestSegments);
        guestEnd = std::max<std::uint64_t>(guestEnd, section.Rva + section.MemorySize());
        segments.push_back({std::move(name), section.Rva, section.MemorySize(), protection, std::move(section.Data), {}});
    }
    const auto relro = RelroRanges(headers, image);
    for (const auto& range : relro) {
        for (std::uint64_t page = range.Rva; page < static_cast<std::uint64_t>(range.Rva) + range.Size; page += PageSize) {
            const auto segment = std::find_if(segments.begin() + static_cast<std::ptrdiff_t>(guestSegments), segments.end(), [page](const Segment& candidate) {
                return page >= candidate.Rva && page - candidate.Rva < AlignUp(candidate.MemorySize, PageSize);
            });
            if (segment == segments.end() || (segment->Protection & VmProtWrite) == 0)
                throw Domain::RelinkerException("PT_SCE_RELRO page is not in a writable Mach-O segment", page);
        }
    }

    std::map<std::uint64_t, std::uint32_t> startupPages;
    const auto patchAtStartup = [&](const std::uint32_t rva) {
        for (auto index = guestSegments; index < segments.size(); ++index) {
            auto& segment = segments[index];
            if (rva < segment.Rva || rva - segment.Rva >= segment.MemorySize || segment.MemorySize - (rva - segment.Rva) < 8) continue;
            if ((segment.Protection & (VmProtWrite | VmProtExecute)) != (VmProtWrite | VmProtExecute)) return false;
            if (!segment.PatchedAtStartup) {
                segment.PatchedAtStartup = true;
                for (std::uint64_t page = segment.Rva & ~(PageSize - 1); page < segment.Rva + AlignUp(segment.MemorySize, PageSize); page += PageSize)
                    startupPages[page] = segment.Protection;
            }
            return true;
        }
        return false;
    };
    std::set<std::uint32_t> startupRebases;
    std::erase_if(input.Rebases, [&](const std::uint32_t rva) {
        if (!patchAtStartup(rva)) return false;
        startupRebases.insert(rva);
        return true;
    });
    if (hasTls)
        for (const auto slot : input.TlsModuleSlots)
            if (patchAtStartup(slot)) startupRebases.insert(slot);
    std::vector<MacOsBind> startupBinds;
    std::erase_if(input.Binds, [&](const MacOsBind& item) {
        if (!patchAtStartup(item.Rva)) return false;
        startupBinds.push_back(item);
        return true;
    });
    for (const auto& import : input.TlsImports) patchAtStartup(import.Rva);
    std::vector<ProtectedRange> startupRanges;
    for (const auto& [page, protection] : startupPages) {
        if (!startupRanges.empty() && startupRanges.back().Rva + startupRanges.back().Size == page && startupPages.at(startupRanges.back().Rva) == protection)
            startupRanges.back().Size += static_cast<std::uint32_t>(PageSize);
        else
            startupRanges.push_back({static_cast<std::uint32_t>(page), static_cast<std::uint32_t>(PageSize)});
    }

    const auto metaRva = static_cast<std::uint32_t>(AlignUp(guestEnd, PageSize));
    const auto metaSize = MetaHeaders + headers.size() * 56;
    std::vector<std::uint8_t> meta(metaSize, 0);
    Io::WriteU64(meta, 0, MetaVersion);
    const auto firstLoad = std::find_if(headers.begin(), headers.end(), [](const auto& header) { return header.Type == 1 && header.MemorySize != 0; });
    if (firstLoad == headers.end()) throw Domain::RelinkerException("No PT_LOAD segments found");
    Io::WriteU64(meta, MetaLoadBias, imageBase + image.GetRva(firstLoad->MappedAddress) - firstLoad->MappedAddress);
    input.Rebases.push_back(metaRva + MetaLoadBias);
    Io::WriteU64(meta, MetaHeaderCount, headers.size());
    for (std::size_t index = 0; index < headers.size(); ++index) {
        const auto& header = headers[index];
        const auto at = MetaHeaders + index * 56;
        Io::WriteU32(meta, at, header.Type);
        Io::WriteU32(meta, at + 4, header.Flags);
        Io::WriteU64(meta, at + 8, header.Offset);
        Io::WriteU64(meta, at + 16, header.MappedAddress);
        Io::WriteU64(meta, at + 24, header.PhysicalAddress);
        Io::WriteU64(meta, at + 32, header.FileSize);
        Io::WriteU64(meta, at + 40, header.MemorySize);
        Io::WriteU64(meta, at + 48, header.Alignment);
    }
    const auto descriptor = metaRva + static_cast<std::uint32_t>(MetaTlsDescriptor);
    const auto initPointer = AlignUp(metaSize, 8);
    const auto startSlot = initPointer + 8;
    const auto traceFunctionSlot = input.TraceImports ? startSlot + 8 : startSlot;
    const auto tlsExports = traceFunctionSlot + 8;
    std::map<std::string, std::uint64_t> tlsImportSlots;
    for (const auto& import : input.TlsImports) tlsImportSlots.emplace(import.Symbol, 0);
    auto metaEnd = tlsExports + input.TlsExports.size() * 16;
    for (auto& [symbol, slot] : tlsImportSlots) {
        slot = metaEnd;
        metaEnd += 8;
        input.Binds.push_back({symbol, metaRva + static_cast<std::uint32_t>(slot)});
    }
    const bool hasGsRewrites = std::any_of(tls.GsTraps.begin(), tls.GsTraps.end(), [](const GsTrap& trap) { return trap.Rewrite.has_value(); });
    std::uint64_t gsKeySlot = 0;
    if (hasGsRewrites) {
        gsKeySlot = metaEnd;
        metaEnd += 8;
        input.Binds.push_back({"_Aps5GuestGsKey_nid_no_patch", metaRva + static_cast<std::uint32_t>(gsKeySlot)});
    }
    std::uint64_t moduleArgsSlot = 0;
    std::uint64_t moduleResultSlot = 0;
    if (input.InitRva != 0) {
        moduleArgsSlot = metaEnd;
        moduleResultSlot = metaEnd + 8;
        metaEnd += 16;
        input.Binds.push_back({"___aps5_get_pending_module_args_nid_no_patch", metaRva + static_cast<std::uint32_t>(moduleArgsSlot)});
        input.Binds.push_back({"___aps5_set_module_init_result_nid_no_patch", metaRva + static_cast<std::uint32_t>(moduleResultSlot)});
    }
    std::uint64_t mprotectSlot = 0;
    if (!relro.empty() || !startupRanges.empty()) {
        mprotectSlot = metaEnd;
        metaEnd += 8;
        input.Binds.push_back({"_mprotect", metaRva + static_cast<std::uint32_t>(mprotectSlot)});
    }
    const auto startupBindSlots = metaEnd;
    for (const auto& item : startupBinds) {
        input.Binds.push_back({item.Symbol, metaRva + static_cast<std::uint32_t>(metaEnd), item.Addend, item.Weak});
        metaEnd += 8;
    }
    meta.resize(metaEnd, 0);
    for (std::size_t index = 0; index < input.TlsExports.size(); ++index) {
        const auto& variable = input.TlsExports[index];
        if (!hasTls) throw Domain::RelinkerException("Guest TLS export has no TLS block: " + variable.Symbol);
        const auto at = tlsExports + index * 16;
        Io::WriteU64(meta, at, imageBase + descriptor);
        Io::WriteU64(meta, at + 8, variable.Offset);
        input.Rebases.push_back(metaRva + static_cast<std::uint32_t>(at));
        input.Exports.push_back({variable.Symbol, metaRva + static_cast<std::uint32_t>(at), variable.Flags});
    }
    const auto codeRva = static_cast<std::uint32_t>(AlignUp(metaRva + metaEnd, PageSize));
    Windows::WindowsStubEmitter code(codeRva);
    const auto protect = [&](const ProtectedRange& range, const std::uint32_t protection) {
        code.Rip({0x48, 0x8d, 0x3d}, range.Rva);
        code.Emit({0xbe});
        code.U32(range.Size);
        code.Emit({0xba});
        code.U32(protection);
        code.Rip({0xff, 0x15}, metaRva + static_cast<std::uint32_t>(mprotectSlot));
        code.Emit({0x85, 0xc0, 0x74, 0x02, 0x0f, 0x0b});
    };
    const auto protectRelro = [&] {
        for (const auto& range : relro) protect(range, VmProtRead);
    };

    if (hasTls) {
        const auto& header = *tls.Tls;
        const auto blockSize = GuestTlsBlockSize(header);
        constexpr std::int64_t StackGuardDisplacement = 0x28;
        for (const auto& access : tls.Accesses) {
            if (access.StoreImmediate || access.Displacement == 0) continue;
            const auto displacement = static_cast<std::int64_t>(std::bit_cast<std::int32_t>(access.Displacement));
            if (displacement != StackGuardDisplacement && (displacement > 0 || displacement < -static_cast<std::int64_t>(blockSize)))
                throw Domain::RelinkerException("macOS guest TLS load displacement " + std::to_string(displacement) + " is not in the thread TLS block, 0 or the stack guard at 0x28");
        }
        Io::WriteU64(meta, MetaTlsDescriptor, 1);
        if (header.FileSize != 0) {
            Io::WriteU64(meta, MetaTlsDescriptor + 8, imageBase + image.GetRva(header.MappedAddress, header.FileSize));
            input.Rebases.push_back(descriptor + 8);
        }
        Io::WriteU64(meta, MetaTlsDescriptor + 0x10, header.FileSize);
        Io::WriteU64(meta, MetaTlsDescriptor + 0x18, blockSize);
        Io::WriteU64(meta, MetaTlsDescriptor + 0x20, std::max<std::uint64_t>(header.Alignment, 1));
        input.Binds.push_back({"_Aps5GuestTlsAllocate_nid_no_patch", metaRva + static_cast<std::uint32_t>(MetaAllocateSlot)});
        input.Binds.push_back({"_Aps5GuestTlsRegister_nid_no_patch", metaRva + static_cast<std::uint32_t>(MetaRegisterSlot)});
        for (const auto slot : input.TlsModuleSlots) {
            auto& segment = SegmentAt(segments, slot, 8);
            Io::WriteU64(segment.Data, slot - segment.Rva, imageBase + descriptor);
            if (!startupRebases.contains(slot)) input.Rebases.push_back(slot);
        }

        for (const auto& access : tls.Accesses) {
            const auto target = tls.BranchTargets.upper_bound(access.Rva);
            if (target != tls.BranchTargets.end() && *target < access.Rva + access.Length)
                throw Domain::RelinkerException("Branch enters a guest TLS instruction", *target);
            const auto stub = code.GetRva();
            const bool preserveAccumulator = access.StoreImmediate || access.Register != 0;
            code.Emit({0x48, 0x8d, 0x64, 0x24, 0x80});
            if (access.AluOpcode != 0) {
                code.Emit({0x50});
                code.Emit({0x9c});
            } else {
                code.Emit({0x9c});
                if (preserveAccumulator) code.Emit({0x50});
            }
            code.Rip({0x48, 0x8b, 0x05}, metaRva + static_cast<std::uint32_t>(MetaTlsKey));
            code.Emit({0x65, 0x48, 0x8b, 0x04, 0xc5, 0, 0, 0, 0});
            code.Emit({0x48, 0x85, 0xc0});
            const auto allocated = code.Branch({0x0f, 0x85});
            code.Rip({0x48, 0x8d, 0x05}, descriptor);
            code.Rip({0xff, 0x15}, metaRva + static_cast<std::uint32_t>(MetaAllocateSlot));
            code.PatchBranch(allocated, code.GetRva());
            if (access.StoreImmediate) {
                code.Emit({0xc7, 0x40, 0x28});
                code.U32(access.Immediate);
            } else if (access.Displacement != 0) {
                code.Emit({0x48, 0x8b, 0x80});
                code.U32(access.Displacement);
            }
            if (access.AluOpcode != 0 && access.Register == 0) {
                code.Emit({0x9d});
                code.Emit({0x48, 0x87, 0x04, 0x24});
                code.Emit({0x48, access.AluOpcode, 0x04, 0x24});
                code.Emit({0x48, 0x8d, 0x64, 0x24, 0x08});
            } else if (access.AluOpcode != 0) {
                code.Emit({0x9d});
                code.Emit({static_cast<std::uint8_t>(0x48 | ((access.Register >> 3) << 2)), access.AluOpcode, static_cast<std::uint8_t>(0xc0 | ((access.Register & 7) << 3))});
                code.Emit({0x58});
            } else {
                if (!access.StoreImmediate && access.Register != 0)
                    code.Emit({static_cast<std::uint8_t>(0x48 | (access.Register >> 3)), 0x89, static_cast<std::uint8_t>(0xc0 | (access.Register & 7))});
                if (preserveAccumulator) code.Emit({0x58});
                code.Emit({0x9d});
            }
            code.Emit({0x48, 0x8d, 0xa4, 0x24, 0x80, 0, 0, 0});
            code.Rip({0xe9}, static_cast<std::uint32_t>(access.Rva + access.Length));

            auto& site = SegmentAt(segments, access.Rva, access.Length);
            const auto at = access.Rva - site.Rva;
            const auto displacement = static_cast<std::int64_t>(stub) - static_cast<std::int64_t>(access.Rva + 5);
            std::fill_n(site.Data.begin() + static_cast<std::ptrdiff_t>(at), access.Length, 0x90);
            site.Data[at] = 0xe9;
            Io::WriteU32(site.Data, at + 1, static_cast<std::uint32_t>(static_cast<std::int32_t>(displacement)));
        }
    }

    for (const auto& trap : tls.GsTraps) {
        if (!trap.Rewrite) continue;
        const auto stub = code.GetRva();
        EmitGsStub(code, *trap.Rewrite, metaRva + static_cast<std::uint32_t>(gsKeySlot), static_cast<std::uint32_t>(trap.Rva + trap.Length));
        auto& site = SegmentAt(segments, trap.Rva, trap.Length);
        const auto at = trap.Rva - site.Rva;
        const auto displacement = static_cast<std::int64_t>(stub) - static_cast<std::int64_t>(trap.Rva + 5);
        std::fill_n(site.Data.begin() + static_cast<std::ptrdiff_t>(at), trap.Length, 0x90);
        site.Data[at] = 0xe9;
        Io::WriteU32(site.Data, at + 1, static_cast<std::uint32_t>(static_cast<std::int32_t>(displacement)));
    }

    const bool hasFini = input.FiniRva != 0 || !input.FiniArrayRvas.empty();
    std::uint32_t finiStub = 0;
    const auto callZeroArgs = [&] { code.Emit({0x31, 0xff, 0x31, 0xf6, 0x31, 0xd2}); };
    const auto callSlot = [&](const std::uint32_t slot) {
        code.Rip({0x48, 0x8b, 0x05}, slot);
        code.Emit({0x48, 0x85, 0xc0, 0x74, 0x08});
        callZeroArgs();
        code.Emit({0xff, 0xd0});
    };
    if (hasFini) {
        finiStub = code.GetRva();
        code.Emit({0x55, 0x48, 0x89, 0xe5});
        for (auto slot = input.FiniArrayRvas.rbegin(); slot != input.FiniArrayRvas.rend(); ++slot) callSlot(*slot);
        if (input.FiniRva != 0) {
            callZeroArgs();
            code.Rip({0xe8}, input.FiniRva);
        }
        code.Emit({0x5d, 0xc3});
        input.Binds.push_back({"___cxa_atexit", metaRva + static_cast<std::uint32_t>(MetaCxaAtexitSlot)});
    }

    const bool protectInInit = !input.Executable && !relro.empty();
    const bool hasInit = hasTls || !input.TlsImports.empty() || input.InitRva != 0 || !input.InitArrayRvas.empty() || hasFini || protectInInit || !startupRanges.empty();
    std::vector<Section> dataSections{{"__meta", 0, metaSize, 0, 3}};
    if (hasInit) {
        const auto initStub = code.GetRva();
        code.Emit({0x55, 0x48, 0x89, 0xe5});
        for (const auto& range : startupRanges) protect(range, VmProtRead | VmProtWrite);
        if (!startupRebases.empty()) {
            code.Rip({0x48, 0x8d, 0x05}, metaRva);
            code.Emit({0x48, 0xb9});
            code.U64(imageBase + metaRva);
            code.Emit({0x48, 0x29, 0xc8});
            for (const auto rva : startupRebases) code.Rip({0x48, 0x01, 0x05}, rva);
        }
        for (std::size_t index = 0; index < startupBinds.size(); ++index) {
            code.Rip({0x48, 0x8b, 0x05}, metaRva + static_cast<std::uint32_t>(startupBindSlots + index * 8));
            code.Rip({0x48, 0x89, 0x05}, startupBinds[index].Rva);
        }
        if (hasTls) {
            code.Rip({0x48, 0x8d, 0x3d}, descriptor);
            code.Rip({0xff, 0x15}, metaRva + static_cast<std::uint32_t>(MetaRegisterSlot));
        }
        for (const auto& import : input.TlsImports) {
            code.Rip({0x48, 0x8b, 0x05}, metaRva + static_cast<std::uint32_t>(tlsImportSlots.at(import.Symbol)));
            if (import.Module) code.Emit({0x48, 0x8b, 0x00});
            else code.Emit({0x48, 0x8b, 0x40, 0x08});
            if (import.Addend != 0) {
                code.Emit({0x48, 0xba});
                code.U64(static_cast<std::uint64_t>(import.Addend));
                code.Emit({0x48, 0x01, 0xd0});
            }
            code.Rip({0x48, 0x89, 0x05}, import.Rva);
        }
        for (const auto& range : startupRanges) protect(range, startupPages.at(range.Rva));
        if (protectInInit) protectRelro();
        if (input.InitRva != 0) {
            code.Rip({0xff, 0x15}, metaRva + static_cast<std::uint32_t>(moduleArgsSlot));
            code.Emit({0x48, 0x8b, 0x38, 0x48, 0x8b, 0x70, 0x08, 0x31, 0xd2});
            code.Rip({0xe8}, input.InitRva);
            code.Emit({0x89, 0xc7});
            code.Rip({0xff, 0x15}, metaRva + static_cast<std::uint32_t>(moduleResultSlot));
        }
        for (const auto slot : input.InitArrayRvas) callSlot(slot);
        if (hasFini) {
            code.Rip({0x48, 0x8d, 0x3d}, finiStub);
            code.Emit({0x31, 0xf6});
            code.Rip({0x48, 0x8d, 0x15}, 0);
            code.Rip({0xff, 0x15}, metaRva + static_cast<std::uint32_t>(MetaCxaAtexitSlot));
        }
        code.Emit({0x5d, 0xc3});
        Io::WriteU64(meta, initPointer, imageBase + initStub);
        input.Rebases.push_back(metaRva + static_cast<std::uint32_t>(initPointer));
        dataSections.push_back({"__mod_init_func", initPointer, 8, SectionModInitFuncPointers, 3});
    }
    if (input.Executable) {
        input.Binds.push_back({"_Aps5StartGuest_nid_no_patch", metaRva + static_cast<std::uint32_t>(startSlot)});
        if (input.TraceImports)
            input.Binds.push_back({"_TraceImport_nid_no_patch", metaRva + static_cast<std::uint32_t>(traceFunctionSlot)});
    }
    std::size_t traceEntryPatch = 0;
    std::uint32_t tracePrologueRva = 0;
    if (input.Executable && input.TraceImports) {
        const auto tableRva = code.GetRva();
        const auto tableEnd = tableRva + static_cast<std::uint32_t>(input.Traced.size() * 24);
        std::map<std::string, std::uint32_t> stringRva;
        std::vector<std::string> stringOrder;
        auto cursor = tableEnd;
        const auto intern = [&](const std::string& text) {
            const auto existing = stringRva.find(text);
            if (existing != stringRva.end()) return existing->second;
            stringRva.emplace(text, cursor);
            stringOrder.push_back(text);
            cursor += static_cast<std::uint32_t>(text.size() + 1);
            return stringRva.at(text);
        };
        std::vector<std::uint8_t> table;
        for (std::size_t index = 0; index < input.Traced.size(); ++index) {
            const auto entry = tableRva + static_cast<std::uint32_t>(index * 24);
            const auto relative = [entry](const std::uint32_t target) { return static_cast<std::uint64_t>(static_cast<std::int64_t>(target) - static_cast<std::int64_t>(entry)); };
            Io::AppendU64(table, relative(input.Traced[index].Rva));
            Io::AppendU64(table, relative(intern(input.Traced[index].Name)));
            Io::AppendU64(table, relative(intern(input.Traced[index].Library)));
        }
        for (const auto byte : table) code.Emit({byte});
        for (const auto& text : stringOrder) {
            if (code.GetRva() != stringRva.at(text)) throw Domain::RelinkerException("Import trace string was placed at the wrong address");
            for (const auto character : text) code.Emit({static_cast<std::uint8_t>(character)});
            code.Emit({0});
        }
        if (code.GetRva() != cursor) throw Domain::RelinkerException("Import trace table size changed while it was written");
        tracePrologueRva = cursor;
        const auto prologue = BuildTracePrologue(cursor, tableRva, tableEnd, metaRva + static_cast<std::uint32_t>(traceFunctionSlot));
        traceEntryPatch = static_cast<std::size_t>(code.GetRva() - codeRva) + prologue.EntryDisplacement;
        for (const auto byte : prologue.Bytes) code.Emit({byte});
    }
    std::size_t relroEntryPatch = 0;
    std::uint32_t relroStubRva = 0;
    if (input.Executable && !relro.empty()) {
        relroStubRva = code.GetRva();
        code.Emit({0x57, 0x56, 0x52, 0x51, 0x48, 0x83, 0xec, 0x08});
        protectRelro();
        code.Emit({0x48, 0x83, 0xc4, 0x08, 0x59, 0x5a, 0x5e, 0x5f, 0xe9, 0x00, 0x00, 0x00, 0x00});
        relroEntryPatch = static_cast<std::size_t>(code.GetRva() - codeRva) - 4;
    }
    const auto metaBytes = meta.size();
    segments.push_back({"__APS5DATA", metaRva, metaBytes, VmProtRead | VmProtWrite, std::move(meta), std::move(dataSections)});
    auto stubs = code.TakeBytes();
    if (!stubs.empty()) segments.push_back({"__APS5TEXT", codeRva, stubs.size(), VmProtRead | VmProtExecute, std::move(stubs), {}});

    std::sort(segments.begin() + static_cast<std::ptrdiff_t>(guestSegments), segments.end(), [](const Segment& left, const Segment& right) { return left.Rva < right.Rva; });
    if (input.Executable) {
        const auto end = segments.back().Rva + AlignUp(segments.back().MemorySize, PageSize);
        if (imageBase + end < LowReserveEnd) segments.push_back({"__APS5LOW", end, LowReserveEnd - imageBase - end, 0, {}, {}});
    }
    for (std::size_t index = guestSegments; index < segments.size(); ++index) {
        auto& data = segments[index].Data;
        if (segments[index].Sections.empty()) {
            auto used = data.size();
            while (used != 0 && data[used - 1] == 0) --used;
            data.resize(used);
        }
        const auto entryPatchEnd = std::max(traceEntryPatch, relroEntryPatch) + 4;
        if (segments[index].Name == "__APS5TEXT" && (traceEntryPatch != 0 || relroEntryPatch != 0) && data.size() < entryPatchEnd)
            data.resize(entryPatchEnd, 0);
        data.resize(AlignUp(data.size(), PageSize), 0);
    }

    std::vector<std::uint8_t> rebase;
    rebase.push_back(RebaseOpcodeSetTypeImm | RebaseTypePointer);
    auto rebaseTargets = input.Rebases;
    std::sort(rebaseTargets.begin(), rebaseTargets.end());
    for (const auto rva : rebaseTargets) {
        const auto [segment, offset] = Locate(segments, rva, 8);
        rebase.push_back(RebaseOpcodeSetSegmentAndOffsetUleb | segment);
        AppendUleb(rebase, offset);
        rebase.push_back(RebaseOpcodeDoRebaseImmTimes | 1);
    }
    rebase.push_back(RebaseOpcodeDone);
    PadTo(rebase, 8);

    std::vector<std::uint8_t> bind;
    bind.push_back(BindOpcodeSetDylibSpecialImm | BindSpecialDylibFlatLookup);
    bind.push_back(BindOpcodeSetTypeImm | BindTypePointer);
    for (const auto& item : input.Binds) {
        const auto [segment, offset] = Locate(segments, item.Rva, 8);
        bind.push_back(item.Weak ? BindOpcodeSetSymbolTrailingFlagsImm | BindSymbolFlagsWeakImport : BindOpcodeSetSymbolTrailingFlagsImm);
        AppendCString(bind, item.Symbol);
        bind.push_back(BindOpcodeSetAddendSleb);
        AppendSleb(bind, item.Addend);
        bind.push_back(BindOpcodeSetSegmentAndOffsetUleb | segment);
        AppendUleb(bind, offset);
        bind.push_back(BindOpcodeDoBind);
    }
    bind.push_back(BindOpcodeDone);
    PadTo(bind, 8);

    const auto exports = input.Exports.empty() ? std::vector<std::uint8_t>{} : TrieBuilder(input.Exports).Build();

    std::vector<std::uint8_t> commands;
    std::uint32_t commandCount = 0;
    std::vector<std::size_t> segmentCommandOffsets;
    for (const auto& segment : segments) {
        segmentCommandOffsets.push_back(commands.size());
        Io::AppendU32(commands, LcSegment64);
        Io::AppendU32(commands, static_cast<std::uint32_t>(72 + 80 * segment.Sections.size()));
        AppendName16(commands, segment.Name);
        for (int field = 0; field < 4; ++field) Io::AppendU64(commands, 0);
        const bool guestLoad = segment.Name.starts_with("__ELF") && segment.Protection != 0;
        Io::AppendU32(commands, guestLoad ? VmProtRead | VmProtWrite | VmProtExecute : segment.Protection);
        Io::AppendU32(commands, segment.PatchedAtStartup ? segment.Protection & ~VmProtWrite : segment.Protection);
        Io::AppendU32(commands, static_cast<std::uint32_t>(segment.Sections.size()));
        Io::AppendU32(commands, 0);
        for (const auto& section : segment.Sections) {
            AppendName16(commands, section.Name);
            AppendName16(commands, segment.Name);
            Io::AppendU64(commands, 0);
            Io::AppendU64(commands, section.Size);
            Io::AppendU32(commands, 0);
            Io::AppendU32(commands, section.AlignShift);
            Io::AppendU32(commands, 0);
            Io::AppendU32(commands, 0);
            Io::AppendU32(commands, section.Flags);
            for (int field = 0; field < 3; ++field) Io::AppendU32(commands, 0);
        }
        ++commandCount;
    }
    const auto linkeditCommand = commands.size();
    Io::AppendU32(commands, LcSegment64);
    Io::AppendU32(commands, 72);
    AppendName16(commands, "__LINKEDIT");
    for (int field = 0; field < 4; ++field) Io::AppendU64(commands, 0);
    Io::AppendU32(commands, VmProtRead);
    Io::AppendU32(commands, VmProtRead);
    Io::AppendU32(commands, 0);
    Io::AppendU32(commands, 0);
    ++commandCount;

    if (!input.Executable) {
        AppendDylibCommand(commands, LcIdDylib, input.InstallName);
        ++commandCount;
    }

    const auto dyldInfoCommand = commands.size();
    Io::AppendU32(commands, LcDyldInfoOnly);
    Io::AppendU32(commands, 48);
    for (int field = 0; field < 10; ++field) Io::AppendU32(commands, 0);
    ++commandCount;

    const auto symtabCommand = commands.size();
    Io::AppendU32(commands, LcSymtab);
    Io::AppendU32(commands, 24);
    for (int field = 0; field < 4; ++field) Io::AppendU32(commands, 0);
    ++commandCount;

    Io::AppendU32(commands, LcDysymtab);
    Io::AppendU32(commands, 80);
    for (int field = 0; field < 18; ++field) Io::AppendU32(commands, 0);
    ++commandCount;

    if (input.Executable) {
        AppendPathCommand(commands, LcLoadDylinker, "/usr/lib/dyld");
        ++commandCount;
    }

    const auto uuidCommand = commands.size();
    Io::AppendU32(commands, LcUuid);
    Io::AppendU32(commands, 24);
    for (int field = 0; field < 4; ++field) Io::AppendU32(commands, 0);
    ++commandCount;

    Io::AppendU32(commands, LcBuildVersion);
    Io::AppendU32(commands, 24);
    Io::AppendU32(commands, 1);
    Io::AppendU32(commands, 0x000b0000);
    Io::AppendU32(commands, 0x000b0000);
    Io::AppendU32(commands, 0);
    ++commandCount;

    std::size_t mainCommand = 0;
    if (input.Executable) {
        mainCommand = commands.size();
        Io::AppendU32(commands, LcMain);
        Io::AppendU32(commands, 24);
        Io::AppendU64(commands, 0);
        Io::AppendU64(commands, 0);
        ++commandCount;
    }

    AppendDylibCommand(commands, LcLoadDylib, "/usr/lib/libSystem.B.dylib");
    ++commandCount;
    for (const auto& library : input.Dylibs) {
        AppendDylibCommand(commands, LcLoadDylib, library);
        ++commandCount;
    }
    for (const auto& path : input.RunPaths) {
        AppendPathCommand(commands, LcRpath, path);
        ++commandCount;
    }
    const auto codeSignatureCommand = commands.size();
    Io::AppendU32(commands, LcCodeSignature);
    Io::AppendU32(commands, 16);
    Io::AppendU32(commands, 0);
    Io::AppendU32(commands, 0);
    ++commandCount;

    std::vector<std::uint8_t> file;
    constexpr std::size_t HeaderSize = 32;
    constexpr std::size_t LoadCommandReserve = 0x400;
    const auto stubOffset = AlignUp(HeaderSize + commands.size() + LoadCommandReserve, 16);
    const auto traceJump = input.Executable && input.TraceImports;
    const auto preEntry = traceJump || relroStubRva != 0;
    const auto entryOffset = stubOffset + (preEntry ? 5 : 0);
    if (entryOffset + (input.Executable ? sizeof(EntryStub) : 0) > LoadRva)
        throw Domain::RelinkerException("Mach-O load commands do not fit before the guest image");
    file.resize(LoadRva, 0);
    if (input.Executable) {
        if (preEntry) {
            const auto text = std::find_if(segments.begin(), segments.end(), [](const Segment& segment) { return segment.Name == "__APS5TEXT"; });
            const auto patchJump = [&](const std::size_t patch, const std::uint64_t targetRva) {
                if (text == segments.end() || patch + 4 > text->Data.size())
                    throw Domain::RelinkerException("macOS pre-entry stub is missing from the Mach-O image");
                const auto displacement = static_cast<std::int64_t>(targetRva) - static_cast<std::int64_t>(codeRva + patch + 4);
                if (displacement < std::numeric_limits<std::int32_t>::min() || displacement > std::numeric_limits<std::int32_t>::max())
                    throw Domain::RelinkerException("macOS entry stub target is out of rel32 range");
                Io::WriteU32(text->Data, patch, static_cast<std::uint32_t>(static_cast<std::int32_t>(displacement)));
            };
            if (traceJump) patchJump(traceEntryPatch, relroStubRva != 0 ? relroStubRva : entryOffset);
            if (relroStubRva != 0) patchJump(relroEntryPatch, entryOffset);
            const auto jump = static_cast<std::int64_t>(traceJump ? tracePrologueRva : relroStubRva) - static_cast<std::int64_t>(stubOffset + 5);
            if (jump < std::numeric_limits<std::int32_t>::min() || jump > std::numeric_limits<std::int32_t>::max())
                throw Domain::RelinkerException("macOS pre-entry stub is out of rel32 range");
            file[stubOffset] = 0xe9;
            Io::WriteU32(file, stubOffset + 1, static_cast<std::uint32_t>(static_cast<std::int32_t>(jump)));
        }
        std::copy(std::begin(EntryStub), std::end(EntryStub), file.begin() + static_cast<std::ptrdiff_t>(entryOffset));
        const auto writeDisplacement = [&](const std::size_t field, const std::uint64_t targetRva) {
            const auto displacement = static_cast<std::int64_t>(targetRva) - static_cast<std::int64_t>(entryOffset + field + 4);
            if (displacement < std::numeric_limits<std::int32_t>::min() || displacement > std::numeric_limits<std::int32_t>::max())
                throw Domain::RelinkerException("macOS entry stub target is out of rel32 range");
            Io::WriteU32(file, entryOffset + field, static_cast<std::uint32_t>(static_cast<std::int32_t>(displacement)));
        };
        writeDisplacement(EntryStubEntryDisplacement, input.EntryRva);
        writeDisplacement(EntryStubStartDisplacement, metaRva + startSlot);
    }

    for (std::size_t index = guestSegments; index < segments.size(); ++index) {
        auto& segment = segments[index];
        segment.FileOffset = segment.Data.empty() ? 0 : file.size();
        file.insert(file.end(), segment.Data.begin(), segment.Data.end());
    }

    const auto linkeditOffset = file.size();
    const auto exportOffset = file.size();
    file.insert(file.end(), exports.begin(), exports.end());
    const auto rebaseOffset = file.size();
    file.insert(file.end(), rebase.begin(), rebase.end());
    const auto bindOffset = file.size();
    file.insert(file.end(), bind.begin(), bind.end());
    const auto stringOffset = file.size();
    file.insert(file.end(), 8, 0);
    PadTo(file, 16);
    const auto codeSignatureOffset = file.size();
    const auto codeSignatureSize = CodeSignatureSize(codeSignatureOffset, input.Identifier);
    const auto linkeditSize = codeSignatureOffset + codeSignatureSize - linkeditOffset;
    if (input.Executable && segments.back().Name == "__APS5LOW") {
        auto& low = segments.back();
        const auto linkeditPages = AlignUp(linkeditSize, PageSize);
        if (LowReserveEnd - imageBase > low.Rva + linkeditPages) low.MemorySize = LowReserveEnd - imageBase - linkeditPages - low.Rva;
    }
    const auto imageEnd = segments.back().Rva + AlignUp(segments.back().MemorySize, PageSize);
    if (codeSignatureOffset + codeSignatureSize > std::numeric_limits<std::uint32_t>::max())
        throw Domain::RelinkerException("Mach-O output exceeds 4 GiB");
    if (imageBase + imageEnd + AlignUp(linkeditSize, PageSize) > UserAddressEnd)
        throw Domain::RelinkerException("Mach-O image ends outside the macOS user address space");
    if (imageEnd + (exportOffset - linkeditOffset) + exports.size() > std::numeric_limits<std::uint32_t>::max())
        throw Domain::RelinkerException("Mach-O export trie ends more than 4 GiB past __TEXT, beyond dyld's 32-bit runtime offset");

    const auto writeSegment = [&](const std::size_t at, const std::uint64_t vmaddr, const std::uint64_t vmsize, const std::uint64_t fileoff, const std::uint64_t filesize) {
        Io::WriteU64(commands, at + 24, vmaddr);
        Io::WriteU64(commands, at + 32, vmsize);
        Io::WriteU64(commands, at + 40, fileoff);
        Io::WriteU64(commands, at + 48, filesize);
    };
    std::size_t index = 0;
    if (input.Executable) writeSegment(segmentCommandOffsets[index++], 0, imageBase, 0, 0);
    writeSegment(segmentCommandOffsets[index++], imageBase, LoadRva, 0, LoadRva);
    for (; index < segments.size(); ++index) {
        const auto& segment = segments[index];
        writeSegment(segmentCommandOffsets[index], imageBase + segment.Rva, AlignUp(segment.MemorySize, PageSize), segment.FileOffset, segment.Data.size());
        for (std::size_t sectionIndex = 0; sectionIndex < segment.Sections.size(); ++sectionIndex) {
            const auto& section = segment.Sections[sectionIndex];
            const auto at = segmentCommandOffsets[index] + 72 + sectionIndex * 80;
            Io::WriteU64(commands, at + 32, imageBase + segment.Rva + section.Offset);
            Io::WriteU32(commands, at + 48, static_cast<std::uint32_t>(segment.FileOffset + section.Offset));
        }
    }
    writeSegment(linkeditCommand, imageBase + imageEnd, AlignUp(linkeditSize, PageSize), linkeditOffset, linkeditSize);
    Io::WriteU32(commands, dyldInfoCommand + 8, static_cast<std::uint32_t>(rebaseOffset));
    Io::WriteU32(commands, dyldInfoCommand + 12, static_cast<std::uint32_t>(rebase.size()));
    Io::WriteU32(commands, dyldInfoCommand + 16, static_cast<std::uint32_t>(bindOffset));
    Io::WriteU32(commands, dyldInfoCommand + 20, static_cast<std::uint32_t>(bind.size()));
    Io::WriteU32(commands, dyldInfoCommand + 40, static_cast<std::uint32_t>(exportOffset));
    Io::WriteU32(commands, dyldInfoCommand + 44, static_cast<std::uint32_t>(exports.size()));
    Io::WriteU32(commands, symtabCommand + 8, static_cast<std::uint32_t>(stringOffset));
    Io::WriteU32(commands, symtabCommand + 16, static_cast<std::uint32_t>(stringOffset));
    Io::WriteU32(commands, symtabCommand + 20, 8);
    if (input.Executable) Io::WriteU64(commands, mainCommand + 8, stubOffset);
    Io::WriteU32(commands, codeSignatureCommand + 8, static_cast<std::uint32_t>(codeSignatureOffset));
    Io::WriteU32(commands, codeSignatureCommand + 12, static_cast<std::uint32_t>(codeSignatureSize));

    std::uint64_t hash = 0xcbf29ce484222325ull;
    for (const auto byte : file) hash = (hash ^ byte) * 0x100000001b3ull;
    Io::WriteU64(commands, uuidCommand + 8, hash);
    Io::WriteU64(commands, uuidCommand + 16, hash * 0x9e3779b97f4a7c15ull);
    commands[uuidCommand + 14] = static_cast<std::uint8_t>((commands[uuidCommand + 14] & 0x0f) | 0x40);

    Io::WriteU32(file, 0, MhMagic64);
    Io::WriteU32(file, 4, CpuTypeX8664);
    Io::WriteU32(file, 8, CpuSubtypeX8664All);
    Io::WriteU32(file, 12, input.Executable ? MhExecute : MhDylib);
    Io::WriteU32(file, 16, commandCount);
    Io::WriteU32(file, 20, static_cast<std::uint32_t>(commands.size()));
    const bool weakDefinitions = std::any_of(input.Exports.begin(), input.Exports.end(), [](const auto& entry) { return (entry.Flags & ExportWeakDefinition) != 0; });
    Io::WriteU32(file, 24, MhNoUndefs | MhDyldLink | MhTwoLevel | (weakDefinitions ? MhWeakDefines : 0));
    std::copy(commands.begin(), commands.end(), file.begin() + HeaderSize);
    AppendCodeSignature(file, input.Identifier, 0, LoadRva, input.Executable);
    if (file.size() != codeSignatureOffset + codeSignatureSize) throw Domain::RelinkerException("Mach-O code signature does not fill its __LINKEDIT space");
    return file;
}

}
