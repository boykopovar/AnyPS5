#include "BdaAbi.hpp"
#include "Recompiler.hpp"
#include <array>
#include <cstdio>
#include <cstdlib>
#include <exception>
#include <set>
#include <span>
#include <spirv/unified1/spirv.hpp>
#include <stdexcept>
#include <string>
#include <string_view>
#include <vector>

namespace {

using namespace ShaderRecompiler;

void Check(bool condition, const std::string& message) {
    if (!condition) throw std::runtime_error(message);
}

SpirvTarget Target() {
    static constexpr std::array<std::uint32_t, 5> capabilities{
        spv::CapabilityInt64, spv::CapabilityPhysicalStorageBufferAddresses, spv::CapabilityStorageBuffer8BitAccess, spv::CapabilityClipDistance, spv::CapabilityInt64Atomics,
    };
    static constexpr std::array<std::string_view, 4> extensions{
        "SPV_EXT_descriptor_indexing", "SPV_KHR_8bit_storage", "SPV_KHR_float_controls", "SPV_KHR_physical_storage_buffer",
    };
    return {0x00401000u, 0x00010300u, 32, BdaAbi::Version, capabilities, extensions, false,
            {1024, 1024, 64}, 1024, 32768, {}, {}};
}

struct Counts {
    std::size_t words = 0;
    std::size_t arrayLengths = 0;
    std::size_t switches = 0;
    std::size_t calls = 0;
    std::size_t functions = 0;
    std::size_t notInlined = 0;
    std::size_t compareExchanges = 0;
    std::size_t orderings = 0;
    std::size_t lengthSelects = 0;
};

Counts Count(std::span<const std::uint32_t> words) {
    Check(words.size() >= 5 && words[0] == spv::MagicNumber, "formatted buffer once: missing SPIR-V module");
    Counts counts{words.size()};
    std::set<std::uint32_t> lengths;
    for (std::size_t offset = 5; offset < words.size();) {
        const auto count = words[offset] >> spv::WordCountShift;
        Check(count != 0 && count <= words.size() - offset, "formatted buffer once: malformed SPIR-V instruction");
        const auto opcode = words[offset] & spv::OpCodeMask;
        if (opcode == spv::OpSwitch) ++counts.switches;
        if (opcode == spv::OpArrayLength) {
            ++counts.arrayLengths;
            lengths.insert(words[offset + 2]);
        }
        if (opcode == spv::OpSelect && (lengths.contains(words[offset + 4]) || lengths.contains(words[offset + 5]))) ++counts.lengthSelects;
        if (opcode == spv::OpFunctionCall) ++counts.calls;
        if (opcode == spv::OpAtomicCompareExchange) ++counts.compareExchanges;
        if (opcode >= spv::OpUGreaterThan && opcode <= spv::OpSLessThanEqual) ++counts.orderings;
        if (opcode == spv::OpFunction) {
            ++counts.functions;
            if (count > 3 && (words[offset + 3] & spv::FunctionControlDontInlineMask) != 0) ++counts.notInlined;
        }
        offset += count;
    }
    return counts;
}

Counts Compile(std::size_t loads, bool formattedStores = false, bool gpu = false, bool pixel = false, bool registration = false, bool atomicBeforeLoads = false) {
    std::vector<std::uint32_t> code;
    if (gpu) code.push_back(0x7e160500u);
    if (atomicBeforeLoads) code.insert(code.end(), {0xe1705000u, 0x80012803u, 0xbf8c3f70u});
    for (std::uint32_t load = 0; load < loads; ++load) code.insert(code.end(), {0xe0000000u | (load * 4u), 0x80020000u | ((10u + load) << 8u)});
    code.push_back(0xbf8c3f70u);
    for (std::uint32_t load = 0; load < loads; ++load) code.insert(code.end(), {(formattedStores ? 0xe0100000u : 0xe0700000u) | (load * 4u), 0x80010000u | ((10u + load) << 8u)});
    if (pixel) code.insert(code.end(), {0x7e0e02f2u, 0xf800180fu, 0x07070707u});
    code.push_back(0xbf810000u);
    const std::span<const std::uint32_t> words(code);
    const std::array<MemoryRegion, 1> memory{{{reinterpret_cast<std::uintptr_t>(code.data()), std::as_bytes(words)}}};
    const std::array<std::uint32_t, 12> userData{0u, 0u, 0u, 0u, 0x10000000u, 0u, 0x1000u, 0x31016facu, 0x20000000u, 0u, 0x1000u, 0x31038facu};
    RecompileRequest request{};
    request.shader = {pixel ? ShaderStage::Fragment : ShaderStage::Compute, reinterpret_cast<std::uintptr_t>(code.data()), words, 0, {}};
    request.target = Target();
    request.target.registrationModules = registration;
    request.layout = {0, 0, 0, 128};
    request.context.waveSize = 32;
    request.context.userDataBaseRegister = 0;
    request.context.userData = userData;
    if (pixel) {
        request.context.pixel = ShaderPixelStageInfo{};
        request.context.pixel->wave32 = true;
        request.context.pixel->targetOutputMode[0] = 9u;
        request.context.pixel->targetExportMapping.fill(0xe4u);
    } else {
        request.context.compute = ShaderComputeStageInfo{{32u, 1u, 1u}, 0u, {false, false, false}, false, 1u};
    }
    request.context.memory = memory;
    request.useCache = false;
    const auto result = Recompile(request);
    Check(result.registrationModule == registration, std::string("formatted buffer once: the module was ") + (registration ? "not " : "") + "emitted in registration form");
    return Count(result.spirv.Words());
}

Counts CompileScalarReads(std::size_t loads) {
    std::array<std::uint32_t, 8> userData{};
    RecompileRequest request{};
    request.shader = {ShaderStage::Compute, 0u, {}, 0, {}};
    request.target = Target();
    request.layout = {0, 0, 0, 128};
    request.context.waveSize = 32;
    request.context.userDataBaseRegister = 0;
    request.context.userData = userData;
    request.context.compute = ShaderComputeStageInfo{{32u, 1u, 1u}, 0u, {false, false, false}, false, 1u};
    request.useCache = false;
    std::vector<std::uint32_t> code;
    for (std::uint32_t load = 0; load < loads; ++load) {
        code.insert(code.end(), {0xf4000200u | (load * 4u), 0xfa000004u, 0x7e040208u | (load << 8u)});
    }
    code.push_back(0xbf8c3f70u);
    for (std::uint32_t load = 0; load < loads; ++load) code.insert(code.end(), {0xe0701000u | (load * 4u), 0x80010000u | ((10u + load) << 8u)});
    code.push_back(0xbf810000u);
    const std::span<const std::uint32_t> words(code);
    const std::array<MemoryRegion, 1> memory{{{reinterpret_cast<std::uintptr_t>(words.data()), std::as_bytes(words)}}};
    request.shader.codeAddress = reinterpret_cast<std::uintptr_t>(words.data());
    request.shader.code = words;
    request.context.memory = memory;
    return Count(Recompile(request).spirv.Words());
}

}

