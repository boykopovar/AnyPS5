#include "BdaAbi.hpp"
#include "Recompiler.hpp"
#include <spirv/unified1/spirv.hpp>
#include <array>
#include <cstdint>
#include <cstdio>
#include <exception>
#include <functional>
#include <span>
#include <stdexcept>
#include <string>
#include <string_view>
#include <unordered_map>
#include <vector>

namespace {

using namespace ShaderRecompiler;

const std::uint32_t OrderMask = spv::MemorySemanticsAcquireMask | spv::MemorySemanticsReleaseMask | spv::MemorySemanticsAcquireReleaseMask | spv::MemorySemanticsSequentiallyConsistentMask;
const std::uint32_t LockFenceSemantics = spv::MemorySemanticsAcquireReleaseMask | spv::MemorySemanticsUniformMemoryMask | spv::MemorySemanticsImageMemoryMask;
constexpr std::uint32_t WorkgroupMemoryBytes = 32768u;
constexpr std::uint32_t SmallLdsDwords = 512u;
constexpr std::uint32_t FullLdsDwords = 8192u;
constexpr std::uint32_t OversizedLdsDwords = 16384u;
constexpr std::uint32_t Format16Uint = 11u;
constexpr std::uint32_t LockFences = 2u;
constexpr std::uint32_t ScratchReleaseFences = 2u;

struct Program {
    const char* name;
    std::vector<std::uint32_t> code;
    std::uint32_t waveSize = 32u;
    std::uint32_t subgroupSize = 32u;
    std::uint32_t ldsDwords = 0u;
    std::uint32_t scratchDwords = 0u;
    std::uint32_t fences = 0u;
    bool ordersAtomics = false;
    ShaderStage stage = ShaderStage::Compute;
};

const std::vector<Program>& Programs() {
    static const std::vector<Program> programs{
        {"image_atomic_add on 16_UINT", {0x7e100280u, 0x7e120280u, 0x7e140300u, 0xf0442108u, 0x00020a08u, 0xbf8c3f70u, 0xbf810000u}, 32u, 32u, 0u, 0u, LockFences},
        {"image_atomic_add on 16_UINT in a pixel program", {0x7e100280u, 0x7e120280u, 0x7e140300u, 0xf0442108u, 0x00020a08u, 0xbf8c3f70u, 0xbf810000u}, 32u, 32u, 0u, 0u, LockFences, false, ShaderStage::Fragment},
        {"buffer_atomic_smax_x2", {0x34040083u, 0x7e060281u, 0x7e080280u, 0xe15c5000u, 0x80000302u, 0xbf8c3f70u, 0xbf810000u}, 32u, 32u, 0u, 0u, LockFences},
        {"ds_add_u64 gds", {0x7e020280u, 0x7e040281u, 0x7e060280u, 0xd9020000u, 0x00000201u, 0xbf8c0000u, 0xbf810000u}, 32u, 32u, 0u, 0u, LockFences},
        {"buffer_atomic_add", {0x34040082u, 0x7e020281u, 0xe0c85000u, 0x80000102u, 0xbf8c3f70u, 0xbf810000u}},
        {"ds_condxchg32_rtn_b64 wave32", {0x340e0085u, 0x7e160300u, 0x7e180300u, 0xd9f80000u, 0x0c000b07u, 0xbf8cc07fu, 0xbf8a0000u, 0xbf810000u}, 32u, 32u, SmallLdsDwords, 0u, 0u, true},
        {"ds_condxchg32_rtn_b64 wave32 in 64 lanes", {0x340e0085u, 0x7e160300u, 0x7e180300u, 0xd9f80000u, 0x0c000b07u, 0xbf8cc07fu, 0xbf8a0000u, 0xbf810000u}, 32u, 64u, SmallLdsDwords, 0u, 0u, true},
        {"ds_condxchg32_rtn_b64 wave64", {0x340e0085u, 0x7e160300u, 0x7e180300u, 0xd9f80000u, 0x0c000b07u, 0xbf8cc07fu, 0xbf8a0000u, 0xbf810000u}, 64u, 64u, SmallLdsDwords, 0u, 0u, true},
        {"ds_condxchg32_rtn_b64 beyond the shared memory", {0x340e0085u, 0x7e160300u, 0x7e180300u, 0xd9f80000u, 0x0c000b07u, 0xbf8cc07fu, 0xbf8a0000u, 0xbf810000u}, 32u, 32u, OversizedLdsDwords, 0u, 0u, true},
        {"ds_add_u64", {0x7e020280u, 0x7e040281u, 0x7e060280u, 0xd9000000u, 0x00000201u, 0xbf8cc07fu, 0xbf810000u}, 32u, 32u, SmallLdsDwords, 0u, 0u, true},
        {"ds_add_u64 with its lock beyond the shared memory", {0x7e020280u, 0x7e040281u, 0x7e060280u, 0xd9000000u, 0x00000201u, 0xbf8cc07fu, 0xbf810000u}, 32u, 32u, FullLdsDwords, 0u, LockFences, true},
        {"ds_add_u32", {0x34040082u, 0xd8000400u, 0x00000102u, 0xbf8cc07fu, 0xbf810000u}, 32u, 32u, SmallLdsDwords},
        {"ds_add_u32 beyond the shared memory", {0x34040082u, 0xd8000400u, 0x00000102u, 0xbf8cc07fu, 0xbf810000u}, 32u, 32u, OversizedLdsDwords},
        {"ds_max_f32 beyond the shared memory", {0x34040082u, 0xd84c0400u, 0x00000102u, 0xbf8cc07fu, 0xbf810000u}, 32u, 32u, OversizedLdsDwords},
        {"ds_write_b16 beyond the shared memory", {0x34040082u, 0xd87c0400u, 0x00000102u, 0xbf8cc07fu, 0xbf810000u}, 32u, 32u, OversizedLdsDwords},
        {"scratch pool", {0x7e020280u, 0xdc704000u, 0x007d0001u, 0xbf8c0070u, 0xdc304000u, 0x027d0001u, 0xbf8c0070u, 0xbf810000u}, 32u, 32u, 0u, 16u, ScratchReleaseFences, true},
    };
    return programs;
}

void Require(bool condition, const std::string& message) {
    if (!condition) throw std::runtime_error(message);
}

std::vector<std::uint32_t> Translate(const Program& program, bool amdWaveBarriers) {
    alignas(256) static std::array<std::uint32_t, 4096> memory{};
    const auto address = static_cast<std::uint64_t>(reinterpret_cast<std::uintptr_t>(memory.data()));
    const auto low = static_cast<std::uint32_t>(address);
    const auto high = static_cast<std::uint32_t>(address >> 32u);
    const std::array<std::uint32_t, 16> userData{
        low, high & 0xffffu, 4096u, 0x31016facu, 0u, 0u, 0u, 0u,
        static_cast<std::uint32_t>(address >> 8u), static_cast<std::uint32_t>((address >> 40u) & 0xffu) | (Format16Uint << 20u) | (3u << 30u), 1u | (7u << 14u), 0xfacu | (9u << 28u), 0u, 0u, 0u, 0u,
    };
    const std::array<std::uint32_t, 11> capabilities{spv::CapabilityShader, spv::CapabilityInt64, spv::CapabilityGroupNonUniform, spv::CapabilityGroupNonUniformBallot, spv::CapabilityGroupNonUniformShuffle, spv::CapabilityPhysicalStorageBufferAddresses, spv::CapabilityStorageBuffer8BitAccess, spv::CapabilityStorageImageReadWithoutFormat, spv::CapabilityStorageImageWriteWithoutFormat, spv::CapabilityImageQuery, spv::CapabilityDemoteToHelperInvocation};
    const std::array<std::string_view, 4> extensions{"SPV_KHR_storage_buffer_storage_class", "SPV_KHR_physical_storage_buffer", "SPV_KHR_8bit_storage", "SPV_EXT_demote_to_helper_invocation"};
    RecompileRequest request{};
    request.shader = {program.stage, 0x20000u, program.code, 0, {}};
    request.context.waveSize = program.waveSize;
    request.context.userData = userData;
    if (program.stage == ShaderStage::Fragment) {
        request.context.pixel.emplace();
        request.context.pixel->wave32 = program.waveSize == 32u;
    } else {
        request.context.compute = ShaderComputeStageInfo{{128u, 1u, 1u}, program.ldsDwords, {false, false, false}, false, 1u};
        request.context.compute->scratchDwords = program.scratchDwords;
    }
    request.target.vulkanVersion = 0x00403000u;
    request.target.spirvVersion = 0x00010400u;
    request.target.subgroupSize = program.subgroupSize;
    request.target.bdaAbiVersion = BdaAbi::Version;
    request.target.supportedCapabilities = capabilities;
    request.target.supportedExtensions = extensions;
    request.target.maxWorkgroupSize = {1024u, 1024u, 64u};
    request.target.maxWorkgroupInvocations = 1024u;
    request.target.maxWorkgroupSharedMemoryBytes = WorkgroupMemoryBytes;
    request.target.waveLdsMemoryBarriers = amdWaveBarriers;
    request.target.deviceScopeLdsMemoryBarriers = amdWaveBarriers;
    request.target.deviceAtomicWorkgroupMemoryBarriers = amdWaveBarriers;
    request.layout = {0, 0, 0, 128};
    request.useCache = false;
    const auto result = Recompile(request);
    Require(!result.spirv.empty(), std::string(program.name) + ": no SPIR-V");
    return {result.spirv.Words().begin(), result.spirv.Words().end()};
}

struct Module {
    std::unordered_map<std::uint32_t, std::uint32_t> constants;
    std::unordered_map<std::uint32_t, std::uint32_t> pointerTypes;
    std::unordered_map<std::uint32_t, std::uint32_t> pointers;
};

void ForEach(std::span<const std::uint32_t> words, const std::function<void(spv::Op, std::span<const std::uint32_t>)>& visit) {
    for (std::size_t at = 5; at < words.size();) {
        const auto count = words[at] >> spv::WordCountShift;
        Require(count != 0u && at + count <= words.size(), "truncated SPIR-V instruction");
        visit(static_cast<spv::Op>(words[at] & spv::OpCodeMask), words.subspan(at, count));
        at += count;
    }
}

Module Read(std::span<const std::uint32_t> words) {
    Module module;
    ForEach(words, [&](spv::Op op, std::span<const std::uint32_t> instruction) {
        if (op == spv::OpConstant && instruction.size() == 4u) module.constants[instruction[2]] = instruction[3];
        if (op == spv::OpTypePointer) module.pointerTypes[instruction[1]] = instruction[2];
        if ((op == spv::OpVariable || op == spv::OpAccessChain || op == spv::OpInBoundsAccessChain || op == spv::OpImageTexelPointer || op == spv::OpConvertUToPtr || op == spv::OpFunctionParameter || op == spv::OpPhi || op == spv::OpBitcast) && instruction.size() > 2u) {
            if (const auto type = module.pointerTypes.find(instruction[1]); type != module.pointerTypes.end()) module.pointers[instruction[2]] = type->second;
        }
    });
    return module;
}

std::uint32_t ConstantOf(const Module& module, std::uint32_t id) {
    const auto found = module.constants.find(id);
    Require(found != module.constants.end(), "a memory scope or semantics operand is not a 32-bit constant");
    return found->second;
}

bool FenceKeepsWavesApart(std::uint32_t scope, std::uint32_t semantics) {
    if (scope == spv::ScopeSubgroup) return true;
    return scope == spv::ScopeDevice && semantics == (spv::MemorySemanticsAcquireReleaseMask | spv::MemorySemanticsWorkgroupMemoryMask);
}

bool AtomicKeepsWavesApart(spv::Op op, std::uint32_t storage, std::uint32_t scope, std::uint32_t semantics) {
    if ((semantics & OrderMask) == 0u) return true;
    return op != spv::OpAtomicLoad && op != spv::OpAtomicStore && storage == spv::StorageClassWorkgroup && scope == spv::ScopeWorkgroup;
}

struct Sites {
    std::uint32_t atomics = 0u;
    std::uint32_t orderedAtomics = 0u;
    std::uint32_t fences = 0u;
    std::uint32_t standardLockFences = 0u;
    std::uint32_t amdDeviceFences = 0u;
    std::string stopsWaves;
};

Sites Inspect(std::span<const std::uint32_t> words) {
    const auto module = Read(words);
    Sites sites;
    const auto describe = [&](spv::Op op, std::uint32_t scope, std::uint32_t semantics) {
        sites.stopsWaves += " opcode " + std::to_string(static_cast<std::uint32_t>(op)) + " scope " + std::to_string(scope) + " semantics " + std::to_string(semantics) + ";";
    };
    ForEach(words, [&](spv::Op op, std::span<const std::uint32_t> instruction) {
        if (op == spv::OpMemoryBarrier) {
            const auto scope = ConstantOf(module, instruction[1]);
            const auto semantics = ConstantOf(module, instruction[2]);
            ++sites.fences;
            if (scope == spv::ScopeDevice && semantics == LockFenceSemantics) ++sites.standardLockFences;
            if (!FenceKeepsWavesApart(scope, semantics)) describe(op, scope, semantics);
            else if (scope == spv::ScopeDevice) ++sites.amdDeviceFences;
            return;
        }
        if (op < spv::OpAtomicLoad || op > spv::OpAtomicXor) return;
        const bool store = op == spv::OpAtomicStore;
        const auto pointer = module.pointers.find(instruction[store ? 1u : 3u]);
        Require(pointer != module.pointers.end(), "an atomic uses a pointer of unknown storage class");
        const auto scope = ConstantOf(module, instruction[store ? 2u : 4u]);
        const auto semantics = ConstantOf(module, instruction[store ? 3u : 5u]);
        ++sites.atomics;
        if ((semantics & OrderMask) != 0u) ++sites.orderedAtomics;
        if (!AtomicKeepsWavesApart(op, pointer->second, scope, semantics)) describe(op, scope, semantics);
    });
    return sites;
}

}

