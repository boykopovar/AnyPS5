#include "prx/libSceAgcDriver/Execution/include/Driver/Driver.hpp"
#include "prx/libSceAgcDriver/Execution/include/Driver/Dispatch/DispatchCache.hpp"
#include "Optimization/ShaderStageInputInfo.hpp"
#include <array>
#include <cstdint>
#include <iostream>
#include <memory>
#include <stdexcept>

namespace AgcDriver::DriverDetail {
struct DriverTestAccess {
    static std::shared_ptr<DispatchVariant> PatchBufferWords(const DispatchVariant& variant, std::span<const std::pair<std::uint32_t, std::uint32_t>> live) {
        return Driver::patchBufferWords(variant, live);
    }
};
}

namespace {

void Check(bool condition, const char* message) {
    if (!condition) throw std::runtime_error(message);
}

void CheckRange(std::uint64_t bufferAddress, std::uint32_t stride, std::uint32_t records, std::uint64_t tableAddress, bool allowed) {
    using namespace ShaderRecompiler;
    using namespace AgcDriver::DriverDetail;
    ShaderBufferResource raw;
    raw.UpdateAddress48(bufferAddress);
    raw.fields[1] |= stride << 16u;
    raw.fields[2] = records;
    raw.fields[3] = 0x31016facu;
    auto compiled = std::make_shared<RecompileResult>();
    DescriptorBinding buffers;
    buffers.role = DescriptorRole::GuestBuffers;
    buffers.guestDescriptor.assign(raw.fields.begin(), raw.fields.end());
    compiled->bindings.push_back(buffers);
    auto flat = buffers;
    flat.role = DescriptorRole::FlattenedSrt;
    compiled->bindings.push_back(flat);
    compiled->bufferBaseSlots.push_back({0u, 0u, 0u});
    DispatchVariant variant;
    variant.compiled = compiled;
    variant.runs.emplace_back(tableAddress, tableAddress + 16u);
    variant.words.assign(raw.fields.begin(), raw.fields.end());
    const std::array words{BufferBaseWord{0u, tableAddress, 0, raw.Base48(), raw.GetSize(), true}};
    TagDrawBufferBases_nid_no_patch(variant, words, true);
    Check(variant.dataPositions.empty() != allowed, "captured buffer range was misclassified for base relocation");
    if (allowed) {
        Check(variant.dataPositions.size() == 2u && variant.dataPositions[0] == 0u && variant.dataPositions[1] == 1u, "base relocation did not select both descriptor words");
        Check(variant.bufferWordBuffers.size() == 2u && variant.bufferWordBuffers[0].size() == 2u && variant.bufferWordBuffers[1].size() == 2u, "base relocation did not patch both words of the buffer and flat SRT copies");
        Check(!variant.bufferWordBuffers[0][0].high && variant.bufferWordBuffers[1][0].high, "base relocation did not mark the descriptor high words");
    }
    DispatchVariant unknown;
    unknown.compiled = compiled;
    unknown.runs = variant.runs;
    unknown.words = variant.words;
    const std::array missingRange{BufferBaseWord{0u, tableAddress, 0}};
    TagDrawBufferBases_nid_no_patch(unknown, missingRange, true);
    Check(unknown.dataPositions.empty(), "buffer relocation accepted an unknown buffer range");
}

void CheckBothDescriptorWordsArePatched() {
    using namespace ShaderRecompiler;
    using namespace AgcDriver::DriverDetail;
    auto compiled = std::make_shared<RecompileResult>();
    DescriptorBinding buffers;
    buffers.role = DescriptorRole::GuestBuffers;
    buffers.guestDescriptor = {0x00004000u, 0x00010010u, 0x00000040u, 0x31016facu};
    compiled->bindings.push_back(buffers);
    DispatchVariant variant;
    variant.compiled = compiled;
    variant.words = {0x00004000u, 0x00010010u};
    variant.dataPositions = {0u, 1u};
    variant.bufferWordBuffers = {
        {{0u, 0u, 0x00004000u, false}},
        {{0u, 1u, 0x00010010u, true}},
    };
    const std::array changedStride{std::pair<std::uint32_t, std::uint32_t>{0u, 0x00008000u}, std::pair<std::uint32_t, std::uint32_t>{1u, 0x00020010u}};
    Check(DriverTestAccess::PatchBufferWords(variant, changedStride) == nullptr, "a stride-only high-word change reused the stage and drew stale data");
    const std::array live{std::pair<std::uint32_t, std::uint32_t>{0u, 0x00008000u}, std::pair<std::uint32_t, std::uint32_t>{1u, 0x00010020u}};
    const auto patched = DriverTestAccess::PatchBufferWords(variant, live);
    Check(patched != nullptr, "both-word buffer relocation was refused");
    Check(patched->compiled->bindings[0].guestDescriptor[0] == 0x00008000u, "the low descriptor word did not take the new base");
    Check(patched->compiled->bindings[0].guestDescriptor[1] == 0x00010020u, "the high descriptor word did not take the new base");
    Check(patched->words[0] == 0x00008000u && patched->words[1] == 0x00010020u, "the staged table words do not match the patched descriptors");
}

}

int main() {
    try {
        constexpr std::uint64_t base = 0x100004000ull;
        CheckRange(base, 0u, 64u, base, false);
        CheckRange(base, 0u, 64u, base + 32u, false);
        CheckRange(base, 0u, 64u, base - 15u, false);
        CheckRange(base, 0u, 64u, base + 64u, true);
        CheckRange(base, 0u, 64u, base - 16u, true);
        CheckRange(base, 16u, 4u, base + 32u, false);
        CheckRange(base, 16u, 4u, base + 64u, true);
        CheckRange(base, 16u, 4u, base - 16u, true);
        CheckRange(base, 0u, 64u, 0x200004000ull, true);
        CheckRange(base, 0x3fffu, 0xffffffffu, base + 0x100000000ull, false);
        CheckBothDescriptorWordsArePatched();
        std::cout << "Buffer base tagging preserves captured byte/strided buffers and 48-bit ranges\n";
        return 0;
    } catch (const std::exception& error) {
        std::cerr << error.what() << '\n';
        return 1;
    }
}