int main() {
    try {
        const auto none = Compile(0);
        const auto one = Compile(1);
        const auto three = Compile(3);
        const auto scalarOne = CompileScalarReads(1);
        const auto scalarThree = CompileScalarReads(3);
        const auto atomicThenLoad = Compile(1, false, false, false, false, true);
        const auto gpuOne = Compile(1, false, true);
        const auto pixelSpecialized = Compile(1, false, false, true, false);
        const auto pixelRegistration = Compile(1, false, false, true, true);
        Check(pixelRegistration.compareExchanges == pixelSpecialized.compareExchanges, "formatted buffer once: in registration form a store through an aligned V# kept the unaligned compare-exchange path (" + std::to_string(pixelRegistration.compareExchanges) + " compare-exchanges, " + std::to_string(pixelSpecialized.compareExchanges) + " specialized)");
        Check(pixelRegistration.words < pixelSpecialized.words + pixelSpecialized.words / 2u, "formatted buffer once: in registration form a formatted load from a known descriptor kept every format's decoder (" + std::to_string(pixelRegistration.words) + " words, " + std::to_string(pixelSpecialized.words) + " specialized)");
        const bool runtimeFormat = std::getenv("APS5_RUNTIME_FORMATTED_BUFFER_FORMAT") != nullptr && std::getenv("APS5_NO_RUNTIME_BUFFER_FORMAT") == nullptr && std::getenv("APS5_NO_RUNTIME_BUFFER_WORDS") == nullptr;
        if (runtimeFormat) {
            Check(one.words >= gpuOne.words / 2u, "formatted buffer once: with APS5_RUNTIME_FORMATTED_BUFFER_FORMAT a formatted load from a read-only descriptor folded its format (" + std::to_string(one.words) + " words, a GPU-selected descriptor needs " + std::to_string(gpuOne.words) + ")");
            Check(one.words < 40000u, "formatted buffer once: with APS5_RUNTIME_FORMATTED_BUFFER_FORMAT a formatted load from a read-only descriptor takes " + std::to_string(one.words) + " SPIR-V words, expected under 40000 since every driver that inlines the shared function copies all of it");
        } else {
            Check(one.words < gpuOne.words / 2u, "formatted buffer once: a formatted load from a known descriptor kept every format's decoder (" + std::to_string(one.words) + " words, a GPU-selected descriptor needs " + std::to_string(gpuOne.words) + ")");
        }
        Check(one.calls == none.calls + 1 && one.functions == none.functions + 1, "formatted buffer once: one formatted load emitted " + std::to_string(one.calls - none.calls) + " calls and " + std::to_string(one.functions - none.functions) + " functions more than none, expected one call to one shared function");
        Check(three.calls == one.calls + 2 && three.functions == one.functions, "formatted buffer once: two more formatted loads from the same descriptor emitted " + std::to_string(three.calls - one.calls) + " calls and " + std::to_string(three.functions - one.functions) + " functions more, expected two calls and no function");
        Check(three.switches == one.switches, "formatted buffer once: two more formatted loads from the same descriptor emitted " + std::to_string(three.switches - one.switches) + " more format switches");
        Check(one.notInlined == none.notInlined + 1, "formatted buffer once: the shared formatted access function may be inlined back into its callers");
        const auto storeOne = Compile(1, true);
        const auto storeThree = Compile(3, true);
        Check(storeOne.functions == none.functions + 2 && storeOne.calls == none.calls + 2, "formatted buffer once: a formatted load and a formatted store to another resource emitted " + std::to_string(storeOne.functions - none.functions) + " functions and " + std::to_string(storeOne.calls - none.calls) + " calls more than none, expected one function and one call each");
        Check(storeThree.functions == storeOne.functions && storeThree.calls == storeOne.calls + 4 && storeThree.switches == storeOne.switches, "formatted buffer once: two more formatted loads and stores emitted " + std::to_string(storeThree.functions - storeOne.functions) + " functions, " + std::to_string(storeThree.calls - storeOne.calls) + " calls and " + std::to_string(storeThree.switches - storeOne.switches) + " switches more, expected four calls only");
        Check(three.words - one.words < (one.words - none.words) / 2u, "formatted buffer once: 2 more formatted loads added " + std::to_string(three.words - one.words) + " SPIR-V words, as many as the first one with its shared function (" + std::to_string(one.words - none.words) + ")");
#if ANYPS5_ENABLE_SPIRV_TOOLS
        Check(atomicThenLoad.words > 5u, "a 64-bit buffer atomic followed by a buffer read did not produce a SPIR-V module");
#else
        Check(scalarOne.arrayLengths == 1u && scalarThree.arrayLengths == 1u, "scalar buffer reads across generated labels emitted " + std::to_string(scalarThree.arrayLengths) + " OpArrayLength instructions for 3 reads (expected the first one to be reused)");
        Check(atomicThenLoad.arrayLengths > 1u, "a buffer query inside the 64-bit atomic path was reused after its merge (expected at least 2 OpArrayLength instructions, got " + std::to_string(atomicThenLoad.arrayLengths) + ")");
        const auto compileStores = [](std::span<const std::uint32_t> code, bool robust = false) {
            const std::array<std::uint32_t, 8> userData{0x10000000u, 0u, 4096u, 0x31016facu, 0x20000000u, 0u, 4096u, 0x31016facu};
            const auto address = reinterpret_cast<std::uintptr_t>(code.data());
            const std::array<MemoryRegion, 1> memory{{{address, std::as_bytes(code)}}};
            const ShaderComputeStageInfo compute{{64u, 1u, 1u}, 0u, {false, false, false}, false, 1u};
            RecompileRequest request{
                {ShaderStage::Compute, address, code, 0, {}},
                {32u, 0u, userData, compute, {}, {}, memory},
                Target(),
                {0, 0, 0, 128}
            };
            request.useCache = false;
            request.target.robustBufferAccess2 = robust;
            return Count(Recompile(request).spirv.Words());
        };
        constexpr std::array<std::uint32_t, 5> copyOne{0xe0301000u, 0x80000100u, 0xe0781000u, 0x80010100u, 0xbf810000u};
        constexpr std::array<std::uint32_t, 5> copyTwo{0xe0341000u, 0x80000100u, 0xe0781000u, 0x80010100u, 0xbf810000u};
        constexpr std::array<std::uint32_t, 3> storeOnly{0xe0781000u, 0x80010100u, 0xbf810000u};
        constexpr std::array<std::uint32_t, 5> copyFour{0xe0381000u, 0x80000100u, 0xe0781000u, 0x80010100u, 0xbf810000u};
        const auto fourDwords = compileStores(copyFour, true);
        const auto dwordOrderings = fourDwords.orderings - compileStores(copyTwo, true).orderings;
        Check(dwordOrderings == 4u, "two more dwords of a buffer load emitted " + std::to_string(dwordOrderings) + " comparisons (expected 4: one with the descriptor's bound and one with the binding's length for each)");
        const auto oneOrderings = compileStores(copyOne, true).orderings - compileStores(storeOnly, true).orderings;
        Check(oneOrderings == 6u, "a buffer load of one dword emitted " + std::to_string(oneOrderings) + " comparisons (expected 6: the index, two each with the stride and the record count, and one with the binding's length)");
        Check(fourDwords.lengthSelects == 0u, "a buffer load and store emitted " + std::to_string(fourDwords.lengthSelects) + " OpSelect on OpArrayLength, which NVIDIA's compute compiler does not survive");
        constexpr std::array<std::uint32_t, 11> guardedStores{
            0x34040082u, 0x7d8800ffu, 32u, 0xbf8a0000u, 0xe0701000u, 0x80010002u, 0xbf860003u, 0xbf8a0000u, 0xe0701100u, 0x80010002u, 0xbf810000u,
        };
        constexpr std::array<std::uint32_t, 11> scalarSum{
            0x34020082u, 0xf4200200u, 0xfa000000u, 0xf4200240u, 0xfa000004u, 0xbf8cc07fu, 0x7e040208u, 0x4a040409u, 0xe0701000u, 0x80010201u, 0xbf810000u,
        };
        const auto guarded = compileStores(guardedStores).arrayLengths;
        const auto scalar = compileStores(scalarSum).arrayLengths;
        Check(guarded == 2u, "two stores across an ended-wave branch emitted " + std::to_string(guarded) + " OpArrayLength instructions (expected 2)");
        Check(scalar == 2u, "two scalar reads and a store of their sum emitted " + std::to_string(scalar) + " OpArrayLength instructions (expected 2)");
        constexpr std::array<std::uint32_t, 6> oneRead{0xf4200200u, 0xfa000000u, 0x7e020208u, 0xe0701000u, 0x80010100u, 0xbf810000u};
        constexpr std::array<std::uint32_t, 12> threeReads{
            0xf4200200u, 0xfa000000u, 0xf4200240u, 0xfa000004u, 0xf4200280u, 0xfa000008u, 0x80080908u, 0x80080a08u, 0x7e020208u, 0xe0701000u, 0x80010100u, 0xbf810000u,
        };
        const auto reads = compileStores(threeReads, true);
        const auto readOrderings = reads.orderings - compileStores(oneRead, true).orderings;
        Check(readOrderings == 2u, "two more scalar reads of one buffer emitted " + std::to_string(readOrderings) + " comparisons (expected one for each)");
        Check(reads.lengthSelects == 0u, "scalar reads emitted " + std::to_string(reads.lengthSelects) + " OpSelect on OpArrayLength, which NVIDIA's compute compiler does not survive");
#endif
        const auto gpuThree = Compile(3, false, true);
        Check(gpuThree.functions == gpuOne.functions && gpuThree.calls > gpuOne.calls, "formatted buffer once: two more formatted loads from a GPU-selected descriptor emitted " + std::to_string(gpuThree.functions - gpuOne.functions) + " more functions, expected calls to the shared one");
        Check(gpuThree.switches == gpuOne.switches, "formatted buffer once: two more formatted loads from a GPU-selected descriptor emitted " + std::to_string(gpuThree.switches - gpuOne.switches) + " more format switches");
        Check(gpuThree.words - gpuOne.words < gpuOne.words / 10u, "formatted buffer once: 2 more formatted loads from a GPU-selected descriptor added " + std::to_string(gpuThree.words - gpuOne.words) + " SPIR-V words to a " + std::to_string(gpuOne.words) + "-word module");
        Check(gpuOne.words < 40000u, "formatted buffer once: a formatted load from a GPU-selected descriptor takes " + std::to_string(gpuOne.words) + " SPIR-V words, expected under 40000 since every driver that inlines the shared function copies all of it");
        std::printf("formatted buffer once tests passed (%zu words for 1 load, %zu for 3, format %s; GPU-selected %zu and %zu; pixel %zu specialized, %zu registration)\n", one.words, three.words, runtimeFormat ? "read at run time" : "a constant", gpuOne.words, gpuThree.words, pixelSpecialized.words, pixelRegistration.words);
        return 0;
    } catch (const std::exception& error) {
        std::fprintf(stderr, "%s\n", error.what());
        return 1;
    }
}
