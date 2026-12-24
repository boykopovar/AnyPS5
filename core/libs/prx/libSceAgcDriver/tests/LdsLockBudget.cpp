#include "BdaAbi.hpp"
#include "Recompiler.hpp"
#include "SpirvBackend/SpirvEmitterHelpers.hpp"
#include <spirv/unified1/spirv.hpp>
#include <array>
#include <cstdint>
#include <functional>
#include <iostream>
#include <map>
#include <set>
#include <span>
#include <stdexcept>
#include <string>
#include <string_view>
#include <vector>

namespace {

using namespace ShaderRecompiler;

void require(bool condition, const std::string& message) {
    if (!condition) throw std::runtime_error(message);
}

std::uint64_t workgroupBytes(std::span<const std::uint32_t> words) {
    std::map<std::uint32_t, std::span<const std::uint32_t>> types;
    std::map<std::uint32_t, std::uint32_t> constants;
    std::vector<std::uint32_t> pointers;
    for (std::size_t offset = 5; offset < words.size();) {
        const auto count = words[offset] >> 16u;
        require(count != 0u && count <= words.size() - offset, "malformed SPIR-V instruction");
        const auto instruction = words.subspan(offset, count);
        const auto opcode = static_cast<spv::Op>(instruction[0] & 0xffffu);
        if (opcode == spv::OpTypeInt || opcode == spv::OpTypeFloat || opcode == spv::OpTypeVector || opcode == spv::OpTypeArray || opcode == spv::OpTypeStruct || opcode == spv::OpTypePointer) types.emplace(instruction[1], instruction);
        if (opcode == spv::OpConstant) constants.emplace(instruction[2], instruction[3]);
        if (opcode == spv::OpVariable && instruction[3] == spv::StorageClassWorkgroup) pointers.push_back(instruction[1]);
        offset += count;
    }
    const std::function<std::uint64_t(std::uint32_t)> size = [&](std::uint32_t id) -> std::uint64_t {
        const auto type = types.at(id);
        switch (static_cast<spv::Op>(type[0] & 0xffffu)) {
        case spv::OpTypeInt: case spv::OpTypeFloat: return type[2] / 8u;
        case spv::OpTypeVector: return size(type[2]) * type[3];
        case spv::OpTypeArray: return size(type[2]) * constants.at(type[3]);
        case spv::OpTypeStruct: {
            std::uint64_t bytes = 0;
            for (const auto member : type.subspan(2)) bytes += size(member);
            return bytes;
        }
        default: throw std::runtime_error("unexpected Workgroup variable type");
        }
    };
    std::uint64_t bytes = 0;
    for (const auto pointer : pointers) {
        const auto type = types.at(pointer);
        require((type[0] & 0xffffu) == spv::OpTypePointer, "Workgroup variable is not a pointer");
        bytes += size(type[3]);
    }
    return bytes;
}

std::uint64_t namedWorkgroupBytes(std::span<const std::uint32_t> words, std::string_view name) {
    std::map<std::uint32_t, std::span<const std::uint32_t>> types;
    std::map<std::uint32_t, std::uint32_t> constants;
    std::uint32_t named = 0;
    std::uint32_t pointer = 0;
    for (std::size_t offset = 5; offset < words.size();) {
        const auto count = words[offset] >> 16u;
        require(count != 0u && count <= words.size() - offset, "malformed SPIR-V instruction");
        const auto instruction = words.subspan(offset, count);
        const auto opcode = static_cast<spv::Op>(instruction[0] & 0xffffu);
        if (opcode == spv::OpTypeInt || opcode == spv::OpTypeFloat || opcode == spv::OpTypeVector || opcode == spv::OpTypeArray || opcode == spv::OpTypeStruct || opcode == spv::OpTypePointer) types.emplace(instruction[1], instruction);
        if (opcode == spv::OpConstant) constants.emplace(instruction[2], instruction[3]);
        if (opcode == spv::OpName && std::string_view(reinterpret_cast<const char*>(instruction.data() + 2)) == name) named = instruction[1];
        if (opcode == spv::OpVariable && instruction[2] == named && instruction[3] == spv::StorageClassWorkgroup) pointer = instruction[1];
        offset += count;
    }
    require(named != 0u, "named Workgroup variable is missing");
    require(pointer != 0u, "named variable is not Workgroup storage");
    const std::function<std::uint64_t(std::uint32_t)> size = [&](std::uint32_t id) -> std::uint64_t {
        const auto type = types.at(id);
        switch (static_cast<spv::Op>(type[0] & 0xffffu)) {
        case spv::OpTypeInt: case spv::OpTypeFloat: return type[2] / 8u;
        case spv::OpTypeVector: return size(type[2]) * type[3];
        case spv::OpTypeArray: return size(type[2]) * constants.at(type[3]);
        case spv::OpTypeStruct: {
            std::uint64_t bytes = 0;
            for (const auto member : type.subspan(2)) bytes += size(member);
            return bytes;
        }
        default: throw std::runtime_error("unexpected named Workgroup variable type");
        }
    };
    const auto pointerType = types.at(pointer);
    require((pointerType[0] & 0xffffu) == spv::OpTypePointer, "named Workgroup variable is not a pointer");
    return size(pointerType[3]);
}
std::set<std::uint32_t> compareExchangeWidths(std::span<const std::uint32_t> words) {
    std::map<std::uint32_t, std::uint32_t> widths;
    std::set<std::uint32_t> found;
    std::uint32_t faultFunction = 0;
    bool inFaultFunction = false;
    for (std::size_t offset = 5; offset < words.size();) {
        const auto count = words[offset] >> 16u;
        require(count != 0u && count <= words.size() - offset, "malformed SPIR-V instruction");
        const auto instruction = words.subspan(offset, count);
        const auto opcode = static_cast<spv::Op>(instruction[0] & 0xffffu);
        if (opcode == spv::OpName && std::string_view(reinterpret_cast<const char*>(instruction.data() + 2)) == "record_bda_fault") faultFunction = instruction[1];
        if (opcode == spv::OpFunction) inFaultFunction = instruction[2] == faultFunction;
        if (opcode == spv::OpTypeInt) widths.emplace(instruction[1], instruction[2]);
        if (opcode == spv::OpAtomicCompareExchange && !inFaultFunction) found.insert(widths.at(instruction[1]));
        offset += count;
    }
    return found;
}

RecompileResult compile(std::uint32_t waveSize, std::uint32_t limit, bool int64Atomics) {
    static constexpr std::array<std::uint32_t, 8> code{
        0x7e020280u, 0x7e0402c1u, 0x7e060280u, 0x7e080281u,
        0xd9000000u, 0x00000201u, 0xbf8cc07fu, 0xbf810000u
    };
    static constexpr std::array<std::uint32_t, 8> capabilities{spv::CapabilityShader, spv::CapabilityGroupNonUniform, spv::CapabilityGroupNonUniformBallot, spv::CapabilityGroupNonUniformShuffle, spv::CapabilityInt64, spv::CapabilityPhysicalStorageBufferAddresses, spv::CapabilityStorageBuffer8BitAccess, spv::CapabilityInt64Atomics};
    static constexpr std::array<std::string_view, 2> extensions{"SPV_KHR_physical_storage_buffer", "SPV_KHR_8bit_storage"};
    static constexpr std::array<std::uint32_t, 4> userData{};
    RecompileRequest request{};
    request.shader = {ShaderStage::Compute, 0x20000u, code, 0, {}};
    request.context.waveSize = waveSize;
    request.context.userData = userData;
    request.context.compute = ShaderComputeStageInfo{{64u, 1u, 1u}, 16u, {false, false, false}, false, 1u};
    request.target.vulkanVersion = 0x00403000u;
    request.target.spirvVersion = 0x00010600u;
    request.target.subgroupSize = 32;
    request.target.bdaAbiVersion = ShaderRecompiler::BdaAbi::Version;
    request.target.supportedCapabilities = std::span(capabilities).first(int64Atomics ? 8u : 7u);
    request.target.supportedExtensions = extensions;
    request.target.maxWorkgroupSize = {1024u, 1024u, 64u};
    request.target.maxWorkgroupInvocations = 1024;
    request.target.maxWorkgroupSharedMemoryBytes = limit;
    request.layout = {0, 0, 0, 128};
    request.useCache = false;
    return Recompile(request);
}

void verify(std::uint32_t waveSize, std::uint32_t limit, bool int64Atomics) {
    const auto result = compile(waveSize, limit, int64Atomics);
    require(!result.spirv.empty(), "LDS atomic program did not compile");
    const auto declared = workgroupBytes(result.spirv.Words());
    require(declared <= limit, "declared " + std::to_string(declared) + " Workgroup bytes exceeds limit " + std::to_string(limit));
    require(result.workgroupMemoryDwords == (limit < 68u ? 18u : 0u), "incorrect device-memory LDS stride at limit " + std::to_string(limit));
    if (limit >= 68u) require(declared != 0u, "in-budget LDS unexpectedly lost its Workgroup allocation");
    const auto widths = compareExchangeWidths(result.spirv.Words());
    const bool native = int64Atomics && limit < 68u;
    require(widths.contains(64u) == native, native ? "device-memory LDS did not use a 64-bit compare exchange" : "a 64-bit compare exchange appeared without device-memory LDS and shaderBufferInt64Atomics");
    require(widths.contains(32u) != native, native ? "device-memory LDS with shaderBufferInt64Atomics kept the workgroup lock" : "the 64-bit LDS atomic lost its workgroup lock");
    require(result.bdaAbiVersion == ShaderRecompiler::BdaAbi::Version, "a 64-bit LDS atomic did not get the fault buffer for a misaligned address at limit " + std::to_string(limit));
}

void verifyNarrowReadFirstLaneBudget() {
    static constexpr std::array<std::uint32_t, 8> code{
        0x7e020200u, 0xd8340000u, 0x00000100u, 0x7e100501u,
        0x7e040208u, 0xd8340000u, 0x00000200u, 0xbf810000u
    };
    static constexpr std::array<std::uint32_t, 4> capabilities{
        spv::CapabilityShader, spv::CapabilityGroupNonUniform,
        spv::CapabilityGroupNonUniformBallot, spv::CapabilityGroupNonUniformShuffle};
    constexpr std::uint32_t threads = 128u;
    constexpr std::uint32_t ldsDwords = 8064u;
    constexpr std::uint32_t reservedDwords = 1u;
    for (const std::uint32_t waveSize : {32u, 64u}) {
        const std::string name = "wave" + std::to_string(waveSize) + "_readfirstlane_exchange";
        const std::string what = "narrow readfirstlane budget wave" + std::to_string(waveSize) + ": ";
        const std::uint32_t exchangeDwords = threads + threads / waveSize;
        const std::uint32_t combinedBoundary = (ldsDwords + exchangeDwords + reservedDwords) * 4u;
        const auto compile = [&](std::uint32_t limit) {
            RecompileRequest request{};
            request.shader = {ShaderStage::Compute, 0x21000u, code, 0, {}};
            request.context.waveSize = waveSize;
            request.context.compute = ShaderComputeStageInfo{{threads, 1u, 1u}, ldsDwords, {false, false, false}, false, 1u};
            request.target.vulkanVersion = 0x00403000u;
            request.target.spirvVersion = 0x00010600u;
            request.target.subgroupSize = 8u;
            request.target.supportedCapabilities = capabilities;
            request.target.maxWorkgroupSize = {1024u, 1024u, 64u};
            request.target.maxWorkgroupInvocations = 1024u;
            request.target.maxWorkgroupSharedMemoryBytes = limit;
            request.layout = {0, 0, 0, 128};
            request.useCache = false;
            return Recompile(request);
        };
        const auto fits = compile(combinedBoundary);
        require(fits.workgroupMemoryDwords == 0u, what + "guest LDS left Workgroup memory at the combined boundary");
        require(workgroupBytes(fits.spirv.Words()) <= combinedBoundary, what + "combined-boundary module exceeds its Workgroup limit");
        require(namedWorkgroupBytes(fits.spirv.Words(), name) == exchangeDwords * 4u, what + "combined-boundary module lost the exchange");
        const auto spills = compile(32768u);
        require(spills.workgroupMemoryDwords == ((ldsDwords + 2u) & ~1u), what + "guest LDS did not move to device memory when the exchange would exceed 32 KiB");
        require(workgroupBytes(spills.spirv.Words()) <= 32768u, what + "32 KiB module still exceeds its Workgroup limit");
        require(namedWorkgroupBytes(spills.spirv.Words(), name) == exchangeDwords * 4u, what + "spilled module lost the exchange");
    }

    ShaderWorkgroupInputInfo derivativeWorkgroup{};
    derivativeWorkgroup.threadsNum[0] = 128u;
    derivativeWorkgroup.threadsNum[1] = 0u;
    derivativeWorkgroup.threadsNum[2] = 1u;
    const auto derivativeSize = WorkgroupLocalSize(derivativeWorkgroup, true, false, 1u);
    require(derivativeSize == std::array<std::uint32_t, 3>{128u, 2u, 1u}, "narrow readfirstlane budget: derivative defaults do not match the emitter's effective local size");
    const std::uint32_t derivativeThreads = derivativeSize[0] * derivativeSize[1] * derivativeSize[2];
    const std::uint32_t derivativeExchangeDwords = derivativeThreads + (derivativeThreads + 31u) / 32u;
    constexpr std::uint32_t derivativeLdsDwords = 31744u / 4u;
    require((derivativeLdsDwords + (128u + 4u) + reservedDwords) * 4u <= 32768u, "narrow readfirstlane budget: derivative boundary no longer distinguishes the raw thread count");
    require((derivativeLdsDwords + derivativeExchangeDwords + reservedDwords) * 4u > 32768u, "narrow readfirstlane budget: derivative-expanded exchange unexpectedly fits in 32 KiB");
}


void verifyOrderedLdsScratchBudget() {
    static constexpr std::array<std::uint32_t, 7> orderedCode{
        0x7e040280u, 0x7e100280u, 0x7e120280u, 0xd9f80000u, 0x04000802u, 0xbf8cc07fu, 0xbf810000u
    };
    static constexpr std::array<std::uint32_t, 7> plainCode{
        0x7e040280u, 0x7e100280u, 0x7e120280u, 0xd9d80000u, 0x04000002u, 0xbf8cc07fu, 0xbf810000u
    };
    static constexpr std::array<std::uint32_t, 4> capabilities{
        spv::CapabilityShader, spv::CapabilityGroupNonUniform,
        spv::CapabilityGroupNonUniformBallot, spv::CapabilityGroupNonUniformShuffle};
    constexpr std::uint32_t threads = 1024u;
    constexpr std::uint32_t ldsDwords = 8191u;
    constexpr std::uint32_t scratchDwords = 16u;
    constexpr std::uint32_t combinedBoundary = (ldsDwords + scratchDwords + 1u) * 4u;
    const auto compile = [&](std::span<const std::uint32_t> code, std::uint32_t limit) {
        RecompileRequest request{};
        request.shader = {ShaderStage::Compute, 0x22000u, code, 0, {}};
        request.context.waveSize = 64u;
        request.context.compute = ShaderComputeStageInfo{{threads, 1u, 1u}, ldsDwords, {false, false, false}, false, 1u};
        request.target.vulkanVersion = 0x00403000u;
        request.target.spirvVersion = 0x00010600u;
        request.target.subgroupSize = 64u;
        request.target.supportedCapabilities = capabilities;
        request.target.maxWorkgroupSize = {1024u, 1024u, 64u};
        request.target.maxWorkgroupInvocations = 1024u;
        request.target.maxWorkgroupSharedMemoryBytes = limit;
        request.layout = {0, 0, 0, 128};
        request.useCache = false;
        return Recompile(request);
    };
    const auto ordered = compile(orderedCode, 32768u);
    require(ordered.workgroupMemoryDwords == ((ldsDwords + 2u) & ~1u), "ordered LDS scratch budget: guest LDS did not move to device memory when the scratch would exceed 32 KiB");
    require(workgroupBytes(ordered.spirv.Words()) <= 32768u, "ordered LDS scratch budget: 32 KiB module exceeds its Workgroup limit");
    require(namedWorkgroupBytes(ordered.spirv.Words(), "condxchg_order") == scratchDwords * 4u, "ordered LDS scratch budget: spilled module has the wrong scratch size");
    const auto plain = compile(plainCode, 32768u);
    require(plain.workgroupMemoryDwords == 0u, "ordered LDS scratch budget: shader without the ordered exchange left Workgroup memory");
    require(workgroupBytes(plain.spirv.Words()) <= 32768u, "ordered LDS scratch budget: plain 32 KiB module exceeds its Workgroup limit");
    const auto fits = compile(orderedCode, combinedBoundary);
    require(fits.workgroupMemoryDwords == 0u, "ordered LDS scratch budget: guest LDS left Workgroup memory at the combined boundary");
    require(workgroupBytes(fits.spirv.Words()) <= combinedBoundary, "ordered LDS scratch budget: combined-boundary module exceeds its Workgroup limit");
    require(namedWorkgroupBytes(fits.spirv.Words(), "condxchg_order") == scratchDwords * 4u, "ordered LDS scratch budget: combined-boundary module lost the ordered scratch");
}

alignas(256) std::array<std::uint8_t, 32768> Texture{};

void verifySpecializedImageWithoutBuffers() {
    alignas(256) static constexpr std::array<std::uint32_t, 18> code{
        0x7e020280u, 0x7e080218u, 0x343c0885u, 0x4a3c3d00u, 0x34063c84u, 0x2c3e3c87u, 0x363c3cffu, 0x0000007fu,
        0x7e140280u, 0x7e160280u, 0x7e180280u, 0x7e1a0280u, 0xf0001f08u, 0x00010a1eu,
        0xbf8c3f70u, 0xd8340000u, 0x00000a01u, 0xbf810000u
    };
    static constexpr std::array<std::uint32_t, 4> capabilities{spv::CapabilityShader, spv::CapabilityGroupNonUniform, spv::CapabilityGroupNonUniformBallot, spv::CapabilityGroupNonUniformShuffle};
    const auto textureAddress = reinterpret_cast<std::uintptr_t>(Texture.data());
    std::array<std::uint32_t, 12> userData{};
    userData[4] = static_cast<std::uint32_t>(textureAddress >> 8u);
    userData[5] = static_cast<std::uint32_t>((textureAddress >> 40u) & 0xffu) | (6u << 20u) | (3u << 30u);
    userData[6] = 31u | (127u << 14u);
    userData[7] = 0x24cu | (9u << 28u);
    const std::array<MemoryRegion, 1> memory{{{reinterpret_cast<std::uintptr_t>(code.data()), std::as_bytes(std::span(code))}}};
    RecompileRequest request{};
    request.shader = {ShaderStage::Compute, reinterpret_cast<std::uintptr_t>(code.data()), code, 0, {}};
    request.context.waveSize = 32u;
    request.context.userData = userData;
    request.context.compute = ShaderComputeStageInfo{{32u, 1u, 1u}, 16u, {true, false, false}, false, 1u};
    request.context.memory = memory;
    request.target.vulkanVersion = 0x00403000u;
    request.target.spirvVersion = 0x00010600u;
    request.target.subgroupSize = 32;
    request.target.supportedCapabilities = capabilities;
    request.target.maxWorkgroupSize = {1024u, 1024u, 64u};
    request.target.maxWorkgroupInvocations = 1024;
    request.target.maxWorkgroupSharedMemoryBytes = 64u;
    request.layout = {0, 0, 0, 128};
    request.useCache = false;
    const auto result = Recompile(request);
    require(!result.spirv.empty(), "image program with device-memory LDS did not compile");
    require(result.workgroupMemoryDwords == 18u, "image program did not place its LDS in device memory");
    require(result.specializationId != 0u, "image program was not specialized");
}

}

