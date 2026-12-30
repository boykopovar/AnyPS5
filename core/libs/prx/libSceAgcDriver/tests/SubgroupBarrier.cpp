#include "BdaAbi.hpp"
#include "prx/libSceAgcDriver/Execution/include/SubgroupBarrier.hpp"
#include "Recompiler.hpp"
#include <spirv/unified1/spirv.hpp>
#include <array>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <exception>
#include <span>
#include <stdexcept>
#include <string>
#include <string_view>
#include <unordered_map>
#include <utility>

namespace {

struct Case {
    VkDriverId driver;
    std::uint32_t driverVersion;
    bool controlBarrier;
    bool workgroupFence;
};

constexpr std::uint32_t NvidiaVersion(std::uint32_t major, std::uint32_t minor) {
    return major << 22u | minor << 14u;
}

constexpr Case Cases[]{
    {VK_DRIVER_ID_AMD_PROPRIETARY, 0u, false, false},
    {VK_DRIVER_ID_AMD_PROPRIETARY, 0xffffffffu, false, false},
    {VK_DRIVER_ID_AMD_OPEN_SOURCE, 0u, true, true},
    {VK_DRIVER_ID_MESA_RADV, 0u, true, true},
    {VK_DRIVER_ID_NVIDIA_PROPRIETARY, NvidiaVersion(560, 94), false, true},
    {VK_DRIVER_ID_NVIDIA_PROPRIETARY, NvidiaVersion(572, 16), false, true},
    {VK_DRIVER_ID_NVIDIA_PROPRIETARY, NvidiaVersion(580, 178), false, true},
    {VK_DRIVER_ID_NVIDIA_PROPRIETARY, NvidiaVersion(596, 0) - 1u, false, true},
    {VK_DRIVER_ID_NVIDIA_PROPRIETARY, NvidiaVersion(596, 0), true, true},
    {VK_DRIVER_ID_NVIDIA_PROPRIETARY, NvidiaVersion(596, 36), true, true},
    {VK_DRIVER_ID_NVIDIA_PROPRIETARY, NvidiaVersion(610, 88), true, true},
    {VK_DRIVER_ID_NVIDIA_PROPRIETARY, NvidiaVersion(617, 42), true, true},
    {VK_DRIVER_ID_MESA_NVK, VK_MAKE_API_VERSION(0, 25, 2, 0), true, true},
    {VK_DRIVER_ID_INTEL_PROPRIETARY_WINDOWS, 0u, true, true},
    {VK_DRIVER_ID_INTEL_OPEN_SOURCE_MESA, 0u, true, true},
    {VK_DRIVER_ID_MESA_LLVMPIPE, 0u, true, true},
    {VK_DRIVER_ID_MOLTENVK, 0u, false, true},
};

constexpr std::array<std::uint32_t, 19> BranchedLdsStep{
    0x34040082u, 0x4a020081u, 0xd8340000u, 0x00000102u, 0xbf8cc07fu, 0xbf8a0000u, 0x7da800ffu, 0x00000080u,
    0xbf880006u, 0xd8d80200u, 0x03000002u, 0xbf8cc07fu, 0x4a020701u, 0xd8340000u, 0x00000102u, 0xbefe03c1u,
    0xbf8cc07fu, 0xbf8a0000u, 0xbf810000u,
};

constexpr std::array<std::uint32_t, 5> LdsHalfStore{0x34040082u, 0xd87c0400u, 0x00000102u, 0xbf8cc07fu, 0xbf810000u};
constexpr std::array<std::uint32_t, 5> LdsAtomicAdd{0x34040082u, 0xd8000400u, 0x00000102u, 0xbf8cc07fu, 0xbf810000u};
constexpr std::array<std::uint32_t, 5> LdsAtomicMax{0x34040082u, 0xd84c0400u, 0x00000102u, 0xbf8cc07fu, 0xbf810000u};
constexpr std::array<std::uint32_t, 8> BufferAtomicAdd{0x34040082u, 0x7e020281u, 0xe0c85000u, 0x80000102u, 0xbf8c3f70u, 0xe0701000u, 0x80000102u, 0xbf810000u};
constexpr std::array<std::uint32_t, 7> CoherentBufferLoad{0x34040082u, 0xe0305000u, 0x80000102u, 0xbf8c3f70u, 0xe0701000u, 0x80000102u, 0xbf810000u};
constexpr std::array<std::uint32_t, 12> CoherentBufferLoadLoop{0x34040082u, 0xbe940384u, 0xe0305000u, 0x80000102u, 0xbf8c3f70u, 0x80948114u, 0xbf078014u, 0xbf85fffau, 0xe0701000u, 0x80000102u, 0xbf810000u, 0xbf9f0000u};
constexpr std::array<std::uint32_t, 16> CoherentFormatLoadBeforeLoop{0x34040082u, 0xe0005000u, 0x80000302u, 0xbf8c3f70u, 0xbe940384u, 0xe0005000u, 0x80000102u, 0xbf8c3f70u, 0x80948114u, 0xbf078014u, 0xbf85fffau, 0xe0701000u, 0x80000102u, 0xe0701004u, 0x80000302u, 0xbf810000u};
constexpr std::array<std::uint32_t, 16> CoherentFormatLoadAfterLoop{0x34040082u, 0xbe940384u, 0xe0005000u, 0x80000102u, 0xbf8c3f70u, 0x80948114u, 0xbf078014u, 0xbf85fffau, 0xe0005000u, 0x80000302u, 0xbf8c3f70u, 0xe0701000u, 0x80000102u, 0xe0701004u, 0x80000302u, 0xbf810000u};
constexpr std::array<std::uint32_t, 8> BufferAtomicFMin{0x34040082u, 0x7e020300u, 0xe0fc5000u, 0x80000102u, 0xbf8c3f70u, 0xe0701000u, 0x80000102u, 0xbf810000u};

struct Barriers {
    std::uint32_t subgroupControl = 0;
    std::uint32_t subgroupMemory = 0;
};

void require(bool condition, const std::string& message) {
    if (!condition) throw std::runtime_error(message);
}

struct MemoryBarriers {
    std::uint32_t workgroup = 0;
    std::uint32_t device = 0;
};

ShaderRecompiler::RecompileResult recompileProgram(std::span<const std::uint32_t> code, std::uint32_t threads, bool waveLdsMemoryBarriers, bool deviceScopeLdsMemoryBarriers, bool deviceAtomicWorkgroupMemoryBarriers = false, std::span<const std::uint32_t> userData = {}, ShaderRecompiler::ShaderStage stage = ShaderRecompiler::ShaderStage::Compute, bool coherentLoopLoadBarriers = false) {
    using namespace ShaderRecompiler;
    const std::array<std::uint32_t, 5> capabilities{spv::CapabilityShader, spv::CapabilityInt64, spv::CapabilityGroupNonUniform, spv::CapabilityPhysicalStorageBufferAddresses, spv::CapabilityStorageBuffer8BitAccess};
    const std::array<std::string_view, 3> extensions{"SPV_KHR_storage_buffer_storage_class", "SPV_KHR_physical_storage_buffer", "SPV_KHR_8bit_storage"};
    RecompileRequest request{};
    request.shader = {stage, 0x20000u, code, 0, {}};
    request.context.waveSize = 32;
    request.context.userData = userData;
    if (stage == ShaderStage::Compute) request.context.compute = ShaderComputeStageInfo{{threads, 1u, 1u}, 512u, {false, false, false}, false, 1u};
    else request.context.pixel = ShaderPixelStageInfo{};
    request.target.vulkanVersion = 0x00403000u;
    request.target.spirvVersion = 0x00010600u;
    request.target.subgroupSize = 32;
    request.target.bdaAbiVersion = ShaderRecompiler::BdaAbi::Version;
    request.target.supportedCapabilities = capabilities;
    request.target.supportedExtensions = extensions;
    request.target.maxWorkgroupSize = {1024u, 1024u, 64u};
    request.target.maxWorkgroupInvocations = 1024;
    request.target.maxWorkgroupSharedMemoryBytes = 49152;
    request.target.waveLdsMemoryBarriers = waveLdsMemoryBarriers;
    request.target.deviceScopeLdsMemoryBarriers = deviceScopeLdsMemoryBarriers;
    request.target.deviceAtomicWorkgroupMemoryBarriers = deviceAtomicWorkgroupMemoryBarriers;
    request.target.coherentLoopLoadBarriers = coherentLoopLoadBarriers;
    request.layout = {0, 0, 0, 128};
    request.useCache = false;
    return Recompile(request);
}

std::unordered_map<std::uint32_t, std::uint32_t> constantsOf(std::span<const std::uint32_t> words) {
    std::unordered_map<std::uint32_t, std::uint32_t> constants;
    for (std::size_t at = 5; at < words.size() && (words[at] >> 16u) != 0; at += words[at] >> 16u) {
        if (static_cast<spv::Op>(words[at] & 0xffffu) == spv::OpConstant && (words[at] >> 16u) == 4u) constants[words[at + 2]] = words[at + 3];
    }
    return constants;
}

MemoryBarriers memoryBarriers(std::span<const std::uint32_t> code, bool deviceScopeLdsMemoryBarriers) {
    const auto result = recompileProgram(code, 128, false, deviceScopeLdsMemoryBarriers);
    const auto& words = result.spirv.Words();
    const auto constants = constantsOf(words);
    MemoryBarriers barriers;
    for (std::size_t at = 5; at < words.size() && (words[at] >> 16u) != 0; at += words[at] >> 16u) {
        if (static_cast<spv::Op>(words[at] & 0xffffu) != spv::OpMemoryBarrier) continue;
        const auto scope = constants.find(words[at + 1]);
        require(scope != constants.end(), "a memory barrier scope is not a 32-bit constant");
        if (scope->second == spv::ScopeWorkgroup) ++barriers.workgroup;
        if (scope->second == spv::ScopeDevice) ++barriers.device;
    }
    return barriers;
}

Barriers recompile(std::uint32_t threads, bool waveLdsMemoryBarriers) {
    const auto result = recompileProgram(BranchedLdsStep, threads, waveLdsMemoryBarriers, false);
    const auto& words = result.spirv.Words();
    const auto constants = constantsOf(words);
    Barriers barriers;
    for (std::size_t at = 5; at < words.size() && (words[at] >> 16u) != 0; at += words[at] >> 16u) {
        const auto op = static_cast<spv::Op>(words[at] & 0xffffu);
        if (op != spv::OpControlBarrier && op != spv::OpMemoryBarrier) continue;
        const auto scope = constants.find(words[at + 1]);
        require(scope != constants.end(), "a barrier scope is not a 32-bit constant");
        if (scope->second != spv::ScopeSubgroup) continue;
        if (op == spv::OpControlBarrier) ++barriers.subgroupControl;
        else ++barriers.subgroupMemory;
    }
    return barriers;
}

void verifyDriverQuirk() {
    for (const auto& item : Cases) {
        require(AgcDriver::SubgroupControlBarrierUsable(item.driver, item.driverVersion) == item.controlBarrier, "driver " + std::to_string(static_cast<int>(item.driver)) + " version " + std::to_string(item.driverVersion) + ": expected subgroup control barriers to be " + (item.controlBarrier ? "usable" : "unusable"));
        require(AgcDriver::WorkgroupScopeFenceUsable(item.driver) == item.workgroupFence, "driver " + std::to_string(static_cast<int>(item.driver)) + ": expected workgroup-scope fences to be " + (item.workgroupFence ? "usable" : "unusable"));
    }
}

void verifyLdsMemoryBarrierScope() {
    const std::array<std::pair<const char*, std::span<const std::uint32_t>>, 3> programs{{{"ds_write_b16", LdsHalfStore}, {"ds_add_u32", LdsAtomicAdd}, {"ds_max_f32", LdsAtomicMax}}};
    for (const auto& [name, code] : programs) {
        const auto workgroup = memoryBarriers(code, false);
        require(workgroup.workgroup == 1 && workgroup.device == 0, std::string(name) + " did not order its LDS update with one workgroup-scope OpMemoryBarrier");
        const auto device = memoryBarriers(code, true);
        require(device.workgroup == 0 && device.device == 1, std::string(name) + " with device-scope LDS memory barriers did not order its LDS update with one device-scope OpMemoryBarrier");
    }
}

void verifyEmittedBarriers() {
    const auto control = recompile(256, false);
    require(control.subgroupControl != 0 && control.subgroupMemory == 0, "a wave32 program in a workgroup of eight waves did not order its LDS accesses with subgroup-scope OpControlBarrier only");
    const auto memory = recompile(256, true);
    require(memory.subgroupControl == 0 && memory.subgroupMemory != 0, "with wave LDS memory barriers, a wave32 program in a workgroup of eight waves did not order its LDS accesses with subgroup-scope OpMemoryBarrier only");
    const auto single = recompile(32, true);
    require(single.subgroupControl == 0 && single.subgroupMemory == 0, "with wave LDS memory barriers, a single-wave workgroup did not keep workgroup-scope barriers");
}

void verifyLdsLockFenceDrivers() {
    for (const auto& item : Cases) {
        require(AgcDriver::LdsLockFencesRequired(item.driver) == (item.driver == VK_DRIVER_ID_MOLTENVK), "driver " + std::to_string(static_cast<int>(item.driver)) + ": expected LDS lock fences only on MoltenVK");
        require(AgcDriver::LdsAtomicLaneOrderRequired(item.driver) == (item.driver == VK_DRIVER_ID_MOLTENVK), "driver " + std::to_string(static_cast<int>(item.driver)) + ": expected lane-ordered LDS atomic returns only on MoltenVK");
        require(!AgcDriver::DeviceAtomicWorkgroupMemoryBarriersRequired(item.driver, "26.12.1 (LLPC)"), "driver " + std::to_string(static_cast<int>(item.driver)) + ": expected no workgroup-memory device atomic barriers with the LLPC compiler");
        require(AgcDriver::DeviceAtomicWorkgroupMemoryBarriersRequired(item.driver, "26.12.1 (AMD proprietary shader compiler)") == (item.driver == VK_DRIVER_ID_AMD_PROPRIETARY), "driver " + std::to_string(static_cast<int>(item.driver)) + ": expected workgroup-memory device atomic barriers only on AMD proprietary");
    }
}

struct DeviceBarriers {
    std::uint32_t uniform = 0;
    std::uint32_t workgroup = 0;
    std::uint32_t otherScope = 0;
    std::uint32_t otherSemantics = 0;
    std::uint32_t guestWritesBeforeWorkgroup = 0;
    std::uint32_t guestWritesAfterWorkgroup = 0;
};

DeviceBarriers deviceBarriers(std::span<const std::uint32_t> code, bool workgroupSemantics, std::span<const std::uint32_t> userData, ShaderRecompiler::ShaderStage stage = ShaderRecompiler::ShaderStage::Compute) {
    const auto result = recompileProgram(code, 64, false, false, workgroupSemantics, userData, stage);
    const auto& words = result.spirv.Words();
    const auto constants = constantsOf(words);
    DeviceBarriers barriers;
    std::uint32_t voidType = 0;
    std::uint32_t functionWrites = 0;
    bool workgroupSeen = false;
    for (std::size_t at = 5; at < words.size() && (words[at] >> 16u) != 0; at += words[at] >> 16u) {
        const auto op = static_cast<spv::Op>(words[at] & 0xffffu);
        if (op == spv::OpTypeVoid) voidType = words[at + 1];
        if (op == spv::OpFunction) {
            functionWrites = 0;
            workgroupSeen = false;
        }
        const bool alignedStore = op == spv::OpStore && (words[at] >> 16u) > 3u && (words[at + 3] & spv::MemoryAccessAlignedMask) != 0;
        const bool voidCall = op == spv::OpFunctionCall && words[at + 1] == voidType;
        if (alignedStore || voidCall) {
            if (workgroupSeen) ++barriers.guestWritesAfterWorkgroup;
            else ++functionWrites;
        }
        if (op != spv::OpMemoryBarrier) continue;
        const auto scope = constants.find(words[at + 1]);
        const auto semantics = constants.find(words[at + 2]);
        require(scope != constants.end() && semantics != constants.end(), "device barrier operands are not 32-bit constants");
        if (scope->second != spv::ScopeDevice) {
            ++barriers.otherScope;
            continue;
        }
        if (semantics->second == (spv::MemorySemanticsAcquireReleaseMask | spv::MemorySemanticsUniformMemoryMask)) ++barriers.uniform;
        else if (semantics->second == (spv::MemorySemanticsAcquireReleaseMask | spv::MemorySemanticsWorkgroupMemoryMask)) {
            ++barriers.workgroup;
            barriers.guestWritesBeforeWorkgroup += functionWrites;
            functionWrites = 0;
            workgroupSeen = true;
        } else ++barriers.otherSemantics;
    }
    return barriers;
}

void verifyDeviceAtomicMemoryBarrierSemantics() {
    const std::array<std::uint32_t, 4> descriptor{0x1000u, 0u, 256u, 0x31016facu};
    const std::array<std::pair<const char*, std::span<const std::uint32_t>>, 2> programs{{{"buffer_atomic_add", BufferAtomicAdd}, {"buffer_atomic_fmin", BufferAtomicFMin}}};
    for (const auto& [name, code] : programs) {
        const auto uniform = deviceBarriers(code, false, descriptor);
        require(uniform.otherScope == 0, "device atomic barrier did not use device scope");
        require(uniform.uniform == 1 && uniform.workgroup == 0, std::string(name) + " did not emit UniformMemory barrier by default");
        const auto workgroup = deviceBarriers(code, true, descriptor);
        require(workgroup.otherScope == 0, "device atomic barrier did not use device scope");
        require(workgroup.uniform == 0 && workgroup.workgroup == 1, std::string(name) + " with workgroup-memory barrier flag did not emit WorkgroupMemory barrier");
    }
}

bool onlyWorkgroupBarriers(const DeviceBarriers& barriers, std::uint32_t count, std::uint32_t ldsBarriers) {
    return barriers.workgroup == count && barriers.uniform == 0 && barriers.otherScope == ldsBarriers && barriers.otherSemantics == 0;
}

void verifyAddressStoreBarriers() {
    const std::array<std::uint32_t, 10> userData{0x1000u, 0u, 256u, 0x31016facu, 0x1000u, 0u, 0u, 0u, 0x1000u, 0u};
    struct Store {
        const char* name;
        std::uint32_t instruction;
        std::uint32_t operands;
        std::uint32_t ldsBarriers;
    };
    const std::array<Store, 8> stores{{
        {"global_store_byte", 0xdc608000u, 0x00040401u, 0u},
        {"global_store_dword", 0xdc708000u, 0x00040401u, 0u},
        {"global_store_dwordx2", 0xdc748000u, 0x00040401u, 0u},
        {"flat_store_dword", 0xdc700000u, 0x007d0406u, 4u},
        {"flat_store_dwordx2", 0xdc740000u, 0x007d0406u, 8u},
        {"buffer_store_dword over the whole window", 0xe0701000u, 0x80020401u, 0u},
        {"buffer_store_dwordx4 over the whole window", 0xe0781000u, 0x80020401u, 0u},
        {"buffer_store_format_x over the whole window", 0xe0101000u, 0x80020401u, 0u},
    }};
    for (const auto& store : stores) {
        const std::array<std::uint32_t, 10> bound{0xbe8a03c1u, 0xbe8b03ffu, 0x31016facu, 0x34020082u, 0xe0301000u, 0x80000401u, 0xbf8c0000u, store.instruction, store.operands, 0xbf810000u};
        const auto none = deviceBarriers(bound, false, userData);
        require(onlyWorkgroupBarriers(none, 0, store.ldsBarriers), std::string(store.name) + " emitted a memory barrier by default");
        const auto workgroup = deviceBarriers(bound, true, userData);
        require(onlyWorkgroupBarriers(workgroup, 1, store.ldsBarriers), std::string(store.name) + " with workgroup-memory barrier flag did not emit exactly one WorkgroupMemory barrier");
        require(workgroup.guestWritesBeforeWorkgroup != 0 && workgroup.guestWritesAfterWorkgroup == 0, std::string(store.name) + " did not emit its memory barrier after its last guest write");
        const auto pixel = deviceBarriers(bound, true, userData, ShaderRecompiler::ShaderStage::Fragment);
        require(onlyWorkgroupBarriers(pixel, 0, 0), std::string(store.name) + " emitted a memory barrier in a pixel shader");
        const std::array<std::uint32_t, 7> unbound{0xbe8a03c1u, 0xbe8b03ffu, 0x31016facu, 0x34020082u, store.instruction, store.operands, 0xbf810000u};
        const auto alone = deviceBarriers(unbound, true, userData);
        require(onlyWorkgroupBarriers(alone, 0, store.ldsBarriers), std::string(store.name) + " emitted a memory barrier in a program without bound buffers");
    }
}

void verifyCoherentLoads() {
    for (const auto& item : Cases) {
        require(AgcDriver::CoherentLoopLoadBarriersRequired(item.driver) == (item.driver == VK_DRIVER_ID_AMD_PROPRIETARY), "driver " + std::to_string(static_cast<int>(item.driver)) + ": expected barriers before coherent loads in loops only on AMD's proprietary driver");
    }
    if (std::getenv("APS5_COHERENT_ATOMIC_LOADS") != nullptr) return;
    const std::array<std::uint32_t, 4> descriptor{0x1000u, 0u, 256u, 0x31016facu};
    const auto inspect = [&](std::span<const std::uint32_t> code, bool barriers) {
        const auto result = recompileProgram(code, 64, false, false, false, descriptor, ShaderRecompiler::ShaderStage::Compute, barriers);
        const auto& words = result.spirv.Words();
        const auto constants = constantsOf(words);
        std::pair<std::uint32_t, std::uint32_t> loads{};
        bool afterBarrier = false;
        for (std::size_t at = 5; at < words.size() && (words[at] >> 16u) != 0; at += words[at] >> 16u) {
            const auto op = static_cast<spv::Op>(words[at] & 0xffffu);
            require(op != spv::OpAtomicLoad, "a glc buffer load is an atomic load without APS5_COHERENT_ATOMIC_LOADS");
            if (op == spv::OpLoad && (words[at] >> 16u) > 4u && (words[at + 4] & spv::MemoryAccessVolatileMask) != 0u) ++(afterBarrier ? loads.first : loads.second);
            afterBarrier = op == spv::OpMemoryBarrier;
            if (afterBarrier) require(constants.at(words[at + 1]) == spv::ScopeDevice && constants.at(words[at + 2]) == (static_cast<std::uint32_t>(spv::MemorySemanticsAcquireReleaseMask) | static_cast<std::uint32_t>(spv::MemorySemanticsWorkgroupMemoryMask)), "the barrier before a coherent load is not a device-scope acquire-release barrier over workgroup memory");
        }
        return loads;
    };
    for (const bool barriers : {false, true}) {
        const auto straight = inspect(CoherentBufferLoad, barriers);
        require(straight.first == 0u && straight.second != 0u, "a glc buffer load outside a loop has a barrier");
        const auto loop = inspect(CoherentBufferLoadLoop, barriers);
        require((loop.first != 0u) == barriers && (loop.second != 0u) == !barriers, barriers ? "a glc buffer load in a loop has no barrier before it" : "a glc buffer load in a loop has a barrier the target does not ask for");
        const std::array<std::pair<const char*, std::span<const std::uint32_t>>, 2> shared{{{"before", CoherentFormatLoadBeforeLoop}, {"after", CoherentFormatLoadAfterLoop}}};
        for (const auto& [order, code] : shared) {
            const auto formatted = inspect(code, barriers);
            require(formatted.second != 0u && formatted.first == (barriers ? formatted.second : 0u), std::string("glc formatted loads of one buffer in a loop and ") + order + " it: " + std::to_string(formatted.first) + " loads with a barrier and " + std::to_string(formatted.second) + " without");
        }
    }
}

}

int main() {
    try {
        verifyDriverQuirk();
        verifyLdsLockFenceDrivers();
        verifyEmittedBarriers();
        verifyLdsMemoryBarrierScope();
        verifyDeviceAtomicMemoryBarrierSemantics();
        verifyAddressStoreBarriers();
        verifyCoherentLoads();
        std::puts("subgroup barrier tests passed");
        return 0;
    } catch (const std::exception& error) {
        std::fprintf(stderr, "%s\n", error.what());
        return 1;
    }
}
