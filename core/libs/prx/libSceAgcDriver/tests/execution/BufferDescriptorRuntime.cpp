#include "prx/libSceAgcDriver/Execution/include/VulkanDevice.hpp"
#include "prx/libSceAgcDriver/Graphics/include/Draw.hpp"
#include "BdaAbi.hpp"
#include "Recompiler.hpp"
#include "prx/libc/include/GuestAllocations.hpp"
#include "Optimization/DescriptorBindingBuilder.hpp"
#include "Optimization/ResourceProgram.hpp"
#include "VulkanTestDevice.hpp"
#include <algorithm>
#include <array>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <iostream>
#include <new>
#include <span>
#include <string>
#include <tuple>
#include <vector>
#ifdef _WIN32
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#include <io.h>
#else
#include <unistd.h>
#endif

namespace {

using AgcDriver::Graphics::Require;
using ShaderRecompiler::ShaderStage;

constexpr std::uint32_t Lanes = 32;
constexpr std::uint32_t InputBytes = 256;
constexpr std::uint32_t Fill = 0xdeadbeefu;
alignas(256) std::array<std::uint8_t, InputBytes> Input{};
alignas(256) std::array<std::uint32_t, Lanes> Output{};

alignas(256) constexpr std::array<std::uint32_t, 7> Code{
    0x34020082, 0xe0301000, 0x80000201, 0xbf8c3f70, 0xe0701000, 0x80010201, 0xbf810000,
};

constexpr std::uint32_t StoreValue = 0x12345678u;
alignas(256) constexpr std::array<std::uint32_t, 6> RawStore{
    0x34020082u, 0x7e0402ffu, StoreValue, 0xe0701000u, 0x80000201u, 0xbf810000u,
};

struct Case {
    const char* name;
    std::uint32_t baseOffset;
    std::uint32_t records;
    bool present;
};

std::array<std::uint32_t, 4> BufferDescriptor(const void* data, std::uint32_t bytes) {
    const auto address = reinterpret_cast<std::uintptr_t>(data);
    return {static_cast<std::uint32_t>(address), static_cast<std::uint32_t>((address >> 32u) & 0xffffu), bytes, 0x31016facu};
}

std::string Hex(std::uint32_t value) {
    char text[16];
    std::snprintf(text, sizeof(text), "0x%08x", value);
    return text;
}

ShaderRecompiler::RecompileRequest Request(std::span<const std::uint32_t> userData, const ShaderRecompiler::SpirvTarget& target, std::span<const ShaderRecompiler::MemoryRegion> memory) {
    const ShaderRecompiler::ShaderComputeStageInfo compute{{Lanes, 1, 1}, 0u, {false, false, false}, false, 1};
    return {
        {ShaderStage::Compute, reinterpret_cast<std::uintptr_t>(Code.data()), Code, 0, {}},
        {Lanes, 0, userData, compute, std::nullopt, std::nullopt, memory},
        target,
        {0, 0, 0, 128}
    };
}

void Run(AgcDriver::VulkanDevice& device, bool registrationModules, bool coherent = false) {
    alignas(256) auto code = Code;
    if (coherent) code[1] |= 0x4000u;
    const std::string mode = registrationModules ? "registration modules" : "specialized modules";
    const std::array<ShaderRecompiler::MemoryRegion, 1> memory{{{reinterpret_cast<std::uintptr_t>(code.data()), std::as_bytes(std::span(code))}}};
    std::array<std::uint32_t, 8> userData{};
    auto target = device.ComputeTarget(Lanes);
    target.registrationModules = registrationModules;
    auto request = Request(userData, target, memory);
    request.shader.code = code;
    request.shader.codeAddress = reinterpret_cast<std::uintptr_t>(code.data());
    const auto handle = ShaderRecompiler::PrepareShader(request);
    const std::array<Case, 7> cases{{
        {"aligned", 0, 128, true},
        {"base +1", 1, 128, true},
        {"base +2", 2, 128, true},
        {"base +3", 3, 128, true},
        {"records 37", 0, 37, true},
        {"records 64 base +2", 2, 64, true},
        {"absent", 0, 128, false},
    }};
    for (const auto& test : cases) {
        Output.fill(Fill);
        const auto input = test.present ? BufferDescriptor(Input.data() + test.baseOffset, test.records) : std::array<std::uint32_t, 4>{0u, 0u, 0u, 0x31016facu};
        const auto output = BufferDescriptor(Output.data(), sizeof(Output));
        std::copy(input.begin(), input.end(), userData.begin());
        std::copy(output.begin(), output.end(), userData.begin() + 4);
        ShaderRecompiler::SrtRuntime runtime{};
        runtime.userData = userData;
        const auto capture = ShaderRecompiler::CaptureResources(request, runtime, *handle);
        const auto result = ShaderRecompiler::MaterializeShader(request, *capture, *handle);
        Require(!result->registrationModule, "buffer descriptor runtime, " + mode + ", " + test.name + ": a compute shader was emitted in registration form");
        device.Dispatch(*result, 1, 1, 1, {}, reinterpret_cast<std::uintptr_t>(Code.data()));
        device.WaitIdle();
        for (std::uint32_t lane = 0; lane < Lanes; ++lane) {
            std::uint32_t expected = 0;
            if (test.present && lane * 4u + 4u <= test.records) std::memcpy(&expected, Input.data() + (test.baseOffset & ~3u) + lane * 4u, sizeof(expected));
            Require(Output[lane] == expected, "buffer descriptor runtime, " + mode + ", " + test.name + ": lane " + std::to_string(lane) + " is " + Hex(Output[lane]) + ", expected " + Hex(expected));
        }
    }
}

void EquivalentSpecializationsSharePipeline(AgcDriver::VulkanDevice& device) {
    std::array<std::uint32_t, 4> userData{};
    auto request = Request(userData, device.ComputeTarget(Lanes), {});
    request.shader.code = RawStore;
    request.shader.codeAddress = reinterpret_cast<std::uintptr_t>(RawStore.data());
    const auto handle = ShaderRecompiler::PrepareShader(request);
    const auto before = device.ComputePipelinesCreated();
    const auto dispatch = [&](std::uint32_t tail) {
        userData = BufferDescriptor(Output.data(), sizeof(Output) - sizeof(Output.back()) + tail);
        userData[3] = (userData[3] & ~7u) | tail;
        Output.fill(Fill);
        ShaderRecompiler::SrtRuntime runtime{};
        runtime.userData = userData;
        const auto capture = ShaderRecompiler::CaptureResources(request, runtime, *handle);
        const auto result = ShaderRecompiler::MaterializeShader(request, *capture, *handle);
        device.Dispatch(*result, 1, 1, 1);
        device.WaitIdle();
        Require(std::all_of(Output.begin(), Output.end() - 1, [](std::uint32_t word) { return word == StoreValue; }) && Output.back() == Fill,
                "a raw store with a " + std::to_string(tail) + "-byte tail did not write exactly the full dwords");
        return result;
    };
    const bool word3 = std::getenv("APS5_NO_RUNTIME_BUFFER_WORDS") == nullptr && std::getenv("APS5_NO_RUNTIME_BUFFER_FORMAT") == nullptr;
    const auto first = dispatch(1u);
    const auto second = dispatch(2u);
    Require(first->variantId == second->variantId && (first->specializationId == second->specializationId) == word3,
            word3 ? "the two dispatches did not share one specialization although the slot's dword 3 is read at run time"
                  : "the two dispatches did not specialize the same compiled variant with different inputs");
    const auto created = device.ComputePipelinesCreated() - before;
    Require(created == 1u, "equivalent specializations created " + std::to_string(created) + " native compute pipelines, expected one");
    Require(first->spirv.Words().data() == second->spirv.Words().data() && first->Identity() == second->Identity(),
            "equivalent specializations produced different modules or pipeline identities");
    std::printf("both dispatches wrote the expected data and created one native compute pipeline (dword 3 %s): %s\n", word3 ? "at run time" : "a constant",
                word3 ? "one specialization" : "two equivalent specializations");
}

void ScalarReads(AgcDriver::VulkanDevice& device) {
    constexpr std::array<std::uint32_t, 8> scalarCode{0x34020082u, 0xf4200200u, 0xfa000004u, 0xbf8cc07fu, 0x7e040208u, 0xe0701000u, 0x80010201u, 0xbf810000u};
    std::array<std::uint32_t, 8> userData{};
    const auto output = BufferDescriptor(Output.data(), sizeof(Output));
    std::copy(output.begin(), output.end(), userData.begin() + 4);
    auto request = Request(userData, device.ComputeTarget(Lanes), {});
    request.shader.code = scalarCode;
    request.shader.codeAddress = reinterpret_cast<std::uintptr_t>(scalarCode.data());
    request.useCache = false;
    std::uint32_t expected = 0;
    std::memcpy(&expected, Input.data() + 4u, sizeof(expected));
    for (const auto ignoredWord1 : {0u, 0x40000000u}) {
        for (const auto word : {0u, 0x31016facu, 0x91b00f2eu}) {
            auto input = BufferDescriptor(Input.data(), InputBytes);
            input[1] |= ignoredWord1;
            input[3] = word;
            std::copy(input.begin(), input.end(), userData.begin());
            Output.fill(Fill);
            const auto result = ShaderRecompiler::Recompile(request);
            device.Dispatch(result, 1, 1, 1);
            device.WaitIdle();
            Require(std::all_of(Output.begin(), Output.end(), [expected](std::uint32_t value) { return value == expected; }), "scalar buffer read changed with ignored descriptor word " + Hex(word));
        }
    }
    constexpr std::array<std::uint32_t, 13> mixedCode{0xf4200200u, 0xfa000004u, 0xbf8cc07fu, 0x34020082u, 0xe0301000u, 0x80000201u, 0xbf8c3f70u, 0xe0701000u, 0x80010201u, 0x7e060208u, 0xe0701000u, 0x80010301u, 0xbf810000u};
    for (const auto code : {std::span<const std::uint32_t>(Code), std::span<const std::uint32_t>(mixedCode)}) {
        request.shader.code = code;
        request.shader.codeAddress = reinterpret_cast<std::uintptr_t>(code.data());
        request.useCache = false;
        auto input = BufferDescriptor(Input.data(), InputBytes);
        input[3] = 0x40000000u | 0x02acu;
        std::copy(input.begin(), input.end(), userData.begin());
        bool rejected = false;
        try {
            static_cast<void>(ShaderRecompiler::Recompile(request));
        } catch (const std::runtime_error& error) {
            Require(std::string(error.what()).find("buffer descriptor uses an unsupported type") != std::string::npos, "a type-1 buffer descriptor failed for another reason");
            char words[64];
            std::snprintf(words, sizeof(words), "(buffer 0 V# %08x %08x %08x %08x)", userData[0], userData[1], userData[2], userData[3]);
            Require(std::string(error.what()).find(words) != std::string::npos, std::string("unsupported buffer descriptor error does not name ") + words + ": " + error.what());
            rejected = true;
        }
        Require(rejected, "a vector or mixed buffer access accepted a type-1 descriptor");
    }
    for (const std::uint32_t type : {0u, 2u, 3u}) {
        request.shader.code = Code;
        request.shader.codeAddress = reinterpret_cast<std::uintptr_t>(Code.data());
        request.useCache = false;
        auto input = BufferDescriptor(Input.data(), InputBytes);
        if (type != 0u) input[3] = (type << 30u) | (0x16u << 12u) | 0x02acu;
        std::copy(input.begin(), input.end(), userData.begin());
        Output.fill(Fill);
        const auto result = ShaderRecompiler::Recompile(request);
        device.Dispatch(result, 1, 1, 1);
        device.WaitIdle();
        for (std::uint32_t lane = 0; lane < Lanes; ++lane) {
            std::uint32_t expected = 0;
            if (type == 0u) std::memcpy(&expected, Input.data() + lane * 4u, sizeof(expected));
            Require(Output[lane] == expected, "buffer load through a type-" + std::to_string(type) + " V# returned " + Hex(Output[lane]) + " at lane " + std::to_string(lane) + ", expected " + Hex(expected));
        }
    }
    {
        request.shader.code = mixedCode;
        request.shader.codeAddress = reinterpret_cast<std::uintptr_t>(mixedCode.data());
        auto input = BufferDescriptor(Input.data(), InputBytes);
        input[3] = (2u << 30u) | (0x16u << 12u) | 0x02acu;
        std::copy(input.begin(), input.end(), userData.begin());
        bool rejected = false;
        try {
            static_cast<void>(ShaderRecompiler::Recompile(request));
        } catch (const std::runtime_error& error) {
            Require(std::string(error.what()).find("buffer descriptor uses an unsupported type") != std::string::npos, "a mixed scalar and vector read of a type-2 descriptor failed for another reason");
            rejected = true;
        }
        Require(rejected, "a type-2 descriptor read by both a scalar and a vector load was accepted");
    }
    for (const auto code : {std::span<const std::uint32_t>(Code), std::span<const std::uint32_t>(mixedCode)}) {
        request.shader.code = code;
        request.shader.codeAddress = reinterpret_cast<std::uintptr_t>(code.data());
        auto input = BufferDescriptor(Input.data(), InputBytes);
        input[3] = 0xffffffffu;
        std::copy(input.begin(), input.end(), userData.begin());
        Output.fill(Fill);
        const auto result = ShaderRecompiler::Recompile(request);
        device.Dispatch(result, 1, 1, 1);
        device.WaitIdle();
        const auto wanted = code.data() == mixedCode.data() ? expected : 0u;
        Require(std::all_of(Output.begin(), Output.end(), [wanted](std::uint32_t value) { return value == wanted; }), "a type-3 V# with every bit set returned " + Hex(Output[0]) + ", expected " + Hex(wanted));
    }
    constexpr std::uint32_t Kept = 0xa1b2c3d4u;
    constexpr std::array<std::uint32_t, 13> combinedCode{0xf4200200u, 0xfa000004u, 0xbf8cc07fu, 0x34020082u, 0x7e0402ffu, Kept, 0xe0301000u, 0x80000201u, 0xbf8c3f70u, 0x3a040408u, 0xe0701000u, 0x80010201u, 0xbf810000u};
    for (const std::uint32_t word3 : {0xe1016facu, 0xf1016facu, 0xffffffffu}) {
        request.shader.code = combinedCode;
        request.shader.codeAddress = reinterpret_cast<std::uintptr_t>(combinedCode.data());
        auto input = BufferDescriptor(Input.data(), InputBytes);
        input[3] = word3;
        std::copy(input.begin(), input.end(), userData.begin());
        Output.fill(Fill);
        const auto result = ShaderRecompiler::Recompile(request);
        device.Dispatch(result, 1, 1, 1);
        device.WaitIdle();
        const auto combined = expected ^ Kept;
        Require(std::all_of(Output.begin(), Output.end(), [combined](std::uint32_t value) { return value == combined; }), "a scalar and a vector load sharing the type-3 V# " + Hex(word3) + " combined to " + Hex(Output[0]) + ", expected the scalar value and the kept destination " + Hex(combined));
    }
    for (const auto code : {std::span<const std::uint32_t>(Code), std::span<const std::uint32_t>(mixedCode)}) {
        request.shader.code = code;
        request.shader.codeAddress = reinterpret_cast<std::uintptr_t>(code.data());
        auto input = BufferDescriptor(Input.data(), InputBytes);
        std::copy(input.begin(), input.end(), userData.begin());
        Output.fill(Fill);
        const auto baselineResult = ShaderRecompiler::Recompile(request);
        device.Dispatch(baselineResult, 1, 1, 1);
        device.WaitIdle();
        const auto baseline = Output;
        input[1] |= 0x40000000u;
        std::copy(input.begin(), input.end(), userData.begin());
        Output.fill(Fill);
        const auto result = ShaderRecompiler::Recompile(request);
        device.Dispatch(result, 1, 1, 1);
        device.WaitIdle();
        Require(Output == baseline, "vector or mixed buffer read changed with reserved bit 30 set");
    }
    request.shader.code = scalarCode;
    request.shader.codeAddress = reinterpret_cast<std::uintptr_t>(scalarCode.data());
    struct BoundsCase {
        std::uint32_t stride;
        std::uint32_t records;
        bool inBounds;
    };
    constexpr std::array<BoundsCase, 8> bounds{{
        {0u, 0u, false}, {0u, 7u, false}, {0u, 8u, true}, {1u, 7u, false},
        {2u, 3u, false}, {2u, 4u, true}, {4u, 0x40000000u, true}, {0x3fffu, 0xffffffffu, true},
    }};
    GuestAllocations::Mutation().Add(Input.data(), Input.size(), true, false, true);
    for (const auto& test : bounds) {
        auto input = BufferDescriptor(Input.data(), test.records);
        input[1] |= test.stride << 16u;
        std::copy(input.begin(), input.end(), userData.begin());
        Output.fill(Fill);
        const auto result = ShaderRecompiler::Recompile(request);
        ShaderRecompiler::DescriptorValue descriptor{};
        std::copy(input.begin(), input.end(), descriptor.dwords.begin());
        descriptor.dwordCount = 4u;
        const auto expectedTail = ((test.stride == 0u ? test.records : test.stride * test.records) & 3u) != 0u ? 1u : 0u;
        Require(ShaderRecompiler::BufferSpecializationFields(descriptor).tail == expectedTail, "scalar buffer size tail differs for stride " + std::to_string(test.stride) + " records " + std::to_string(test.records));
        device.Dispatch(result, 1, 1, 1);
        device.WaitIdle();
        const auto value = test.inBounds ? expected : 0u;
        Require(std::all_of(Output.begin(), Output.end(), [value](std::uint32_t word) { return word == value; }), "scalar buffer bounds differ for stride " + std::to_string(test.stride) + " records " + std::to_string(test.records));
    }
    std::uint32_t unalignedExpected = 0;
    std::memcpy(&unalignedExpected, Input.data() + 4u, sizeof(unalignedExpected));
    for (const auto& [base, records, value] : {std::tuple{Input.data() + 2u, 6u, 0u}, std::tuple{Input.data() + 2u, 8u, unalignedExpected}, std::tuple{static_cast<std::uint8_t*>(nullptr), 8u, 0u}}) {
        const auto input = BufferDescriptor(base, records);
        std::copy(input.begin(), input.end(), userData.begin());
        Output.fill(Fill);
        const auto result = ShaderRecompiler::Recompile(request);
        device.Dispatch(result, 1, 1, 1);
        device.WaitIdle();
        Require(std::all_of(Output.begin(), Output.end(), [value](std::uint32_t word) { return word == value; }), "scalar buffer read differs for base " + Hex(static_cast<std::uint32_t>(reinterpret_cast<std::uintptr_t>(base))) + " records " + std::to_string(records) + ": " + Hex(Output[0]));
    }
    constexpr std::array<std::uint32_t, 6> storeCode{0x34020082u, 0x7e0402ffu, 0x12345678u, 0xe0701000u, 0x80000201u, 0xbf810000u};
    auto oversized = BufferDescriptor(reinterpret_cast<const void*>(std::uintptr_t{0x10000000000u}), 0xffffffffu);
    oversized[1] |= 2u << 16u;
    std::copy(oversized.begin(), oversized.end(), userData.begin());
    for (const auto code : {std::span<const std::uint32_t>(scalarCode), std::span<const std::uint32_t>(Code)}) {
        request.shader.code = code;
        request.shader.codeAddress = reinterpret_cast<std::uintptr_t>(code.data());
        Output.fill(Fill);
        const auto readResult = ShaderRecompiler::Recompile(request);
        device.Dispatch(readResult, 1, 1, 1);
        device.WaitIdle();
        Require(std::all_of(Output.begin(), Output.end(), [](std::uint32_t word) { return word == 0u; }), "read through an oversized V# before any store returned " + Hex(Output[0]));
    }
    request.shader.code = storeCode;
    request.shader.codeAddress = reinterpret_cast<std::uintptr_t>(storeCode.data());
    const auto storeResult = ShaderRecompiler::Recompile(request);
    device.Dispatch(storeResult, 1, 1, 1);
    device.WaitIdle();
    const auto null = BufferDescriptor(nullptr, 8u);
    std::copy(null.begin(), null.end(), userData.begin());
    request.shader.code = scalarCode;
    request.shader.codeAddress = reinterpret_cast<std::uintptr_t>(scalarCode.data());
    Output.fill(Fill);
    const auto nullResult = ShaderRecompiler::Recompile(request);
    device.Dispatch(nullResult, 1, 1, 1);
    device.WaitIdle();
    Require(std::all_of(Output.begin(), Output.end(), [](std::uint32_t word) { return word == 0u; }), "scalar read through a null V# after a store through an oversized V# returned " + Hex(Output[0]));
    if (!device.graphicsContext().nullDescriptors) {
        std::puts("nullDescriptor unavailable: oversized reads after an oversized store not tested");
        GuestAllocations::Mutation().Remove(Input.data());
        return;
    }
    auto otherOversized = BufferDescriptor(reinterpret_cast<const void*>(std::uintptr_t{0x20000000000u}), 0xffffffffu);
    otherOversized[1] |= 2u << 16u;
    for (const auto& [descriptor, which] : {std::pair{oversized, "the same"}, std::pair{otherOversized, "another"}}) {
        std::copy(descriptor.begin(), descriptor.end(), userData.begin());
        for (const auto& [code, path] : {std::pair{std::span<const std::uint32_t>(scalarCode), "scalar"}, std::pair{std::span<const std::uint32_t>(Code), "vector"}}) {
            request.shader.code = code;
            request.shader.codeAddress = reinterpret_cast<std::uintptr_t>(code.data());
            Output.fill(Fill);
            const auto readResult = ShaderRecompiler::Recompile(request);
            device.Dispatch(readResult, 1, 1, 1);
            device.WaitIdle();
            const auto nonzero = std::find_if(Output.begin(), Output.end(), [](std::uint32_t word) { return word != 0u; });
            if (nonzero != Output.end()) throw std::runtime_error(std::string(path) + " read through " + which + " oversized V# after a store through an oversized V# returned " + Hex(*nonzero));
        }
    }
    GuestAllocations::Mutation().Remove(Input.data());
}

void DiscardedFormattedLoad(AgcDriver::VulkanDevice& device) {
    constexpr std::array<std::uint32_t, 8> formattedCode{0x7e0202ffu, 0x12345678u, 0x34040082u, 0xe0000000u, 0x80000100u, 0xe0701000u, 0x80010102u, 0xbf810000u};
    std::array<std::uint32_t, 8> userData{};
    const auto output = BufferDescriptor(Output.data(), sizeof(Output));
    std::copy(output.begin(), output.end(), userData.begin() + 4);
    auto request = Request(userData, device.ComputeTarget(Lanes), {});
    request.shader.code = formattedCode;
    request.shader.codeAddress = reinterpret_cast<std::uintptr_t>(formattedCode.data());
    request.useCache = false;
    for (const std::uint32_t type : {2u, 3u}) {
        auto input = BufferDescriptor(Input.data(), InputBytes);
        input[3] = (type << 30u) | 0x02u;
        std::copy(input.begin(), input.end(), userData.begin());
        Output.fill(Fill);
        const auto result = ShaderRecompiler::Recompile(request);
        device.Dispatch(result, 1, 1, 1);
        device.WaitIdle();
        for (std::uint32_t lane = 0; lane < Lanes; ++lane) {
            Require(Output[lane] == 0x12345678u, "a formatted load through a type-" + std::to_string(type) + " V# with a reserved selector returned " + Hex(Output[lane]) + " at lane " + std::to_string(lane) + ", expected the destination value 0x12345678");
        }
    }
}

class StderrCapture {
public:
    StderrCapture() {
        std::fflush(stderr);
        file = std::tmpfile();
        Require(file != nullptr, "buffer descriptor runtime: cannot open a temporary file for stderr");
#ifdef _WIN32
        saved = _dup(_fileno(stderr));
        _dup2(_fileno(file), _fileno(stderr));
#else
        saved = dup(fileno(stderr));
        dup2(fileno(file), fileno(stderr));
#endif
    }