int main() {
    std::string failures;
    for (const auto& program : Programs()) {
        try {
            const auto standard = Inspect(Translate(program, false));
            Require(standard.atomics != 0u, "the program has no atomic");
            const auto standardFences = program.ordersAtomics ? 0u : program.fences;
            Require(standard.standardLockFences == standardFences, "the device lock fences are " + std::to_string(standard.standardLockFences) + " without the AMD forms, not " + std::to_string(standardFences));
            Require((standard.orderedAtomics != 0u) == program.ordersAtomics, "the ordered atomics are " + std::to_string(standard.orderedAtomics) + " without the AMD forms");
            const auto amd = Inspect(Translate(program, true));
            if (program.stage == ShaderStage::Fragment) {
                Require(amd.standardLockFences == standard.standardLockFences, "the AMD forms change the lock fences of a program without workgroups");
                continue;
            }
            Require(amd.atomics != 0u && amd.fences != 0u, "the program has no atomic or no fence with the AMD forms");
            Require(amd.stopsWaves.empty(), "with the AMD forms these compile to s_barrier:" + amd.stopsWaves);
            Require(program.fences == 0u || amd.amdDeviceFences == program.fences, "the device fences are " + std::to_string(amd.amdDeviceFences) + " with the AMD forms, not " + std::to_string(program.fences));
        } catch (const std::exception& error) {
            failures += std::string(program.name) + ": " + error.what() + "\n";
        }
    }
    if (!failures.empty()) {
        std::fputs(failures.c_str(), stderr);
        return 1;
    }
    std::puts("divergent fence tests passed");
    return 0;
}
