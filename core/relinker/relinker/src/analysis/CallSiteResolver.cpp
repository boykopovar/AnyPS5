#include <relinker/analysis/CallSiteResolver.hpp>
#include <codegen/IInstructionScanner.hpp>
#include <codegen/x86/X64OpcodeConstants.hpp>
#include <cstring>
#include <limits>
#include <memory>
#include <optional>
#include <algorithm>
#include <utility>

namespace Relinker {

namespace {
using namespace Codegen::X64OpcodeConstants;

std::int32_t readDisp32(const std::vector<std::uint8_t>& text, std::size_t offset) {
    std::uint32_t v = 0;
    std::memcpy(&v, text.data() + offset, 4);
    return static_cast<std::int32_t>(v);
}

struct RelativeOperand {
    std::size_t DisplacementOffset;
    bool AddressSize32;
};

std::optional<RelativeOperand> relativeOperand(const std::vector<std::uint8_t>& text, const Codegen::InstructionMatch& m) {
    std::size_t cur = static_cast<std::size_t>(m.Offset);
    std::size_t end = cur + m.Length;
    bool hasRexW = false;
    bool addressSize32 = false;
    bool operandSize = false;
    while (cur < end) {
        std::uint8_t b = text[cur];
        if (b >= RexMin && b <= RexMax) {
            hasRexW = (b & RexWBit) != 0;
            ++cur;
            continue;
        }
        if (b == PrefixRepne || b == PrefixRep || b == PrefixOperandSize || b == PrefixSegCs || b == PrefixSegDs || b == PrefixSegEs || b == PrefixSegSs || b == PrefixAddressSize) {
            hasRexW = false;
            if (b == PrefixAddressSize) addressSize32 = true;
            if (b == PrefixOperandSize) operandSize = true;
            ++cur;
            continue;
        }
        break;
    }
    if (cur + 2 > end) return std::nullopt;
    const std::uint8_t opcode = text[cur];
    if (opcode != OneByteGrp5Rm && (!hasRexW || opcode != OneByteModRmRangeJMax))
        return std::nullopt;
    if (opcode == OneByteGrp5Rm && operandSize && !hasRexW) return std::nullopt;
    const std::uint8_t modrm = text[cur + 1];
    const std::uint8_t mod = (modrm >> ModRmModShift) & ModRmModMask;
    const std::uint8_t rm = modrm & ModRmRmMask;
    if (mod != ModRmModIndirect || rm != ModRmRmRipRelative) return std::nullopt;
    const auto operation = (modrm >> ModRmRegShift) & ModRmRegMask;
    if (opcode == OneByteGrp5Rm && operation >= 2 && operation <= 6)
        return RelativeOperand{cur + 2, addressSize32};
    if (opcode == OneByteModRmRangeJMax && hasRexW)
        return RelativeOperand{cur + 2, addressSize32};
    return std::nullopt;
}
}

class CallSiteResolver : public ICallSiteResolver {
public:
    std::vector<FileByteOffset> ResolveCallSites(const std::vector<std::uint8_t>& textSection, FileByteOffset textSectionVAddr, VirtualAddress targetGotOrPltAddress, ByteCount targetGotOrPltSize, const std::vector<CodeRange>& unwindRanges) override;
    std::vector<std::vector<FileByteOffset>> ResolveCallSitesBatch(const std::vector<std::uint8_t>& textSection, FileByteOffset textSectionVAddr, const std::vector<CallSiteTargetRange>& targets, const std::vector<CodeRange>& unwindRanges) override;
private:
    static void validateTargetRange(VirtualAddress targetAddress, ByteCount targetSize);
    static void validateTextRange(const std::vector<std::uint8_t>& textSection, FileByteOffset textSectionVAddr);
    void ensureIndex(const std::vector<std::uint8_t>& textSection, FileByteOffset textSectionVAddr, const std::vector<CodeRange>& unwindRanges);
    std::vector<FileByteOffset> lookupTargetRange(FileByteOffset textSectionVAddr, VirtualAddress targetAddress, ByteCount targetSize) const;