    std::string Finish() {
        std::fflush(stderr);
#ifdef _WIN32
        _dup2(saved, _fileno(stderr));
        _close(saved);
#else
        dup2(saved, fileno(stderr));
        close(saved);
#endif
        std::rewind(file);
        std::string text;
        char buffer[4096];
        for (std::size_t read = 0; (read = std::fread(buffer, 1, sizeof(buffer), file)) != 0;) text.append(buffer, read);
        std::fclose(file);
        std::fwrite(text.data(), 1, text.size(), stderr);
        return text;
    }

private:
    std::FILE* file = nullptr;
    int saved = -1;
};

void LdsRuntimeType2Faults(AgcDriver::VulkanDevice& device) {
    constexpr std::array<std::uint32_t, 4> ldsLoad{0xe0310000u, 0x80000000u, 0xbf8c3f70u, 0xbf810000u};
    std::array<std::uint32_t, 8> userData{};
    auto request = Request(userData, device.ComputeTarget(Lanes), {});
    request.context.compute->ldsSizeDwords = 64u;
    request.target.runtimeBufferDescriptors = true;
    request.useCache = false;
    request.shader.code = ldsLoad;
    request.shader.codeAddress = reinterpret_cast<std::uintptr_t>(ldsLoad.data());
    for (const std::uint32_t type : {2u, 3u}) {
        auto input = BufferDescriptor(Input.data(), InputBytes);
        input[3] = (type << 30u) | (0x16u << 12u) | 0x02acu;
        std::copy(input.begin(), input.end(), userData.begin());
        const auto result = ShaderRecompiler::Recompile(request);
        StderrCapture log;
        device.Dispatch(result, 1, 1, 1);
        device.WaitIdle();
        const auto text = log.Finish();
        const auto reason = std::string("reason=") + std::to_string(static_cast<std::uint32_t>(ShaderRecompiler::BdaAbi::FaultReason::InvalidDescriptor));
        Require(text.find("BDA access failed") != std::string::npos && text.find(reason) != std::string::npos, "an LDS-target load through a runtime type-" + std::to_string(type) + " V# did not fault as an invalid descriptor");
    }
}

void RuntimeStoreAfterDiscardedLoadFaults(AgcDriver::VulkanDevice& device) {
    auto code = Code;
    code[5] = 0x80000201u;
    std::array<std::uint32_t, 8> userData{};
    auto request = Request(userData, device.ComputeTarget(Lanes), {});
    request.target.runtimeBufferDescriptors = true;
    request.useCache = false;
    request.shader.code = code;
    request.shader.codeAddress = reinterpret_cast<std::uintptr_t>(code.data());
    for (const std::uint32_t type : {2u, 3u}) {
        auto input = BufferDescriptor(Input.data(), InputBytes);
        input[3] = (type << 30u) | (0x16u << 12u) | 0x02acu;
        std::copy(input.begin(), input.end(), userData.begin());
        const auto result = ShaderRecompiler::Recompile(request);
        StderrCapture log;
        device.Dispatch(result, 1, 1, 1);
        device.WaitIdle();
        const auto text = log.Finish();
        const auto reason = std::string("reason=") + std::to_string(static_cast<std::uint32_t>(ShaderRecompiler::BdaAbi::FaultReason::InvalidDescriptor));
        Require(text.find("BDA access failed") != std::string::npos && text.find(reason) != std::string::npos, "a store through a runtime type-" + std::to_string(type) + " V# did not fault as an invalid descriptor after a load through the same V#");
    }
}

void RuntimeDiscardedLoads(AgcDriver::VulkanDevice& device) {
    constexpr std::array<std::uint32_t, 8> formattedCode{0x7e0202ffu, 0x12345678u, 0x34040082u, 0xe0000000u, 0x80000100u, 0xe0701000u, 0x80010102u, 0xbf810000u};
    constexpr std::size_t BlockBytes = 65536;
    auto* block = static_cast<std::uint8_t*>(::operator new(BlockBytes, std::align_val_t{BlockBytes}));
    Require(block != nullptr, "runtime discarded load: cannot allocate the guest block");
    std::memset(block, 0, BlockBytes);
    std::memcpy(block, Input.data(), InputBytes);
    auto* outputPtr = reinterpret_cast<std::uint32_t*>(block + 16384);
    GuestAllocations::Mutation().Add(block, BlockBytes, true, true, true, true);
    std::array<std::uint32_t, 8> userData{};
    const auto output = BufferDescriptor(outputPtr, Lanes * sizeof(std::uint32_t));
    std::copy(output.begin(), output.end(), userData.begin() + 4);
    auto request = Request(userData, device.ComputeTarget(Lanes), {});
    request.target.runtimeBufferDescriptors = true;
    request.useCache = false;
    for (const std::uint32_t type : {0u, 2u, 3u}) {
        request.shader.code = Code;
        request.shader.codeAddress = reinterpret_cast<std::uintptr_t>(Code.data());
        auto input = BufferDescriptor(block, InputBytes);
        if (type != 0u) input[3] = (type << 30u) | (0x16u << 12u) | 0x02acu;
        std::copy(input.begin(), input.end(), userData.begin());
        std::fill(outputPtr, outputPtr + Lanes, Fill);
        const auto result = ShaderRecompiler::Recompile(request);
        device.Dispatch(result, 1, 1, 1);
        device.WaitIdle();
        for (std::uint32_t lane = 0; lane < Lanes; ++lane) {
            std::uint32_t expected = 0;
            if (type == 0u) std::memcpy(&expected, Input.data() + lane * 4u, sizeof(expected));
            Require(outputPtr[lane] == expected, "runtime buffer load through a type-" + std::to_string(type) + " V# returned " + Hex(outputPtr[lane]) + " at lane " + std::to_string(lane) + ", expected " + Hex(expected));
        }
    }
    request.shader.code = formattedCode;
    request.shader.codeAddress = reinterpret_cast<std::uintptr_t>(formattedCode.data());
    for (const std::uint32_t word3 : {(2u << 30u) | 0x02u, (3u << 30u) | 0x02u, 0xc1016002u, 0xd1016002u, 0xe1016002u, 0xf1016002u}) {
        auto input = BufferDescriptor(block, InputBytes);
        if ((word3 >> 30u) == 3u) input[1] |= 0x80000000u | (16u << 16u);
        input[3] = word3;
        std::copy(input.begin(), input.end(), userData.begin());
        std::fill(outputPtr, outputPtr + Lanes, Fill);
        const auto result = ShaderRecompiler::Recompile(request);
        device.Dispatch(result, 1, 1, 1);
        device.WaitIdle();
        for (std::uint32_t lane = 0; lane < Lanes; ++lane) {
            Require(outputPtr[lane] == 0x12345678u, "runtime formatted load through V# word 3 " + Hex(word3) + " returned " + Hex(outputPtr[lane]) + " at lane " + std::to_string(lane) + ", expected the destination value 0x12345678");
        }
    }
    GuestAllocations::Mutation().Remove(block);
    ::operator delete(block, std::align_val_t{BlockBytes});
}

void DisabledMultiwordLoads(AgcDriver::VulkanDevice& device) {
    alignas(256) std::array<std::uint32_t, Lanes * 4u> input{};
    alignas(256) std::array<std::uint32_t, Lanes * 4u> output{};
    constexpr std::array<std::uint32_t, 4> previous{0xa1a2a3a4u, 0xb1b2b3b4u, 0xc1c2c3c4u, 0xd1d2d3d4u};
    for (std::uint32_t i = 0u; i < input.size(); ++i) input[i] = 0x13579bdfu ^ (i * 0x10203u);
    constexpr std::array<std::uint32_t, 4> loads{0xe0301000u, 0xe0341000u, 0xe03c1000u, 0xe0381000u};
    for (std::uint32_t width = 1u; width <= loads.size(); ++width) {
        alignas(256) const std::array<std::uint32_t, 15> code{
            0x34020084u, 0x7e0802ffu, previous[0], 0x7e0a02ffu, previous[1], 0x7e0c02ffu, previous[2],
            0x7e0e02ffu, previous[3], loads[width - 1u], 0x80000401u, 0xbf8c3f70u, 0xe0781000u, 0x80010401u, 0xbf810000u,
        };
        std::array<std::uint32_t, 8> userData{};
        const auto destination = BufferDescriptor(output.data(), sizeof(output));
        std::copy(destination.begin(), destination.end(), userData.begin() + 4u);
        auto request = Request(userData, device.ComputeTarget(Lanes), {});
        request.useCache = false;
        request.shader.code = code;
        request.shader.codeAddress = reinterpret_cast<std::uintptr_t>(code.data());
        for (const auto word3 : {0x31016facu, 0x31000facu, 0x91016facu, 0x91000facu, 0xa1016facu, 0xc1016facu, 0xd1000facu, 0xd1016facu, 0xe1016facu, 0xf1016facu}) {
            for (const bool swizzled : {false, true}) {
                if (swizzled && word3 >> 30u != 3u) continue;
                auto source = BufferDescriptor(input.data(), sizeof(input));
                if (swizzled) source[1] |= 0x80000000u | (16u << 16u);
                source[3] = word3;
                std::copy(source.begin(), source.end(), userData.begin());
                output.fill(Fill);
                const auto result = ShaderRecompiler::Recompile(request);
                device.Dispatch(result, 1u, 1u, 1u);
                device.WaitIdle();
                for (std::uint32_t lane = 0u; lane < Lanes; ++lane) {
                    for (std::uint32_t component = 0u; component < 4u; ++component) {
                        const auto offset = lane * 4u + component;
                        const auto expected = component >= width || word3 >> 30u != 0u ? previous[component] : word3 == 0x31000facu ? 0u : input[offset];
                        Require(output[offset] == expected, "load of " + std::to_string(width) + " dwords through V# word 3 " + Hex(word3) + (swizzled ? " swizzled" : "") + " lane " + std::to_string(lane) + " component " + std::to_string(component) + " returned " + Hex(output[offset]) + ", expected " + Hex(expected));
                    }
                }
            }
        }
    }
}

void DisabledSubdwordLoads(AgcDriver::VulkanDevice& device) {
    constexpr std::uint32_t Previous = 0xa1b2c3d4u;
    constexpr std::array<std::uint32_t, 4> loads{0xe0201000u, 0xe0241000u, 0xe0281000u, 0xe02c1000u};
    for (std::size_t index = 0; index < loads.size(); ++index) {
        alignas(256) const std::array<std::uint32_t, 9> code{
            0x34020082u, 0x7e0802ffu, Previous, loads[index], 0x80000401u, 0xbf8c3f70u, 0xe0701000u, 0x80010401u, 0xbf810000u,
        };
        std::array<std::uint32_t, 8> userData{};
        const auto destination = BufferDescriptor(Output.data(), sizeof(Output));
        std::copy(destination.begin(), destination.end(), userData.begin() + 4u);
        auto request = Request(userData, device.ComputeTarget(Lanes), {});
        request.useCache = false;
        request.shader.code = code;
        request.shader.codeAddress = reinterpret_cast<std::uintptr_t>(code.data());
        for (const auto word3 : {0x31016facu, 0x91016facu, 0xc1016facu, 0xd1016facu, 0xe1016facu, 0xf1016facu}) {
            auto source = BufferDescriptor(Input.data(), InputBytes);
            source[3] = word3;
            std::copy(source.begin(), source.end(), userData.begin());
            Output.fill(Fill);
            const auto result = ShaderRecompiler::Recompile(request);
            device.Dispatch(result, 1u, 1u, 1u);
            device.WaitIdle();
            for (std::uint32_t lane = 0u; lane < Lanes; ++lane) {
                std::uint32_t expected = Previous;
                if (word3 >> 30u == 0u) {
                    if (index == 0u) expected = Input[lane * 4u];
                    else if (index == 1u) expected = static_cast<std::uint32_t>(static_cast<std::int32_t>(static_cast<std::int8_t>(Input[lane * 4u])));
                    else if (index == 2u) {
                        std::uint16_t value = 0;
                        std::memcpy(&value, Input.data() + lane * 4u, sizeof(value));
                        expected = value;
                    } else {
                        std::int16_t value = 0;
                        std::memcpy(&value, Input.data() + lane * 4u, sizeof(value));
                        expected = static_cast<std::uint32_t>(static_cast<std::int32_t>(value));
                    }
                }
                Require(Output[lane] == expected, "subdword load " + std::to_string(index) + " through V# word 3 " + Hex(word3) + " lane " + std::to_string(lane) + " returned " + Hex(Output[lane]) + ", expected " + Hex(expected));
            }
        }
    }
}

void CachedKeptDestinationOrder(AgcDriver::VulkanDevice& device) {
    alignas(256) std::array<std::uint32_t, Lanes * 4u> input{};
    alignas(256) std::array<std::uint32_t, Lanes * 4u> output{};
    constexpr std::uint32_t Previous = 0xa1a2a3a4u;
    for (std::uint32_t i = 0u; i < input.size(); ++i) input[i] = 0x2468ace1u ^ (i * 0x10305u);
    alignas(256) static constexpr std::array<std::uint32_t, 9> code{0x34020084u, 0x7e0802ffu, Previous, 0xe0301000u, 0x80000401u, 0xbf8c3f70u, 0xe0701000u, 0x80010401u, 0xbf810000u};
    std::array<std::uint32_t, 8> userData{};
    const auto destination = BufferDescriptor(output.data(), sizeof(output));
    std::copy(destination.begin(), destination.end(), userData.begin() + 4u);
    auto request = Request(userData, device.ComputeTarget(Lanes), {});
    request.useCache = true;
    request.shader.code = code;
    request.shader.codeAddress = reinterpret_cast<std::uintptr_t>(code.data());
    for (const auto& order : {std::array{0u, 0x91016facu, 0u, 0xa1016facu, 0u, 0xc1016facu, 0u, 0xf1016facu}, std::array{0xf1016facu, 0u, 0xc1016facu, 0u, 0x91016facu, 0u, 0xa1016facu, 0u}}) {
        for (const auto word3 : order) {
            auto source = BufferDescriptor(input.data(), sizeof(input));
            if (word3 == 0u) source.fill(0u);
            else source[3] = word3;
            std::copy(source.begin(), source.end(), userData.begin());
            output.fill(Fill);
            ShaderRecompiler::SrtRuntime runtime{};
            runtime.userData = userData;
            const auto capture = ShaderRecompiler::CaptureResources(request, runtime);
            Require(capture != nullptr, "a cached load through a discarded V# did not capture");
            const auto result = ShaderRecompiler::Recompile(request, *capture);
            device.Dispatch(*result, 1u, 1u, 1u);
            device.WaitIdle();
            for (std::uint32_t lane = 0u; lane < Lanes; ++lane) {
                const auto expected = word3 == 0u ? 0u : Previous;
                Require(output[lane * 4u] == expected, "cached load through V# word 3 " + Hex(word3) + " lane " + std::to_string(lane) + " returned " + Hex(output[lane * 4u]) + ", expected " + Hex(expected));
            }
        }
    }
}

void DisabledDescriptors(AgcDriver::VulkanDevice& device) {
    constexpr auto Value = StoreValue;
    alignas(256) static constexpr std::array<std::uint32_t, 5> formattedStore{0x7e0202ffu, Value, 0xe0102000u, 0x80000100u, 0xbf810000u};
    alignas(256) static constexpr std::array<std::uint32_t, 7> formattedLoad{0x34020082u, 0xe0002000u, 0x80000200u, 0xbf8c3f70u, 0xe0701000u, 0x80010201u, 0xbf810000u};
    alignas(256) static constexpr std::array<std::uint32_t, 8> keptRawLoad{0x34020082u, 0x7e040301u, 0xe0301000u, 0x80000201u, 0xbf8c3f70u, 0xe0701000u, 0x80010201u, 0xbf810000u};
    alignas(256) static constexpr std::array<std::uint32_t, 8> keptFormattedLoad{0x34020082u, 0x7e040301u, 0xe0002000u, 0x80000200u, 0xbf8c3f70u, 0xe0701000u, 0x80010201u, 0xbf810000u};
    alignas(256) static constexpr std::array<std::uint32_t, 6> atomicAdd{0x34020082u, 0x7e0402ffu, Value, 0xe0c81000u, 0x80000201u, 0xbf810000u};
    alignas(256) static constexpr std::array<std::uint32_t, 7> atomicAddX2{0x34020083u, 0x7e0402ffu, Value, 0x7e060280u, 0xe1481000u, 0x80000201u, 0xbf810000u};
    alignas(256) static constexpr std::array<std::uint32_t, 6> typedStore{0x34020082u, 0x7e0402ffu, Value, 0xe8b41000u, 0x80000201u, 0xbf810000u};
    alignas(256) static constexpr std::array<std::uint32_t, 9> typedStoreXyzw{0x34020084u, 0x7e0402ffu, Value, 0x7e060302u, 0x7e080302u, 0x7e0a0302u, 0xea6f1000u, 0x80000201u, 0xbf810000u};
    alignas(256) static constexpr std::array<std::uint32_t, 9> rawStoreX2{0x34020083u, 0x7e0402ffu, Value, 0x7e060302u, 0x7e080302u, 0x7e0a0302u, 0xe0741000u, 0x80000201u, 0xbf810000u};
    alignas(256) static constexpr std::array<std::uint32_t, 9> rawStoreX4{0x34020084u, 0x7e0402ffu, Value, 0x7e060302u, 0x7e080302u, 0x7e0a0302u, 0xe0781000u, 0x80000201u, 0xbf810000u};
    alignas(256) static constexpr std::array<std::uint32_t, 9> formattedStoreXyzw{0x34020084u, 0x7e0402ffu, Value, 0x7e060302u, 0x7e080302u, 0x7e0a0302u, 0xe01c1000u, 0x80000201u, 0xbf810000u};
    alignas(256) static constexpr std::array<std::uint32_t, 9> formattedStoreD16Xyzw{0x34020083u, 0x7e0402ffu, Value, 0x7e060302u, 0x7e080302u, 0x7e0a0302u, 0xe21c1000u, 0x80000201u, 0xbf810000u};
    std::array<std::uint32_t, 8> userData{};
    auto request = Request(userData, device.ComputeTarget(Lanes), {});
    request.useCache = false;
    const auto output = BufferDescriptor(Output.data(), sizeof(Output));
    std::copy(output.begin(), output.end(), userData.begin() + 4);
    const auto dispatch = [&](std::span<const std::uint32_t> code, const std::array<std::uint32_t, 4>& descriptor) {
        request.shader.code = code;
        request.shader.codeAddress = reinterpret_cast<std::uintptr_t>(code.data());
        std::copy(descriptor.begin(), descriptor.end(), userData.begin());
        Output.fill(Fill);
        const auto result = ShaderRecompiler::Recompile(request);
        device.Dispatch(result, 1, 1, 1);
        device.WaitIdle();
    };
    const auto all = [](std::uint32_t expected) { return std::all_of(Output.begin(), Output.end(), [expected](std::uint32_t value) { return value == expected; }); };
    const auto raw = [](const void* data, std::uint32_t bytes, std::uint32_t word3) {
        auto descriptor = BufferDescriptor(data, bytes);
        descriptor[3] = word3;
        return descriptor;
    };
    const auto strided = [](const void* data, std::uint32_t word3) {
        auto descriptor = BufferDescriptor(data, Lanes);
        descriptor[1] |= 4u << 16u;
        descriptor[3] = word3;
        return descriptor;
    };
    std::array<std::uint32_t, Lanes> input{};
    std::memcpy(input.data(), Input.data(), sizeof(input));
    dispatch(Code, raw(Input.data(), InputBytes, 0x31016facu));
    Require(Output == input, "raw load through a TYPE 0 32_FLOAT V# did not read the buffer");
    dispatch(formattedLoad, strided(Input.data(), 0x31014facu));
    Require(Output == input, "formatted load through a TYPE 0 32_UINT V# did not read the buffer");
    dispatch(RawStore, raw(Output.data(), sizeof(Output), 0x31016facu));
    Require(all(Value), "raw store through a TYPE 0 32_FLOAT V# did not write every lane");
    dispatch(formattedStore, strided(Output.data(), 0x31016facu));
    Require(all(Value), "formatted store through a TYPE 0 32_FLOAT V# did not write every lane");
    dispatch(Code, raw(Input.data(), InputBytes, 0x31000facu));
    Require(all(0u), "raw load through a TYPE 0 FORMAT 0 V# did not return 0");
    dispatch(formattedLoad, strided(Input.data(), 0x31000facu));
    Require(all(0u), "formatted load through a TYPE 0 FORMAT 0 V# did not return 0");
    dispatch(rawStoreX2, raw(Output.data(), sizeof(Output), 0x31016facu));
    Require(all(Value), "two-dword store through a TYPE 0 32_FLOAT V# did not write every word");
    dispatch(rawStoreX4, raw(Output.data(), sizeof(Output), 0x31016facu));
    Require(all(Value), "four-dword store through a TYPE 0 32_FLOAT V# did not write every word");
    dispatch(formattedStoreXyzw, raw(Output.data(), sizeof(Output), 0x3104dfacu));
    Require(all(Value), "formatted xyzw store through a TYPE 0 32_32_32_32_FLOAT V# did not write every word");
    for (const auto word3 : {0x31000facu, 0x91000facu, 0x91016facu, 0x91b00facu, 0xd1000facu, 0xd1016facu, 0x9104dfacu, 0xd104dfacu}) {
        dispatch(RawStore, raw(Output.data(), sizeof(Output), word3));
        Require(all(Fill), "raw store through V# word 3 " + Hex(word3) + " wrote memory");
        dispatch(formattedStore, strided(Output.data(), word3));
        Require(all(Fill), "formatted store through V# word 3 " + Hex(word3) + " wrote memory");
        for (const auto& [code, access] : {std::pair{std::span<const std::uint32_t>(rawStoreX2), "two-dword store"}, std::pair{std::span<const std::uint32_t>(rawStoreX4), "four-dword store"},
                 std::pair{std::span<const std::uint32_t>(formattedStoreXyzw), "formatted xyzw store"}, std::pair{std::span<const std::uint32_t>(formattedStoreD16Xyzw), "formatted d16 xyzw store"}}) {
            dispatch(code, raw(Output.data(), sizeof(Output), word3));
            Require(all(Fill), std::string(access) + " through V# word 3 " + Hex(word3) + " wrote memory");
        }
    }
    dispatch(typedStore, raw(Output.data(), sizeof(Output), 0x31016facu));
    Require(all(Value), "typed store through a TYPE 0 V# did not write every lane");
    dispatch(typedStoreXyzw, raw(Output.data(), sizeof(Output), 0x31016facu));
    Require(all(Value), "typed xyzw store through a TYPE 0 V# did not write every word");
    dispatch(atomicAdd, raw(Output.data(), sizeof(Output), 0x31016facu));
    Require(all(Fill + Value), "atomic add through a TYPE 0 V# did not add in every lane");
    dispatch(atomicAddX2, raw(Output.data(), sizeof(Output), 0x31016facu));
    for (std::uint32_t word = 0; word < Lanes; ++word) Require(Output[word] == (word % 2u == 0u ? Fill + Value : Fill), "64-bit atomic add through a TYPE 0 V# wrote " + Hex(Output[word]) + " to word " + std::to_string(word));
    for (const auto word3 : {0x91000facu, 0x91016facu, 0x91b00facu, 0xd1000facu, 0xd1016facu, 0xf1016facu, 0x9104dfacu, 0xd104dfacu}) {
        for (const auto& [code, access] : {std::pair{std::span<const std::uint32_t>(typedStore), "typed store"}, std::pair{std::span<const std::uint32_t>(typedStoreXyzw), "typed xyzw store"},
                 std::pair{std::span<const std::uint32_t>(atomicAdd), "atomic add"}, std::pair{std::span<const std::uint32_t>(atomicAddX2), "64-bit atomic add"}}) {
            dispatch(code, raw(Output.data(), sizeof(Output), word3));
            Require(all(Fill), std::string(access) + " through V# word 3 " + Hex(word3) + " wrote memory");
        }
    }
    dispatch(formattedStore, {0x02100b00u, 0xc3c00000u, 0x010dc1dfu, 0x91b00facu});
    Require(all(Fill), "store through an image T# read as a V# wrote memory");
    std::array<std::uint32_t, Lanes> laneOffsets{};
    for (std::uint32_t lane = 0; lane < Lanes; ++lane) laneOffsets[lane] = lane * 4u;
    dispatch(keptRawLoad, raw(Input.data(), InputBytes, 0x31016facu));
    Require(Output == input, "raw load through a TYPE 0 V# after a register move did not read the buffer");
    dispatch(keptFormattedLoad, strided(Input.data(), 0x31014facu));
    Require(Output == input, "formatted load through a TYPE 0 V# after a register move did not read the buffer");
    for (const auto word3 : {0x91000facu, 0x91016facu, 0xc1016facu, 0xd1000facu, 0xd1016facu, 0xe1016facu, 0xf1016facu}) {
        dispatch(keptRawLoad, raw(Input.data(), InputBytes, word3));
        Require(Output == laneOffsets, "raw load through V# word 3 " + Hex(word3) + " did not keep its destination");
        dispatch(keptFormattedLoad, strided(Input.data(), word3));
        Require(Output == laneOffsets, "formatted load through V# word 3 " + Hex(word3) + " did not keep its destination");
    }
    const auto rejects = [&](std::span<const std::uint32_t> code, std::uint32_t word3, const char* access) {
        bool rejected = false;
        try {
            dispatch(code, raw(Output.data(), sizeof(Output), word3));
        } catch (const std::runtime_error& error) {
            const auto message = std::string(error.what());
            Require(message.find("buffer descriptor uses an unsupported type") != std::string::npos && message.find("first used at pc 0x") != std::string::npos, std::string(access) + " through V# word 3 " + Hex(word3) + " failed for another reason: " + message);
            rejected = true;
        }
        Require(rejected, std::string(access) + " accepted V# word 3 " + Hex(word3));
    };
    for (const auto word3 : {0x71000facu, 0x71016facu}) {
        rejects(Code, word3, "a raw load");
        rejects(RawStore, word3, "a raw store");
        rejects(formattedStore, word3, "a formatted store");
    }
    {
        const auto word3 = 0xb107ffacu;
        rejects(RawStore, word3, "a raw store");
        rejects(formattedStore, word3, "a formatted store");
    }
    const auto indexed = [&](const void* data, std::uint32_t bytes) {
        auto descriptor = BufferDescriptor(data, bytes);
        descriptor[1] |= 4u << 16u;
        descriptor[3] = 0xf107ffacu;
        return descriptor;
    };
    dispatch(keptRawLoad, indexed(Input.data(), InputBytes));
    Require(Output == laneOffsets, "load through a TYPE 3 V# with a nonzero stride did not keep its destination");
    auto unmappedType3 = indexed(reinterpret_cast<const void*>(std::uintptr_t{0x10000000000u}), InputBytes);
    unmappedType3[1] |= 0x80000000u;
    for (const auto word3 : {0xc1016facu, 0xd1016facu, 0xe1016facu, 0xf1016facu}) {
        unmappedType3[3] = word3;
        dispatch(keptRawLoad, unmappedType3);
        Require(Output == laneOffsets, "load through an unmapped swizzled TYPE 3 V# word 3 " + Hex(word3) + " did not keep its destination");
    }
    auto stridedControl = indexed(Input.data(), InputBytes);
    stridedControl[3] = 0x31016facu;
    dispatch(Code, stridedControl);
    Require(Output == input, "type 0 load through a V# with a nonzero stride did not read the buffer");
    constexpr std::array<std::uint32_t, 6> tidLoad{0x34040082u, 0xe0000000u, 0x80000100u, 0xe0701000u, 0x80010102u, 0xbf810000u};
    alignas(256) static constexpr std::array<std::uint32_t, 8> keptTidLoad{0x34040082u, 0x7e020302u, 0xe0000000u, 0x80000100u, 0xbf8c3f70u, 0xe0701000u, 0x80010102u, 0xbf810000u};
    auto indexedTid = indexed(Input.data(), InputBytes);
    indexedTid[3] = 0xf1814004u;
    dispatch(keptTidLoad, indexedTid);
    Require(Output == laneOffsets, "load through a TYPE 3 V# with a per-lane index did not keep its destination");
    auto stridedTid = indexedTid;
    stridedTid[3] = 0x11814004u;
    dispatch(tidLoad, stridedTid);
    Require(Output == input, "type 0 load through a V# with a per-lane index and stride did not scale the index");
    dispatch(RawStore, indexed(Output.data(), sizeof(Output)));
}

}

int main(int argc, char** argv) {
    try {
        const auto device = OpenVulkanTestDevice();
        if (!device) return VulkanTestSkipped;
        if (argc > 1 && std::string(argv[1]) == "--equivalent-specializations") {
            EquivalentSpecializationsSharePipeline(*device);
            return 0;
        }
        for (std::uint32_t index = 0; index < InputBytes; ++index) Input[index] = static_cast<std::uint8_t>(index * 41u + 3u + (index >> 3u));
        Run(*device, false);
        Run(*device, true);
        Run(*device, false, true);
        Run(*device, true, true);
        ScalarReads(*device);
        DiscardedFormattedLoad(*device);
        LdsRuntimeType2Faults(*device);
        RuntimeStoreAfterDiscardedLoadFaults(*device);
        RuntimeDiscardedLoads(*device);
        DisabledDescriptors(*device);
        DisabledMultiwordLoads(*device);
        DisabledSubdwordLoads(*device);
        CachedKeptDestinationOrder(*device);
        std::puts("buffer descriptor runtime tests passed");
        return 0;
    } catch (const std::exception& error) {
        std::cerr << error.what() << '\n';
        return 1;
    }
}