int main() {
    unsigned failures = 0;
    try {
        verifyNarrowReadFirstLaneBudget();
        std::cout << "LDS lock budget: narrow readfirstlane exchange passed\n";
    } catch (const std::exception& error) {
        ++failures;
        const std::string message(error.what());
        std::cerr << "LDS lock budget: narrow readfirstlane exchange: " << message.substr(0, message.find("RecompileRequest:")) << '\n';
    }
    try {
        verifyOrderedLdsScratchBudget();
        std::cout << "LDS lock budget: ordered LDS scratch passed\n";
    } catch (const std::exception& error) {
        ++failures;
        const std::string message(error.what());
        std::cerr << "LDS lock budget: ordered LDS scratch: " << message.substr(0, message.find("RecompileRequest:")) << '\n';
    }
    try {
        verifySpecializedImageWithoutBuffers();
        std::cout << "LDS lock budget: specialized image program without buffers passed\n";
    } catch (const std::exception& error) {
        ++failures;
        const std::string message(error.what());
        std::cerr << "LDS lock budget: specialized image program without buffers: " << message.substr(0, message.find("RecompileRequest:")) << '\n';
    }
    for (const auto waveSize : {32u, 64u}) {
        for (const auto limit : {64u, 68u, 72u}) {
            for (const bool int64Atomics : {false, true}) {
                const auto name = "wave" + std::to_string(waveSize) + " limit" + std::to_string(limit) + (int64Atomics ? " int64 atomics" : "");
                try {
                    verify(waveSize, limit, int64Atomics);
                    std::cout << "LDS lock budget: " << name << " passed\n";
                } catch (const std::exception& error) {
                    ++failures;
                    const std::string message(error.what());
                    std::cerr << "LDS lock budget: " << name << ": " << message.substr(0, message.find("RecompileRequest:")) << '\n';
                }
            }
        }
    }
    if (failures != 0) return 1;
    std::cout << "LDS lock budget tests passed\n";
    return 0;
}
