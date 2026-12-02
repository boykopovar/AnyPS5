#include <codegen/x86/XsaveLowering.hpp>
#include <codegen/CodegenException.hpp>
#include <algorithm>
#include <array>
#include <initializer_list>
#include <limits>

namespace Codegen {

namespace {

using Bytes = std::vector<std::uint8_t>;

constexpr std::int32_t kFrameSize = 0x88 + 5 * 8;
constexpr std::uint8_t kScratch = 3;
constexpr std::uint8_t kXsavecOpcode = 0xC7;
constexpr std::uint8_t kXsavecExtension = 4;
constexpr std::uint8_t kGroup15Opcode = 0xAE;
constexpr std::uint8_t kXrstorExtension = 5;
constexpr std::uint8_t kRexW = 0x48;
constexpr std::array<std::uint8_t, 13> kEnter{0x48, 0x8D, 0xA4, 0x24, 0x78, 0xFF, 0xFF, 0xFF, 0x9C, 0x50, 0x51, 0x52, 0x53};
constexpr std::array<std::uint8_t, 13> kLeave{0x5B, 0x5A, 0x59, 0x58, 0x9D, 0x48, 0x8D, 0xA4, 0x24, 0x88, 0x00, 0x00, 0x00};

bool _prefix(const std::uint8_t value) {
    return value == 0x2E || value == 0x36 || value == 0x3E || value == 0x26 || value == 0x64 || value == 0x65 || value == 0x67;
}

void _append(Bytes& bytes, const std::initializer_list<std::uint8_t> more) {
    bytes.insert(bytes.end(), more.begin(), more.end());
}

void _append(Bytes& bytes, const Bytes& more) {
    bytes.insert(bytes.end(), more.begin(), more.end());
}

Bytes _area(const MemoryOperand& memory, const std::initializer_list<std::uint8_t> instruction) {
    auto bytes = memory.Prefixes;
    _append(bytes, instruction);
    return bytes;
}

Bytes _state(const XsaveOperands& operands, const std::uint8_t modrm) {
    auto bytes = operands.Memory.Prefixes;
    if (operands.Wide) bytes.push_back(kRexW);
    _append(bytes, {0x0F, kGroup15Opcode, modrm});
    return bytes;
}

std::uint8_t _rel8(const std::size_t distance) {
    if (distance > static_cast<std::size_t>(std::numeric_limits<std::int8_t>::max()))
        throw CodegenException("XSAVE area stub branch does not fit in rel8");
    return static_cast<std::uint8_t>(distance);
}

void _address(StubBodyBuilder& body, const MemoryOperand& memory) {
    auto displacement = static_cast<std::int64_t>(memory.Displacement);
    if (memory.StackBase) displacement += kFrameSize;
    const bool address32 = std::find(memory.Prefixes.begin(), memory.Prefixes.end(), 0x67) != memory.Prefixes.end();
    if (!address32 && displacement > std::numeric_limits<std::int32_t>::max())
        throw CodegenException("XSAVE area stack displacement does not fit after spilling");
    const auto mod = memory.StackBase ? 2 : memory.Mod;
    auto bytes = memory.Prefixes;
    bytes.push_back(static_cast<std::uint8_t>(kRexW | memory.RexIndexBase));
    bytes.push_back(0x8D);
    bytes.push_back(static_cast<std::uint8_t>((mod << 6) | (kScratch << 3) | memory.Rm));
    if (memory.Rm == 4) bytes.push_back(memory.Sib);
    const auto offset = bytes.size();
    if (mod == 1) bytes.push_back(static_cast<std::uint8_t>(displacement));
    if (mod == 2 || (mod == 0 && (memory.RipRelative || (memory.Rm == 4 && (memory.Sib & 7) == 5))))
        for (unsigned shift = 0; shift < 32; shift += 8)
            bytes.push_back(static_cast<std::uint8_t>(static_cast<std::uint32_t>(displacement) >> shift));
    if (memory.RipRelative)
        body.RipRelative(bytes, offset, static_cast<std::int64_t>(memory.InstructionLength) + memory.Displacement);
    else
        body.Raw(bytes);
}

std::optional<XsaveOperands> _decode(const std::uint8_t* data, const std::size_t length, const std::uint8_t opcode, const std::uint8_t extension) {
    std::size_t pos = 0;
    Bytes prefixes;
    while (pos < length && _prefix(data[pos])) prefixes.push_back(data[pos++]);
    std::uint8_t rex = 0;
    if (pos < length && (data[pos] & 0xF0) == 0x40) rex = data[pos++];
    if (pos + 3 > length || data[pos] != 0x0F || data[pos + 1] != opcode)
        return std::nullopt;
    const auto modrm = data[pos + 2];
    if ((modrm >> 6) == 3 || ((modrm >> 3) & 7) != extension)
        return std::nullopt;
    auto memory = DecodeMemoryOperand(data, length, pos + 2, rex, std::move(prefixes));
    if (pos + 2 + memory.EncodedSize != length)
        throw CodegenException("XSAVE area operand has trailing bytes");
    return XsaveOperands{(rex & 8) != 0, std::move(memory), Bytes(data, data + length), pos + 3};
}

}

std::optional<XsaveOperands> DecodeXsavec(const std::uint8_t* data, const std::size_t length) {
    return _decode(data, length, kXsavecOpcode, kXsavecExtension);
}

std::optional<XsaveOperands> DecodeXrstor(const std::uint8_t* data, const std::size_t length) {
    return _decode(data, length, kGroup15Opcode, kXrstorExtension);
}

void EmitXsavec(StubBodyBuilder& body, const XsaveOperands& operands) {
    const auto& memory = operands.Memory;
    body.Raw(kEnter);
    _address(body, memory);
    body.Raw(std::array<std::uint8_t, 26>{0x31, 0xC9, 0x0F, 0x01, 0xD0, 0x23, 0x44, 0x24, 0x18, 0x23, 0x54, 0x24, 0x08,
        0x48, 0xC1, 0xE2, 0x20, 0x48, 0x09, 0xD0, 0x48, 0xA9, 0xF8, 0xFF, 0xFF, 0xFF});
    Bytes keep{0x48, 0x8B, 0x44, 0x24, 0x28};
    _append(keep, _area(memory, {0x48, 0x89, 0x43, 0x18}));
    Bytes compact{0x48, 0x89, 0xC1};
    _append(compact, _area(memory, {0x48, 0x8B, 0x43, 0x18}));
    _append(compact, {0x48, 0x89, 0x44, 0x24, 0x28, 0x48, 0x8B, 0x44, 0x24, 0x18, 0x48, 0x8B, 0x54, 0x24, 0x08});
    _append(compact, _state(operands, 0x23));
    _append(compact, _area(memory, {0x48, 0x89, 0x8B, 0x00, 0x02, 0x00, 0x00}));
    _append(compact, {0x48, 0x0F, 0xBA, 0xE9, 0x3F});
    _append(compact, _area(memory, {0x48, 0x89, 0x8B, 0x08, 0x02, 0x00, 0x00}));
    _append(compact, {0x83, 0xE1, 0x06, 0x83, 0xF9, 0x04, 0x75, _rel8(keep.size())});
    _append(compact, keep);
    compact.insert(compact.end(), kLeave.begin(), kLeave.end());
    _append(compact, {0xEB, _rel8(kLeave.size() + operands.Instruction.size())});
    body.Raw(std::array<std::uint8_t, 2>{0x75, _rel8(compact.size())});
    body.Raw(compact);
    body.Raw(kLeave);
    if (memory.RipRelative)
        body.RipRelative(operands.Instruction, operands.DisplacementOffset, static_cast<std::int64_t>(memory.InstructionLength) + memory.Displacement);
    else
        body.Raw(operands.Instruction);
}

void EmitXrstor(StubBodyBuilder& body, const XsaveOperands& operands) {
    const auto& memory = operands.Memory;
    body.Raw(kEnter);
    _address(body, memory);
    body.Raw(std::array<std::uint8_t, 2>{0x31, 0xC9});
    const Bytes reset{0xC7, 0x44, 0x24, 0x28, 0x80, 0x1F, 0x00, 0x00, 0xEB, 0x02};
    auto loaded = _area(memory, {0xF6, 0x83, 0x00, 0x02, 0x00, 0x00, 0x02});
    _append(loaded, {0x75, _rel8(reset.size())});
    _append(loaded, reset);
    _append(loaded, {0x31, 0xC9});
    Bytes compacted{0x0F, 0x01, 0xD0, 0x23, 0x44, 0x24, 0x18, 0x0F, 0xAE, 0x5C, 0x24, 0x28, 0xB9, 0x01, 0x00, 0x00, 0x00, 0xA8, 0x02, 0x74, _rel8(loaded.size())};
    _append(compacted, loaded);
    body.Raw(_area(memory, {0xF6, 0x83, 0x0F, 0x02, 0x00, 0x00, 0x80}));
    body.Raw(std::array<std::uint8_t, 2>{0x74, _rel8(compacted.size())});
    body.Raw(compacted);
    body.Raw(std::array<std::uint8_t, 10>{0x48, 0x8B, 0x44, 0x24, 0x18, 0x48, 0x8B, 0x54, 0x24, 0x08});
    body.Raw(_state(operands, 0x2B));
    body.Raw(std::array<std::uint8_t, 9>{0x85, 0xC9, 0x74, 0x05, 0x0F, 0xAE, 0x54, 0x24, 0x28});
    body.Raw(kLeave);
}

}
