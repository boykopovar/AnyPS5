#include "prx/libSceAgcDriver/Execution/include/Driver/Shaders/OffsetTwins.hpp"
#include "RdnaDecoder/RdnaInstructionDecoder.hpp"
#include <cinttypes>
#include <cstdio>
#include <utility>

namespace AgcDriver::DriverDetail {
namespace {

constexpr std::uint32_t SmemEncoding = 0x3du;
constexpr std::uint32_t MubufEncoding = 0x38u;
constexpr std::uint32_t SBufferLoadDword = 8u;
constexpr std::uint32_t SBufferLoadDwordx2 = 9u;
constexpr std::uint32_t NullScalarOffset = 0x7du;
constexpr std::uint32_t SmemOffsetMask = 0x1fffffu;
constexpr std::uint32_t MubufOffsetMask = 0xfffu;
constexpr std::uint32_t FooterMagicLow = 0x65726162u;
constexpr std::uint32_t FooterMagicHigh = 0x746f6f66u;

std::size_t codeEnd(std::span<const std::uint32_t> code) {
    for (std::size_t index = code.size(); index >= 2; --index) {
        if (code[index - 2] == FooterMagicLow && code[index - 1] == FooterMagicHigh) return index - 2;
    }
    return code.size();
}

std::int32_t signExtend21(std::uint32_t value) {
    return static_cast<std::int32_t>((value ^ 0x100000u) - 0x100000u);
}

std::uint64_t hashWords(std::span<const std::uint32_t> words) {
    std::uint64_t hash = 0xcbf29ce484222325ull;
    const auto mix = [&hash](std::uint32_t word) {
        for (int shift = 0; shift < 32; shift += 8) {
            hash ^= (word >> shift) & 0xffu;
            hash *= 0x100000001b3ull;
        }
    };
    mix(static_cast<std::uint32_t>(words.size()));
    for (const auto word : words) mix(word);
    return hash;
}

void appendOffset(std::string& text, std::int32_t value) {
    char buffer[16];
    const auto magnitude = value < 0 ? 0u - static_cast<std::uint32_t>(value) : static_cast<std::uint32_t>(value);
    std::snprintf(buffer, sizeof(buffer), "%s0x%x", value < 0 ? "-" : "", magnitude);
    text += buffer;
}

}

OffsetMaskedCode MaskImmediateOffsets(std::span<const std::uint32_t> code) {
    const auto end = codeEnd(code);
    std::vector<std::uint32_t> masked(code.begin(), code.begin() + static_cast<std::ptrdiff_t>(end));
    OffsetMaskedCode result;
    result.words = end;
    const auto program = ShaderRecompiler::RdnaInstructionDecoder{}.Decode(code);
    for (const auto& instruction : program.instructions) {
        const std::size_t index = instruction.programCounter / sizeof(std::uint32_t);
        if (index + 1 >= end) continue;
        const auto word0 = masked[index];
        if ((word0 >> 26u) == SmemEncoding) {
            const auto opcode = (word0 >> 18u) & 0xffu;
            if (opcode != SBufferLoadDword && opcode != SBufferLoadDwordx2) continue;
            if (((masked[index + 1] >> 25u) & 0x7fu) == NullScalarOffset) continue;
            result.offsets.push_back({instruction.programCounter, signExtend21(masked[index + 1] & SmemOffsetMask)});
            masked[index + 1] &= ~SmemOffsetMask;
        } else if ((word0 >> 26u) == MubufEncoding) {
            result.offsets.push_back({instruction.programCounter, static_cast<std::int32_t>(word0 & MubufOffsetMask)});
            masked[index] &= ~MubufOffsetMask;
        }
    }
    result.hash = hashWords(masked);
    return result;
}

std::optional<std::string> OffsetTwinTable::Note(std::uint64_t address, std::span<const std::uint32_t> code) noexcept {
    try {
        return Record(address, code);
    } catch (...) {
        return std::nullopt;
    }
}

std::optional<std::string> OffsetTwinTable::Record(std::uint64_t address, std::span<const std::uint32_t> code) {
    auto masked = MaskImmediateOffsets(code);
    std::vector<std::uint32_t> values;
    values.reserve(masked.offsets.size());
    for (const auto& offset : masked.offsets) values.push_back(static_cast<std::uint32_t>(offset.value));
    const auto variant = hashWords(values);
    std::lock_guard lock(mutex);
    const auto [found, inserted] = firsts.try_emplace(masked.hash, First{address, masked.words, masked.offsets, {variant}});
    if (inserted) return std::nullopt;
    auto& first = found->second;
    if (first.address == address || first.words != masked.words || first.offsets.size() != masked.offsets.size()) return std::nullopt;
    std::vector<std::pair<std::size_t, std::int32_t>> changed;
    for (std::size_t index = 0; index < masked.offsets.size(); ++index) {
        if (first.offsets[index].programCounter != masked.offsets[index].programCounter) return std::nullopt;
        if (first.offsets[index].value != masked.offsets[index].value) changed.emplace_back(index, masked.offsets[index].value);
    }
    if (changed.empty() || reported.contains(address) || !first.variants.insert(variant).second) return std::nullopt;
    reported.insert(address);
    if (first.variants.size() == 2) ++families;
    ++extraCopies;
    char head[128];
    std::snprintf(head, sizeof(head), "[offset-twins] 0x%" PRIx64 ": same code as 0x%" PRIx64 " except %zu offset%s (", address, first.address, changed.size(), changed.size() == 1 ? "" : "s");
    std::string line = head;
    for (std::size_t item = 0; item < changed.size(); ++item) {
        const auto& before = first.offsets[changed[item].first];
        char pc[24];
        std::snprintf(pc, sizeof(pc), "%spc 0x%x ", item == 0 ? "" : ", ", before.programCounter);
        line += pc;
        appendOffset(line, before.value);
        line += "->";
        appendOffset(line, changed[item].second);
    }
    char tail[128];
    std::snprintf(tail, sizeof(tail), "); copies of this code: %zu; families so far: %zu with %zu extra copies", first.variants.size(), families, extraCopies);
    line += tail;
    return line;
}

}