    const std::vector<std::uint8_t>* _cachedTextPtr = nullptr;
    std::vector<std::pair<VirtualAddress, FileByteOffset>> _cachedTargetToInstr;
    FileByteOffset _cachedTextVAddr = 0;
    std::vector<CodeRange> _cachedUnwindRanges;
};

void CallSiteResolver::validateTargetRange(const VirtualAddress targetAddress, const ByteCount targetSize) {
    if (targetSize > std::numeric_limits<VirtualAddress>::max() - targetAddress)
        throw RelinkerException("Relocation target range exceeds the address space");
}

void CallSiteResolver::validateTextRange(const std::vector<std::uint8_t>& textSection, const FileByteOffset textSectionVAddr) {
    if (textSection.size() > std::numeric_limits<FileByteOffset>::max() - textSectionVAddr)
        throw RelinkerException("Text section range exceeds the address space");
}

void CallSiteResolver::ensureIndex(const std::vector<std::uint8_t>& textSection, const FileByteOffset textSectionVAddr, const std::vector<CodeRange>& unwindRanges) {
    if (_cachedTextPtr == &textSection && _cachedTextVAddr == textSectionVAddr && _cachedUnwindRanges == unwindRanges)
        return;

    auto scanner = Codegen::MakeInstructionScanner({}, unwindRanges);
    _cachedTextPtr = nullptr;
    _cachedTargetToInstr.clear();
    const auto candidateCount = std::count_if(textSection.begin(), textSection.end(), [](std::uint8_t b) {
        return b == OneByteGrp5Rm || b == OneByteModRmRangeJMax;
    });
    constexpr std::size_t MinRipRelativeInstructionBytes = 6;
    _cachedTargetToInstr.reserve(std::min(static_cast<std::size_t>(candidateCount), textSection.size() / MinRipRelativeInstructionBytes));
    scanner->VisitCodeSection(textSection, 0, textSection.size(), [&](const Codegen::InstructionMatch& m) {
        const auto operand = relativeOperand(textSection, m);
        if (!operand || operand->DisplacementOffset + 4 > textSection.size()) return;
        std::int32_t disp = readDisp32(textSection, operand->DisplacementOffset);
        VirtualAddress instrEnd = textSectionVAddr + m.Offset + static_cast<VirtualAddress>(m.Length);
        if (!operand->AddressSize32) {
            if (disp < 0 && instrEnd < static_cast<VirtualAddress>(-static_cast<std::int64_t>(disp))) return;
            if (disp > 0 && static_cast<VirtualAddress>(disp) > std::numeric_limits<VirtualAddress>::max() - instrEnd) return;
        }
        VirtualAddress target = instrEnd + static_cast<VirtualAddress>(static_cast<std::int64_t>(disp));
        if (operand->AddressSize32) target = static_cast<std::uint32_t>(target);
        _cachedTargetToInstr.emplace_back(target, m.Offset);
    });
    std::sort(_cachedTargetToInstr.begin(), _cachedTargetToInstr.end());
    _cachedUnwindRanges = unwindRanges;
    _cachedTextVAddr = textSectionVAddr;
    _cachedTextPtr = &textSection;
}

std::vector<FileByteOffset> CallSiteResolver::lookupTargetRange(const FileByteOffset textSectionVAddr, const VirtualAddress targetAddress, const ByteCount targetSize) const {
    std::vector<FileByteOffset> sites;
    const auto findTarget = [&](VirtualAddress target) {
        return std::lower_bound(_cachedTargetToInstr.begin(), _cachedTargetToInstr.end(),
            std::pair<VirtualAddress, FileByteOffset>{target, 0});
    };
    const auto lower = findTarget(targetAddress);
    const auto upper = findTarget(targetAddress + targetSize);
    sites.reserve(static_cast<std::size_t>(upper - lower));
    for (auto it = lower; it != upper; ++it)
        sites.push_back(textSectionVAddr + it->second);
    return sites;
}

std::vector<FileByteOffset> CallSiteResolver::ResolveCallSites(const std::vector<std::uint8_t>& textSection, const FileByteOffset textSectionVAddr, const VirtualAddress targetGotOrPltAddress, const ByteCount targetGotOrPltSize, const std::vector<CodeRange>& unwindRanges) {
    validateTargetRange(targetGotOrPltAddress, targetGotOrPltSize);
    validateTextRange(textSection, textSectionVAddr);
    if (textSection.empty()) return {};
    ensureIndex(textSection, textSectionVAddr, unwindRanges);
    return lookupTargetRange(textSectionVAddr, targetGotOrPltAddress, targetGotOrPltSize);
}

std::vector<std::vector<FileByteOffset>> CallSiteResolver::ResolveCallSitesBatch(const std::vector<std::uint8_t>& textSection, const FileByteOffset textSectionVAddr, const std::vector<CallSiteTargetRange>& targets, const std::vector<CodeRange>& unwindRanges) {
    if (targets.empty()) return {};
    std::vector<std::vector<FileByteOffset>> results;
    results.reserve(targets.size());
    const auto& first = targets.front();
    results.push_back(ResolveCallSites(textSection, textSectionVAddr, first.Address, first.Size, unwindRanges));
    for (std::size_t i = 1; i < targets.size(); ++i) {
        const auto& target = targets[i];
        validateTargetRange(target.Address, target.Size);
        results.push_back(textSection.empty() ? std::vector<FileByteOffset>{} :
            lookupTargetRange(textSectionVAddr, target.Address, target.Size));
    }
    return results;
}

std::shared_ptr<ICallSiteResolver> MakeCallSiteResolver() { return std::make_shared<CallSiteResolver>(); }

}
