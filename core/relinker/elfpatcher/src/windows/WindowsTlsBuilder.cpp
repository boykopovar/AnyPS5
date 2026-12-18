#include <elfpatcher/windows/WindowsTlsBuilder.hpp>
#include <elfpatcher/general/ElfConstants.hpp>
#include <elfpatcher/windows/WindowsStubEmitter.hpp>
#include <elfpatcher/windows/WindowsTlsTemplateBuilder.hpp>
#include <codegen/x86/X64InstructionDecoder.hpp>
#include <relinker/analysis/CodeInstructionCollector.hpp>
#include <io/BufferUtils.hpp>
#include <algorithm>
#include <bit>
#include <iomanip>
#include <limits>
#include <optional>
#include <set>
#include <sstream>
#include <string>

namespace Elfpatcher::Windows {

namespace {

constexpr std::size_t kJumpSize = 5;

struct MovedInstruction {
    std::uint32_t Rva;
    std::vector<std::uint8_t> Bytes;
    std::optional<std::size_t> RipDisplacement;
    std::optional<std::uint32_t> BranchTarget;
    std::size_t BranchDisplacementOffset = 0;
};

struct TlsAccess {
    std::uint32_t Rva;
    Domain::FileByteOffset FileOffset;
    std::size_t Length;
    bool StoreImmediate;
    std::uint32_t Immediate;
    std::uint8_t Register;
    std::uint32_t Displacement;
    std::uint8_t AluOpcode;
    std::vector<std::uint8_t> Address = {};
    bool Wide = true;
    std::vector<MovedInstruction> Moved = {};
};

struct GsTrap {
    std::uint32_t Rva;
    std::size_t Length;
    std::optional<Domain::FileByteOffset> Entry;
};

bool isAluReadOpcode(std::uint8_t opcode) {
    return opcode == 0x03 || opcode == 0x0b || opcode == 0x13 || opcode == 0x1b || opcode == 0x23 || opcode == 0x2b || opcode == 0x33 || opcode == 0x3b;
}

std::optional<std::vector<std::uint8_t>> registerAddress(const std::uint8_t* bytes, const std::size_t position, const std::size_t length, const std::uint8_t rex) {
    if (length - position < 2)
        return std::nullopt;
    const auto modrm = bytes[position + 1];
    const auto mod = modrm >> 6;
    if (mod == 3 || (mod == 0 && (modrm & 7) == 5))
        return std::nullopt;
    std::size_t size = 2;
    if ((modrm & 7) == 4) {
        if (length - position < 3)
            return std::nullopt;
        const auto sib = bytes[position + 2];
        const bool noBase = mod == 0 && (sib & 7) == 5;
        const bool noIndex = ((sib >> 3) & 7) == 4 && (rex & 2) == 0;
        if ((noBase && noIndex) || ((sib & 7) == 4 && (rex & 1) == 0))
            return std::nullopt;
        size += noBase ? 5 : 1;
    }
    size += mod == 1 ? 1 : mod == 2 ? 4 : 0;
    if (length - position != size)
        return std::nullopt;
    std::vector<std::uint8_t> address{static_cast<std::uint8_t>(0x48 | (rex & 3)), 0x8d, static_cast<std::uint8_t>(modrm & 0xc7)};
    address.insert(address.end(), bytes + position + 2, bytes + length);
    return address;
}

void patchAccess(std::vector<PeSection>& sections, const TlsAccess& access, const std::uint32_t target) {
    for (auto& section : sections) {
        if (access.Rva < section.Rva || access.Rva - section.Rva >= section.Data.size())
            continue;
        const auto offset = access.Rva - section.Rva;
        if (access.Length < kJumpSize)
            throw Domain::RelinkerException("TLS instruction is shorter than a jump", access.Rva);
        if (access.Length > section.Data.size() - offset)
            throw Domain::RelinkerException("TLS instruction crosses a PE section boundary", access.Rva);
        WindowsStubEmitter jump(access.Rva);
        jump.Rip({0xe9}, target);
        const auto bytes = jump.TakeBytes();
        std::fill_n(section.Data.begin() + offset, access.Length, 0x90);
        std::copy(bytes.begin(), bytes.end(), section.Data.begin() + offset);
        return;
    }
    throw Domain::RelinkerException("TLS instruction is outside the PE image", access.Rva);
}

void trapInstruction(std::vector<PeSection>& sections, const std::uint32_t rva, const std::size_t length) {
    for (auto& section : sections) {
        if (rva < section.Rva || rva - section.Rva >= section.Data.size())
            continue;
        const auto offset = rva - section.Rva;
        if (length > section.Data.size() - offset)
            throw Domain::RelinkerException("Guest GS instruction crosses a PE section boundary", rva);
        std::fill_n(section.Data.begin() + offset, length, 0x90);
        std::copy(std::begin(kStubOpUd2), std::end(kStubOpUd2), section.Data.begin() + offset);
        return;
    }
    throw Domain::RelinkerException("Guest GS instruction is outside the PE image", rva);
}

}

PeDirectory WindowsTlsBuilder::Build(const std::vector<std::uint8_t>& source, const std::vector<Domain::ProgramHeader>& headers, const WindowsLoadImage& image, std::vector<PeSection>& sections, std::vector<std::uint32_t>& relocations, std::uint32_t& nextRva, WindowsTlsLayout* tlsLayout, const std::function<void(std::uint64_t, std::uint64_t)>& progress, const std::function<void(std::string_view)>& message, const bool functionSymbolRoots) const {
    const auto report = [&](std::uint64_t completed) { if (progress) progress(completed, 10000); };
    const Domain::ProgramHeader* tls = nullptr;
    const Codegen::X64InstructionDecoder decoder;

    std::vector<TlsAccess> accesses;
    std::vector<GsTrap> gsTraps;
    std::vector<Domain::VirtualAddress> entryRoots;

    bool hasExecSpan = false;
    std::uint32_t minExecRva = std::numeric_limits<std::uint32_t>::max();
    std::uint32_t maxExecRva = 0;
    for (const auto& header : headers) {
        if (header.Type == 1 && (header.Flags & 1) != 0 && header.FileSize > 0) {
            try {
                const auto startRva = image.GetRva(header.MappedAddress, 1);
                const auto endRva = image.GetRva(header.MappedAddress + header.FileSize - 1, 1);
                minExecRva = std::min(minExecRva, startRva);
                maxExecRva = std::max(maxExecRva, endRva + 1);
                hasExecSpan = true;
            } catch (const Domain::RelinkerException&) {
            }
        }
    }

    constexpr std::uint64_t kMaxBranchBitsetSpan = 128ull * 1024 * 1024;
    const std::uint64_t execSpan = hasExecSpan && maxExecRva >= minExecRva ? static_cast<std::uint64_t>(maxExecRva - minExecRva) + 32 : 0;
    const bool useBranchBitset = hasExecSpan && execSpan > 0 && execSpan <= kMaxBranchBitsetSpan;
    std::vector<std::uint64_t> branchTargetBits(useBranchBitset ? static_cast<std::size_t>((execSpan + 63) / 64) : 0, 0);
    std::vector<std::uint32_t> overflowBranchTargets;
    bool overflowSorted = false;

    const auto recordBranchTarget = [&](const std::uint32_t target) {
        if (useBranchBitset && target >= minExecRva && static_cast<std::uint64_t>(target - minExecRva) < execSpan) {
            const auto bitIndex = static_cast<std::size_t>(target - minExecRva);
            branchTargetBits[bitIndex >> 6] |= std::uint64_t{1} << (bitIndex & 63);
            return;
        }
        overflowBranchTargets.push_back(target);
    };

    const auto findInteriorBranchTarget = [&](const std::uint32_t rva, const std::size_t length) -> std::optional<std::uint32_t> {
        if (length <= 1)
            return std::nullopt;
        const auto begin = static_cast<std::uint64_t>(rva) + 1;
        const auto end = static_cast<std::uint64_t>(rva) + length;
        std::optional<std::uint32_t> found;
        if (useBranchBitset) {
            const auto bitmapBegin = std::max<std::uint64_t>(begin, minExecRva);
            const auto bitmapEnd = std::min(end, minExecRva + execSpan);
            for (auto address = bitmapBegin; address < bitmapEnd; ++address) {
                const auto bit = static_cast<std::size_t>(address - minExecRva);
                if ((branchTargetBits[bit >> 6] & (std::uint64_t{1} << (bit & 63))) != 0) {
                    found = static_cast<std::uint32_t>(address);
                    break;
                }
            }
        }
        if (overflowBranchTargets.empty() || (useBranchBitset && begin >= minExecRva && end <= minExecRva + execSpan))
            return found;
        if (!overflowSorted) {
            std::sort(overflowBranchTargets.begin(), overflowBranchTargets.end());
            overflowBranchTargets.erase(std::unique(overflowBranchTargets.begin(), overflowBranchTargets.end()), overflowBranchTargets.end());
            overflowSorted = true;
        }
        const auto target = std::upper_bound(overflowBranchTargets.begin(), overflowBranchTargets.end(), rva);
        if (target != overflowBranchTargets.end() && *target < end && (!found || *target < *found))
            return *target;
        return found;
    };

    const auto needsFullDecode = [](const std::uint8_t* ptr, const std::size_t remaining) {
        std::size_t pos = 0;
        while (pos < remaining && pos < 15) {
            const std::uint8_t b = ptr[pos];
            if (b == 0x26 || b == 0x2e || b == 0x36 || b == 0x3e || b == 0x64 || b == 0x65)
                return true;
            if (b == 0x66 || b == 0x67 || b == 0xf0 || b == 0xf2 || b == 0xf3 || (b >= 0x40 && b <= 0x4f)) {
                ++pos;
                continue;
            }
            if ((b >= 0x70 && b <= 0x7f) || (b >= 0xe0 && b <= 0xe3) || b == 0xe8 || b == 0xe9 || b == 0xeb)
                return true;
            if (b == 0x0f) {
                if (pos + 1 >= remaining)
                    return true;
                const std::uint8_t b2 = ptr[pos + 1];
                return b2 >= 0x80 && b2 <= 0x8f;
            }
            return false;
        }
        return true;
    };

    const Domain::ProgramHeader* activeHeader = nullptr;
    std::optional<std::uint32_t> fastBaseRva;
    Relinker::CodeInstructionCollector().CollectEach(
        source, headers,
        [&](const Domain::ProgramHeader& header, const Domain::VirtualAddress instruction, const std::size_t decodedLength, const bool insidePrevious) {
            if (&header != activeHeader) {
                activeHeader = &header;
                fastBaseRva.reset();
                if (header.FileSize > 0) {
                    try {
                        fastBaseRva = image.GetRva(header.MappedAddress, header.FileSize);
                    } catch (const Domain::RelinkerException&) {
                    }
                }
            }
            const auto offset = instruction - header.MappedAddress;
            const auto* bytes = source.data() + header.Offset + offset;
            const auto remaining = static_cast<std::size_t>(header.FileSize - offset);
            if (!needsFullDecode(bytes, remaining)) {
                if (!fastBaseRva)
                    static_cast<void>(image.GetRva(header.MappedAddress + offset, decodedLength));
                return;
            }
            const auto info = decoder.DecodeInstruction(bytes, remaining);
            const auto rva = fastBaseRva ? CheckedRva(*fastBaseRva + offset) : image.GetRva(header.MappedAddress + offset, info.Length);
            const auto checkProtectedEntry = [&](const std::size_t length) {
                const auto entry = std::upper_bound(entryRoots.begin(), entryRoots.end(), instruction);
                if (entry != entryRoots.end() && *entry - instruction < length)
                    throw Domain::RelinkerException("TLS rewrite would overwrite an executable entry point", header.Offset + *entry - header.MappedAddress);
            };

            if (info.HasBranchTarget && !info.HasRipRelativeDisp) {
                const auto target = static_cast<std::int64_t>(rva) + static_cast<std::int64_t>(info.Length) + info.BranchDisp;
                if (target >= 0 && target <= std::numeric_limits<std::uint32_t>::max())
                    recordBranchTarget(static_cast<std::uint32_t>(target));
            }

            if (info.SegmentPrefix == 0x65 && !insidePrevious) {
                if (info.HasMemoryOperand) {
                    const auto entry = std::upper_bound(entryRoots.begin(), entryRoots.end(), instruction);
                    gsTraps.push_back({rva, info.Length, entry != entryRoots.end() && *entry - instruction < info.Length ? std::optional<Domain::FileByteOffset>(header.Offset + *entry - header.MappedAddress) : std::nullopt});
                }
                return;
            }
            if (info.SegmentPrefix != 0 && !(insidePrevious && info.SegmentPrefix != 0x64)) {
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
                const bool aluRead = supportedPrefixes && (info.RexPrefix == 0x48 || info.RexPrefix == 0x4c) && loadRegister != 4 && info.Length - position == 7 && isAluReadOpcode(bytes[position]) && (bytes[position + 1] & 0xc7) == 0x04 && bytes[position + 2] == 0x25;
                const bool wide = (info.RexPrefix & 8) != 0;
                const bool isAlu = isAluReadOpcode(bytes[position]);
                const auto address = supportedPrefixes && !loadValue && !aluRead && (bytes[position] == 0x8b || isAlu) && (wide || !hasOperandSizePrefix) ? registerAddress(bytes, position, info.Length, info.RexPrefix) : std::nullopt;
                const auto addressRegister = address ? static_cast<std::uint8_t>(((bytes[position + 1] >> 3) & 7) | ((info.RexPrefix & 4) << 1)) : std::uint8_t{4};
                if (address && addressRegister != 4) {
                    std::vector<MovedInstruction> moved;
                    auto length = info.Length;
                    while (length < kJumpSize) {
                        if (length >= header.FileSize - offset)
                            throw Domain::RelinkerException("Short guest TLS instruction ends its segment", header.Offset + offset);
                        const auto next = decoder.DecodeInstruction(bytes + length, header.FileSize - offset - length);
                        const bool relativeBranch =
                            (next.FlowKind == Codegen::ControlFlowKind::ConditionalBranch && !next.TruncatesBranchTarget && (next.IsTwoByteOpcode ? next.Opcode >= 0x80 && next.Opcode <= 0x8f : next.Opcode >= 0x70 && next.Opcode <= 0x7f)) ||
                            (next.FlowKind == Codegen::ControlFlowKind::UnconditionalJump && !next.TruncatesBranchTarget && !next.HasRipRelativeDisp && !next.IsTwoByteOpcode && (next.Opcode == 0xe9 || next.Opcode == 0xeb));
                        if (!relativeBranch && (next.FlowKind != Codegen::ControlFlowKind::Sequential || next.HasBranchTarget || next.SegmentPrefix != 0))
                            throw Domain::RelinkerException("Short guest TLS instruction is followed by an instruction that cannot move", header.Offset + offset + length);
                        std::vector<std::uint8_t> movedBytes(bytes + length, bytes + length + next.Length);
                        std::optional<std::uint32_t> branchTarget;
                        std::size_t branchDisplacementOffset = 0;
                        if (relativeBranch) {
                            const auto target = static_cast<std::int64_t>(rva) + static_cast<std::int64_t>(length + next.Length) + next.BranchDisp;
                            if (target < 0 || target > std::numeric_limits<std::uint32_t>::max())
                                throw Domain::RelinkerException("Short guest TLS instruction is followed by a branch beyond the address space", header.Offset + offset + length);
                            branchTarget = static_cast<std::uint32_t>(target);
                            if (!next.IsTwoByteOpcode && next.Opcode != 0xe9) {
                                movedBytes = next.Opcode == 0xeb ? std::vector<std::uint8_t>{0xe9} : std::vector<std::uint8_t>{0x0f, static_cast<std::uint8_t>(0x80 | (next.Opcode & 0xf))};
                                branchDisplacementOffset = movedBytes.size();
                                movedBytes.resize(movedBytes.size() + 4);
                            } else {
                                branchDisplacementOffset = next.Length - 4;
                            }
                        }
                        moved.push_back({CheckedRva(rva + length), std::move(movedBytes), next.HasRipRelativeDisp ? std::optional<std::size_t>(next.RipRelativeDispOffset) : std::nullopt, branchTarget, branchDisplacementOffset});
                        length += next.Length;
                    }
                    checkProtectedEntry(length);
                    accesses.push_back({rva, header.Offset + offset, length, false, 0, addressRegister, 0, isAlu ? bytes[position] : std::uint8_t{0}, *address, wide, std::move(moved)});
                    return;
                }
                if (!loadValue && !storeImmediate && !aluRead) {
                    if (insidePrevious) return;
                    std::ostringstream message;
                    message << "Unsupported Windows guest TLS instruction (bytes:" << std::hex << std::setfill('0');
                    for (std::size_t index = 0; index < info.Length; ++index)
                        message << ' ' << std::setw(2) << static_cast<unsigned int>(bytes[index]);
                    message << ')';
                    throw Domain::RelinkerException(message.str(), header.Offset + offset);
                }
                checkProtectedEntry(info.Length);
                accesses.push_back({rva, header.Offset + offset, info.Length, storeImmediate, storeImmediate ? Io::ReadU32(source, header.Offset + offset + position + 7) : 0, storeImmediate ? std::uint8_t{0} : loadRegister, storeImmediate ? 0 : Io::ReadU32(source, header.Offset + offset + position + 3), aluRead ? bytes[position] : std::uint8_t{0}});
            }
        },
        [&](auto completed, auto total) { report(7000 * completed / std::max<std::uint64_t>(total, 1)); },
        &entryRoots, message, functionSymbolRoots);
    for (const auto& header : headers) {
        if (header.Type == 7) {
            if (tls != nullptr)
                throw Domain::RelinkerException("Multiple ELF TLS segments");
            tls = &header;
        }
    }

    report(9000);
    for (const auto& [rva, length, entry] : gsTraps) {
        if (const auto target = findInteriorBranchTarget(rva, length))
            throw Domain::RelinkerException("Branch enters a guest GS instruction", *target);
        if (entry)
            throw Domain::RelinkerException("GS trap would overwrite an executable entry point", *entry);
        trapInstruction(sections, rva, length);
    }
    if (tls == nullptr) {
        if (!accesses.empty())
            throw Domain::RelinkerException("Guest TLS access without PT_TLS");
        return {};
    }

    if (tls->FileSize > tls->MemorySize || (tls->FileSize != 0 && (tls->Offset > source.size() || tls->FileSize > source.size() - tls->Offset)) || (tls->Alignment > 1 && !std::has_single_bit(tls->Alignment)) || tls->Alignment > 8192 || tls->MemorySize > 0x7fff0000u)
        throw Domain::RelinkerException("Invalid or unsupported ELF TLS layout", tls->Offset);
    // Native homebrew linkers can emit an empty PT_TLS placeholder.
    // It needs no Windows TLS directory unless guest code accesses TLS.
    if (tls->MemorySize == 0 && accesses.empty())
        return {};
    const auto alignment = std::max<std::uint64_t>(tls->Alignment, 16);
    const auto blockSize = CheckedRva((tls->MemorySize + alignment - 1) & ~(alignment - 1));
    const auto threadPointerAlignment = std::max<std::uint64_t>(tls->Alignment, 1);
    const auto threadPointerOffset = CheckedRva((tls->MemorySize + threadPointerAlignment - 1) & ~(threadPointerAlignment - 1));
    const auto templateOffset = CheckedRva((64 + alignment - 1) & ~(alignment - 1));
    constexpr std::uint32_t threadControlBlockSize = 0x30;
    constexpr std::int64_t stackGuardDisplacement = 0x28;
    for (const auto& access : accesses) {
        if (access.StoreImmediate || access.Displacement == 0) continue;
        const auto displacement = static_cast<std::int64_t>(std::bit_cast<std::int32_t>(access.Displacement));
        if (displacement != stackGuardDisplacement && (displacement > 0 || displacement < -static_cast<std::int64_t>(threadPointerOffset)))
            throw Domain::RelinkerException("Windows guest TLS load displacement " + std::to_string(displacement) + " is not in the thread TLS block, 0 or the stack guard at 0x28", access.FileOffset);
    }
    PeSection data{".gtls", nextRva, SectionRead | SectionWrite | 0x40u, std::vector<std::uint8_t>(templateOffset + tls->FileSize), CheckedRva(templateOffset + blockSize + threadControlBlockSize)};

    const auto indexRva = nextRva + 40;
    const auto callbackTableRva = nextRva + 48;
    const auto templateRva = nextRva + templateOffset;
    const auto codeRva = AlignRva(nextRva + data.MemorySize());
    if (tlsLayout != nullptr) *tlsLayout = {templateRva, indexRva};

    WindowsStubEmitter code(codeRva);
    const auto loadPointer = [&] {
        code.Rip({0x8b, 0x0d}, indexRva);
        code.Emit({0x65, 0x48, 0x8b, 0x04, 0x25, 0x58, 0, 0, 0, 0x48, 0x8b, 0x04, 0xc8, 0x48, 0x8d, 0x80});
        code.U32(threadPointerOffset);
    };

    code.Emit({0x83, 0xfa, 1});
    const auto processAttach = code.Branch({0x0f, 0x84});
    code.Emit({0x83, 0xfa, 2});
    const auto skipCallback = code.Branch({0x0f, 0x85});
    code.PatchBranch(processAttach, code.GetRva());
    loadPointer();

    code.Emit({0x48, 0x89, 0x00});
    code.PatchBranch(skipCallback, code.GetRva());
    code.Emit({0xc3});

    std::uint64_t patched = 0;
    for (const auto& access : accesses) {
        if (patched % 256 == 0) report(9000 + 900 * patched / accesses.size());
        ++patched;
        if (const auto target = findInteriorBranchTarget(access.Rva, access.Length))
            throw Domain::RelinkerException("Branch enters a guest TLS instruction", *target);
        patchAccess(sections, access, code.GetRva());
        code.Emit({0x48, 0x8d, 0x64, 0x24, 0x80});
        if (!access.Address.empty()) {
            if (access.AluOpcode != 0 && access.Register == 0) {
                code.Emit({0x51});
                code.Emit({0x52});
                code.Emit({0x50});
                for (const auto byte : access.Address)
                    code.Emit({byte});
                code.Emit({0x50});
                loadPointer();
                code.Emit({0x59});
                const auto rex = static_cast<std::uint8_t>((access.Wide ? 0x48 : 0x40) | 0x00);
                if (rex != 0x40)
                    code.Emit({rex});
                code.Emit({0x8b, 0x14, 0x08});
                code.Emit({0x58});
                if (access.Wide)
                    code.Emit({0x48, access.AluOpcode, 0xc2});
                else
                    code.Emit({access.AluOpcode, 0xc2});
                code.Emit({0x5a});
                code.Emit({0x59});
            } else if (access.AluOpcode != 0 && access.Register == 1) {
                code.Emit({0x51});
                code.Emit({0x50});
                for (const auto byte : access.Address)
                    code.Emit({byte});
                code.Emit({0x50});
                loadPointer();
                code.Emit({0x59});
                const auto rex = static_cast<std::uint8_t>((access.Wide ? 0x48 : 0x40) | 0x00);
                if (rex != 0x40)
                    code.Emit({rex});
                code.Emit({0x8b, 0x04, 0x08});
                if (access.Wide)
                    code.Emit({0x48, 0x8b, 0x4c, 0x24, 0x08, 0x48, access.AluOpcode, 0xc8});
                else
                    code.Emit({0x48, 0x8b, 0x4c, 0x24, 0x08, access.AluOpcode, 0xc8});
                code.Emit({0x58});
                code.Emit({0x48, 0x8d, 0x64, 0x24, 0x08});
            } else if (access.AluOpcode != 0) {
                code.Emit({0x51});
                code.Emit({0x50});
                for (const auto byte : access.Address)
                    code.Emit({byte});
                code.Emit({0x50});
                loadPointer();
                code.Emit({0x59});
                const auto rexLoad = static_cast<std::uint8_t>((access.Wide ? 0x48 : 0x40) | 0x00);
                if (rexLoad != 0x40)
                    code.Emit({rexLoad});
                code.Emit({0x8b, 0x04, 0x08});
                const auto rexAlu = static_cast<std::uint8_t>((access.Wide ? 0x48 : 0x40) | ((access.Register >> 3) << 2));
                if (rexAlu != 0x40)
                    code.Emit({rexAlu});
                code.Emit({access.AluOpcode, static_cast<std::uint8_t>(0xc0 | ((access.Register & 7) << 3))});
                code.Emit({0x58});
                code.Emit({0x59});
            } else {
                code.Emit({0x51});
                code.Emit({0x50});
                for (const auto byte : access.Address)
                    code.Emit({byte});
                code.Emit({0x50});
                loadPointer();
                code.Emit({0x59});
                const auto rex = static_cast<std::uint8_t>((access.Wide ? 0x48 : 0x40) | ((access.Register >> 3) << 2));
                if (rex != 0x40)
                    code.Emit({rex});
                code.Emit({0x8b, static_cast<std::uint8_t>(0x04 | ((access.Register & 7) << 3)), 0x08});
                if (access.Register == 0) {
                    code.Emit({0x48, 0x8d, 0x64, 0x24, 0x08});
                    code.Emit({0x59});
                } else if (access.Register == 1) {
                    code.Emit({0x58});
                    code.Emit({0x48, 0x8d, 0x64, 0x24, 0x08});
                } else {
                    code.Emit({0x58});
                    code.Emit({0x59});
                }
            }
        } else if (access.AluOpcode != 0 && access.Register == 0) {
            code.Emit({0x51});
            code.Emit({0x52});
            code.Emit({0x50});
            loadPointer();
            code.Emit({0x48, 0x8b, 0x90});
            code.U32(access.Displacement);
            code.Emit({0x58});
            code.Emit({0x48, access.AluOpcode, 0xc2});
            code.Emit({0x5a});
            code.Emit({0x59});
        } else if (access.AluOpcode != 0 && access.Register == 1) {
            code.Emit({0x51});
            code.Emit({0x50});
            loadPointer();
            code.Emit({0x48, 0x8b, 0x80});
            code.U32(access.Displacement);
            code.Emit({0x48, 0x8b, 0x4c, 0x24, 0x08});
            code.Emit({0x48, access.AluOpcode, 0xc8});
            code.Emit({0x58});
            code.Emit({0x48, 0x8d, 0x64, 0x24, 0x08});
        } else {
            const bool preserveAccumulator = access.StoreImmediate || access.Register != 0;
            const bool preserveCounter = access.Register != 1;
            if (preserveCounter) code.Emit({0x51});
            if (preserveAccumulator) code.Emit({0x50});
            loadPointer();
            if (access.AluOpcode != 0) {
                code.Emit({0x48, 0x8b, 0x80});
                code.U32(access.Displacement);
                code.Emit({static_cast<std::uint8_t>(0x48 | ((access.Register >> 3) << 2)), access.AluOpcode, static_cast<std::uint8_t>(0xc0 | ((access.Register & 7) << 3))});
            } else if (!access.StoreImmediate && access.Displacement != 0) {
                code.Emit({0x48, 0x8b, 0x80});
                code.U32(access.Displacement);
            }
            if (access.StoreImmediate) {
                code.Emit({0xc7, 0x40, 0x28});
                code.U32(access.Immediate);
            } else if (access.AluOpcode == 0 && access.Register != 0) {
                code.Emit({static_cast<std::uint8_t>(0x48 | (access.Register >> 3)), 0x89, static_cast<std::uint8_t>(0xc0 | (access.Register & 7))});
            }
            if (preserveAccumulator) code.Emit({0x58});
            if (preserveCounter) code.Emit({0x59});
        }
        code.Emit({0x48, 0x8d, 0xa4, 0x24, 0x80, 0, 0, 0});
        for (const auto& instruction : access.Moved) {
            auto bytes = instruction.Bytes;
            if (instruction.RipDisplacement) {
                const auto target = static_cast<std::int64_t>(instruction.Rva) + static_cast<std::int64_t>(bytes.size()) + std::bit_cast<std::int32_t>(Io::ReadU32(bytes, *instruction.RipDisplacement));
                const auto displacement = target - (static_cast<std::int64_t>(code.GetRva()) + static_cast<std::int64_t>(bytes.size()));
                const bool addressSize32 = Codegen::X64InstructionDecoder{}.DecodeInstruction(bytes.data(), bytes.size()).AddressSize32;
                if (!addressSize32 && (displacement < std::numeric_limits<std::int32_t>::min() || displacement > std::numeric_limits<std::int32_t>::max()))
                    throw Domain::RelinkerException("Moved RIP-relative instruction exceeds rel32 range from its TLS stub", access.FileOffset);
                Io::WriteU32(bytes, *instruction.RipDisplacement, static_cast<std::uint32_t>(displacement));
            }
            if (instruction.BranchTarget) {
                const auto displacement = static_cast<std::int64_t>(*instruction.BranchTarget) - (static_cast<std::int64_t>(code.GetRva()) + static_cast<std::int64_t>(bytes.size()));
                if (displacement < std::numeric_limits<std::int32_t>::min() || displacement > std::numeric_limits<std::int32_t>::max())
                    throw Domain::RelinkerException("Moved branch exceeds rel32 range from its TLS stub", access.FileOffset);
                Io::WriteU32(bytes, instruction.BranchDisplacementOffset, static_cast<std::uint32_t>(static_cast<std::int32_t>(displacement)));
            }
            for (const auto byte : bytes)
                code.Emit({byte});
        }
        code.Rip({0xe9}, CheckedRva(access.Rva + access.Length));
    }

    report(9900);
    const auto templateBytes = WindowsTlsTemplateBuilder().Build(*tls, image, sections, templateRva, relocations);
    std::copy(templateBytes.begin(), templateBytes.end(), data.Data.begin() + templateOffset);
    const auto writeAddress = [&](const std::size_t offset, const std::uint32_t rva) {
        Io::WriteU64(data.Data, offset, image.GetImageBase() + rva);
        relocations.push_back(CheckedRva(data.Rva + offset));
    };

    writeAddress(0, templateRva);
    writeAddress(8, CheckedRva(templateRva + blockSize + threadControlBlockSize));
    writeAddress(16, indexRva);
    writeAddress(24, callbackTableRva);
    writeAddress(48, codeRva);

    Io::WriteU32(data.Data, 36, static_cast<std::uint32_t>(std::bit_width(alignment)) << 20);
    const PeDirectory directory{data.Rva, 40};
    sections.push_back(std::move(data));
    sections.push_back({".gtcode", codeRva, SectionRead | SectionExecute | 0x20u, code.TakeBytes()});
    nextRva = AlignRva(codeRva + sections.back().Data.size());
    return directory;
}

}
