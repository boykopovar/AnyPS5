#include "prx/libSceAgcDriver/Graphics/include/ShaderResources.hpp"
#include "prx/libSceAgcDriver/Graphics/include/SpirvStoreReach.hpp"
#include "BindlessImageAbi.hpp"
#include "PipelineSpecialization.hpp"
#include "RuntimeAbi.hpp"
#include <spirv/unified1/spirv.hpp>
#include <algorithm>
#include <optional>
#include <chrono>
#include <cstdlib>
#include <map>
#include <mutex>
#include <tuple>
#include <unordered_map>
#include <unordered_set>
#include <utility>

namespace AgcDriver::Graphics {

namespace {

std::uint32_t pointerOperandStored(std::uint32_t opcode, std::span<const std::uint32_t> instruction) {
    switch (static_cast<spv::Op>(opcode)) {
    case spv::OpStore:
    case spv::OpCopyMemory:
    case spv::OpCopyMemorySized:
    case spv::OpAtomicStore:
    case spv::OpAtomicFlagClear:
    case spv::OpCooperativeMatrixStoreKHR:
    case spv::OpCooperativeMatrixStoreNV:
    case spv::OpCooperativeMatrixStoreTensorNV:
        return instruction.size() > 1 ? instruction[1] : 0u;
    case spv::OpAtomicExchange:
    case spv::OpAtomicCompareExchange:
    case spv::OpAtomicCompareExchangeWeak:
    case spv::OpAtomicIIncrement:
    case spv::OpAtomicIDecrement:
    case spv::OpAtomicIAdd:
    case spv::OpAtomicISub:
    case spv::OpAtomicSMin:
    case spv::OpAtomicUMin:
    case spv::OpAtomicSMax:
    case spv::OpAtomicUMax:
    case spv::OpAtomicAnd:
    case spv::OpAtomicOr:
    case spv::OpAtomicXor:
    case spv::OpAtomicFlagTestAndSet:
    case spv::OpAtomicFMinEXT:
    case spv::OpAtomicFMaxEXT:
    case spv::OpAtomicFAddEXT:
        return instruction.size() > 3 ? instruction[3] : 0u;
    default:
        return 0u;
    }
}

bool definesNoPointerValue(std::uint32_t opcode) {
    switch (static_cast<spv::Op>(opcode)) {
    case spv::OpTypePointer:
    case spv::OpTypeUntypedPointerKHR:
    case spv::OpTypeForwardPointer:
    case spv::OpName:
    case spv::OpMemberName:
    case spv::OpDecorate:
    case spv::OpMemberDecorate:
    case spv::OpDecorateId:
    case spv::OpDecorateString:
    case spv::OpMemberDecorateString:
        return true;
    default:
        return false;
    }
}

bool referencesNoValue(std::uint32_t opcode) {
    switch (static_cast<spv::Op>(opcode)) {
    case spv::OpCapability:
    case spv::OpExtension:
    case spv::OpExtInstImport:
    case spv::OpMemoryModel:
    case spv::OpEntryPoint:
    case spv::OpExecutionMode:
    case spv::OpExecutionModeId:
    case spv::OpSource:
    case spv::OpSourceExtension:
    case spv::OpString:
    case spv::OpLine:
    case spv::OpNoLine:
    case spv::OpModuleProcessed:
    case spv::OpConstantTrue:
    case spv::OpConstantFalse:
    case spv::OpConstant:
    case spv::OpConstantComposite:
    case spv::OpConstantNull:
    case spv::OpSpecConstantTrue:
    case spv::OpSpecConstantFalse:
    case spv::OpSpecConstant:
    case spv::OpSpecConstantComposite:
    case spv::OpSpecConstantOp:
        return true;
    default:
        return definesNoPointerValue(opcode) || (opcode >= spv::OpTypeVoid && opcode <= spv::OpTypeForwardPointer);
    }
}

template<typename TVisit>
bool forEachInstruction(std::span<const std::uint32_t> words, const TVisit& visit) {
    for (std::size_t at = 5; at < words.size();) {
        const auto count = words[at] >> 16u;
        if (count == 0 || at + count > words.size()) return false;
        visit(words[at] & 0xffffu, words.subspan(at, count));
        at += count;
    }
    return true;
}

std::unordered_set<std::uint32_t> driverTablePointers(std::span<const std::uint32_t> words) {
    std::unordered_map<std::uint32_t, std::uint32_t> sets;
    std::unordered_map<std::uint32_t, std::uint32_t> bindings;
    std::unordered_map<std::uint32_t, std::uint32_t> constants;
    std::unordered_map<std::uint32_t, std::span<const std::uint32_t>> definitions;
    forEachInstruction(words, [&](std::uint32_t opcode, std::span<const std::uint32_t> instruction) {
        if (opcode == spv::OpDecorate && instruction.size() == 4 && instruction[2] == spv::DecorationDescriptorSet) sets[instruction[1]] = instruction[3];
        if (opcode == spv::OpDecorate && instruction.size() == 4 && instruction[2] == spv::DecorationBinding) bindings[instruction[1]] = instruction[3];
        const bool defined = opcode == spv::OpAccessChain || opcode == spv::OpInBoundsAccessChain || opcode == spv::OpLoad || opcode == spv::OpUConvert || opcode == spv::OpShiftLeftLogical || opcode == spv::OpBitwiseOr || opcode == spv::OpIAdd || opcode == spv::OpConvertUToPtr;
        if (opcode == spv::OpConstant && (instruction.size() == 4 || (instruction.size() == 5 && instruction[4] == 0u))) constants[instruction[2]] = instruction[3];
        if (defined && instruction.size() > 3) definitions[instruction[2]] = instruction;
    });
    const auto definition = [&](std::uint32_t id, spv::Op opcode, std::size_t operands) -> std::span<const std::uint32_t> {
        const auto found = definitions.find(id);
        if (found == definitions.end() || (found->second[0] & 0xffffu) != static_cast<std::uint32_t>(opcode) || found->second.size() != 3u + operands) return {};
        return found->second;
    };
    const auto headerVariable = [&](std::uint32_t id) {
        const auto set = sets.find(id);
        const auto binding = bindings.find(id);
        return set != sets.end() && binding != bindings.end() && set->second == ShaderRecompiler::BindlessImageAbi::HeapDescriptorSet && binding->second == ShaderRecompiler::BindlessImageAbi::HeaderBinding;
    };
    const auto headerWide = [&](std::uint32_t id) {
        const auto widened = definition(id, spv::OpUConvert, 1u);
        if (widened.empty()) return false;
        const auto load = definitions.find(widened[3]);
        if (load == definitions.end() || (load->second[0] & 0xffffu) != spv::OpLoad || load->second.size() < 4u) return false;
        const auto chain = definitions.find(load->second[3]);
        if (chain == definitions.end() || ((chain->second[0] & 0xffffu) != spv::OpAccessChain && (chain->second[0] & 0xffffu) != spv::OpInBoundsAccessChain)) return false;
        return headerVariable(chain->second[3]);
    };
    const auto headerAddress = [&](std::uint32_t id) {
        const auto joined = definition(id, spv::OpBitwiseOr, 2u);
        if (joined.empty()) return false;
        for (std::size_t low = 3; low < 5; ++low) {
            const auto high = definition(joined[low == 3 ? 4 : 3], spv::OpShiftLeftLogical, 2u);
            if (headerWide(joined[low]) && !high.empty() && headerWide(high[3])) return true;
        }
        return false;
    };
    const auto constantIs = [&](std::uint32_t id, std::uint32_t value) {
        const auto found = constants.find(id);
        return found != constants.end() && found->second == value;
    };
    const auto bufferOfWord = [&](std::uint32_t id, std::uint32_t word) {
        const auto widened = definition(id, spv::OpUConvert, 1u);
        const auto load = widened.empty() ? definitions.end() : definitions.find(widened[3]);
        if (load == definitions.end() || (load->second[0] & 0xffffu) != spv::OpLoad || load->second.size() < 4u) return 0u;
        const auto chain = definition(load->second[3], spv::OpAccessChain, 3u);
        return !chain.empty() && constantIs(chain[4], 0u) && constantIs(chain[5], word) && !definitions.contains(chain[3]) ? chain[3] : 0u;
    };
    const auto storePagesAddress = [&](std::uint32_t id) {
        const auto joined = definition(id, spv::OpBitwiseOr, 2u);
        if (joined.empty()) return false;
        for (std::size_t low = 3; low < 5; ++low) {
            const auto buffer = bufferOfWord(joined[low], ShaderRecompiler::BdaAbi::StorePagesWord);
            if (buffer == 0u) continue;
            const auto high = definition(joined[low == 3 ? 4 : 3], spv::OpShiftLeftLogical, 2u);
            if (!high.empty() && constantIs(high[4], 32u) && bufferOfWord(high[3], ShaderRecompiler::BdaAbi::StorePagesWord + 1u) == buffer) return true;
        }
        return false;
    };
    std::unordered_set<std::uint32_t> result;
    for (const auto& [id, instruction] : definitions) {
        if ((instruction[0] & 0xffffu) != spv::OpConvertUToPtr || instruction.size() != 4u) continue;
        if (headerAddress(instruction[3]) || storePagesAddress(instruction[3])) {
            result.insert(id);
            continue;
        }
        const auto sum = definition(instruction[3], spv::OpIAdd, 2u);
        if (sum.empty()) continue;
        if (headerAddress(sum[3]) || headerAddress(sum[4]) || storePagesAddress(sum[3]) || storePagesAddress(sum[4])) result.insert(id);
    }
    return result;
}

std::unordered_set<std::uint32_t> atomicLockPointers(std::span<const std::uint32_t> words) {
    std::unordered_map<std::uint32_t, std::uint32_t> specIds;
    std::unordered_map<std::uint32_t, std::uint64_t> constants;
    std::unordered_map<std::uint32_t, std::span<const std::uint32_t>> definitions;
    forEachInstruction(words, [&](std::uint32_t opcode, std::span<const std::uint32_t> instruction) {
        if (opcode == spv::OpDecorate && instruction.size() == 4 && instruction[2] == spv::DecorationSpecId) specIds[instruction[1]] = instruction[3];
        if (opcode == spv::OpConstant && (instruction.size() == 4 || instruction.size() == 5)) constants[instruction[2]] = instruction[3] | (instruction.size() == 5 ? static_cast<std::uint64_t>(instruction[4]) << 32u : 0u);
        const bool defined = opcode == spv::OpUConvert || opcode == spv::OpShiftLeftLogical || opcode == spv::OpBitwiseOr || opcode == spv::OpBitwiseAnd || opcode == spv::OpIAdd || opcode == spv::OpConvertUToPtr;
        if (defined && instruction.size() > 3) definitions[instruction[2]] = instruction;
    });
    std::unordered_set<std::uint32_t> result;
    if (std::none_of(specIds.begin(), specIds.end(), [](const auto& entry) { return ShaderRecompiler::PipelineSpecialization::IsAtomicLockTable(entry.second); })) return result;
    const auto definition = [&](std::uint32_t id, spv::Op opcode, std::size_t operands) -> std::span<const std::uint32_t> {
        const auto found = definitions.find(id);
        if (found == definitions.end() || (found->second[0] & 0xffffu) != static_cast<std::uint32_t>(opcode) || found->second.size() != 3u + operands) return {};
        return found->second;
    };
    const auto tableWord = [&](std::uint32_t id, std::uint32_t word) {
        const auto widened = definition(id, spv::OpUConvert, 1u);
        if (widened.empty()) return false;
        const auto spec = specIds.find(widened[3]);
        return spec != specIds.end() && spec->second == ShaderRecompiler::PipelineSpecialization::AtomicLockTableBase + word;
    };
    const auto tableBase = [&](std::uint32_t id) {
        const auto joined = definition(id, spv::OpBitwiseOr, 2u);
        if (joined.empty()) return false;
        for (std::size_t low = 3; low < 5; ++low) {
            const auto high = definition(joined[low == 3 ? 4 : 3], spv::OpShiftLeftLogical, 2u);
            const auto shift = high.empty() ? constants.end() : constants.find(high[4]);
            if (tableWord(joined[low], 0u) && shift != constants.end() && shift->second == 32u && tableWord(high[3], 1u)) return true;
        }
        return false;
    };
    const auto bound = [&](const auto& self, std::uint32_t id, int depth) -> std::optional<std::uint64_t> {
        if (const auto found = constants.find(id); found != constants.end()) return found->second;
        if (depth == 0) return std::nullopt;
        if (const auto widened = definition(id, spv::OpUConvert, 1u); !widened.empty()) return self(self, widened[3], depth - 1);
        if (const auto masked = definition(id, spv::OpBitwiseAnd, 2u); !masked.empty()) {
            const auto left = self(self, masked[3], depth - 1);
            const auto right = self(self, masked[4], depth - 1);
            if (left && right) return std::min(*left, *right);
            return left ? left : right;
        }
        if (const auto scaled = definition(id, spv::OpShiftLeftLogical, 2u); !scaled.empty()) {
            const auto shift = constants.find(scaled[4]);
            const auto value = self(self, scaled[3], depth - 1);
            if (shift == constants.end() || shift->second >= 64u || !value || *value > (~std::uint64_t{0} >> shift->second)) return std::nullopt;
            return *value << shift->second;
        }
        return std::nullopt;
    };
    const auto insideTable = [&](std::uint32_t id) {
        const auto offset = bound(bound, id, 8);
        return offset && *offset <= (ShaderRecompiler::RuntimeAbi::AtomicLockCount - 1u) * sizeof(std::uint32_t);
    };
    for (const auto& [id, instruction] : definitions) {
        if ((instruction[0] & 0xffffu) != spv::OpConvertUToPtr || instruction.size() != 4u) continue;
        const auto sum = definition(instruction[3], spv::OpIAdd, 2u);
        if (tableBase(instruction[3]) || (!sum.empty() && ((tableBase(sum[3]) && insideTable(sum[4])) || (tableBase(sum[4]) && insideTable(sum[3]))))) result.insert(id);
    }
    return result;
}

AddressStores addressStoresCached(const ShaderRecompiler::SharedSpirv& spirv) {
    static std::mutex mutex;
    static std::map<std::pair<std::uint64_t, std::uint64_t>, AddressStores> known;
    const auto hash = spirv.ContentHash();
    const std::pair key{hash.low, hash.high};
    {
        std::lock_guard lock(mutex);
        if (const auto found = known.find(key); found != known.end()) return found->second;
    }
    const auto stores = SpirvAddressStores(spirv.Words());
    std::lock_guard lock(mutex);
    known.emplace(key, stores);
    return stores;
}

bool faultReportOnlyCached(const ShaderRecompiler::SharedSpirv& spirv, std::uint32_t set, std::uint32_t binding) {
    static std::mutex mutex;
    static std::map<std::tuple<std::uint64_t, std::uint64_t, std::uint32_t, std::uint32_t>, bool> known;
    const auto hash = spirv.ContentHash();
    const std::tuple key{hash.low, hash.high, set, binding};
    {
        std::lock_guard lock(mutex);
        if (const auto found = known.find(key); found != known.end()) return found->second;
    }
    const bool reportOnly = SpirvFaultReportOnly(spirv.Words(), set, binding);
    std::lock_guard lock(mutex);
    known.emplace(key, reportOnly);
    return reportOnly;
}

}

bool ShaderStoresThroughAddresses(const ShaderRecompiler::SharedSpirv& spirv) {
    return addressStoresCached(spirv) == AddressStores::GuestMemory;
}

bool ProgramStoresThroughAddresses(const ShaderRecompiler::RecompileResult& program) {
    const auto stores = addressStoresCached(program.spirv);
    return stores == AddressStores::GuestMemory || (program.bdaWrites && stores == AddressStores::None);
}

bool SpirvStoresThroughAddresses(std::span<const std::uint32_t> words) {
    return SpirvAddressStores(words) == AddressStores::GuestMemory;
}

AddressStores SpirvAddressStores(std::span<const std::uint32_t> words) {
    static const bool bounded = std::getenv("APS5_NO_ADDRESS_STORE_BOUNDS") == nullptr;
    if (words.size() < 5 || words[0] != spv::MagicNumber) return AddressStores::GuestMemory;
    std::unordered_set<std::uint32_t> pointerTypes;
    const bool readable = forEachInstruction(words, [&](std::uint32_t opcode, std::span<const std::uint32_t> instruction) {
        if ((opcode == spv::OpTypePointer || opcode == spv::OpTypeUntypedPointerKHR) && instruction.size() > 2 && instruction[2] == spv::StorageClassPhysicalStorageBuffer) pointerTypes.insert(instruction[1]);
    });
    if (!readable) return AddressStores::GuestMemory;
    if (pointerTypes.empty()) return AddressStores::None;
    std::unordered_set<std::uint32_t> pointers;
    forEachInstruction(words, [&](std::uint32_t opcode, std::span<const std::uint32_t> instruction) {
        if (instruction.size() > 2 && !definesNoPointerValue(opcode) && pointerTypes.contains(instruction[1])) pointers.insert(instruction[2]);
    });
    const auto driverTables = driverTablePointers(words);
    const auto lockTable = atomicLockPointers(words);
    bool extended = false;
    std::unordered_set<std::uint32_t> stored;
    forEachInstruction(words, [&](std::uint32_t opcode, std::span<const std::uint32_t> instruction) {
        const auto pointer = pointerOperandStored(opcode, instruction);
        const bool extendedWithPointer = opcode == spv::OpExtInst && std::any_of(instruction.begin() + static_cast<std::ptrdiff_t>(std::min<std::size_t>(5u, instruction.size())), instruction.end(), [&](std::uint32_t operand) { return pointers.contains(operand); });
        extended = extended || extendedWithPointer;
        if (pointer != 0 && pointers.contains(pointer) && !driverTables.contains(pointer) && !lockTable.contains(pointer)) stored.insert(pointer);
    });
    if (extended) return AddressStores::GuestMemory;
    if (stored.empty()) return AddressStores::None;
    if (!bounded) return AddressStores::GuestMemory;
    const SpirvStoreReach reach(words);
    return std::ranges::all_of(stored, [&](std::uint32_t pointer) { return reach.LeavesGuestMemory(pointer); }) ? AddressStores::OutsideGuestMemory : AddressStores::GuestMemory;
}

bool SpirvFaultReportOnly(std::span<const std::uint32_t> words, std::uint32_t set, std::uint32_t binding) {
    constexpr std::uint32_t reportWords = sizeof(ShaderRecompiler::BdaAbi::Fault) / sizeof(std::uint32_t);
    if (words.size() < 5 || words[0] != spv::MagicNumber) return false;
    std::unordered_map<std::uint32_t, std::uint32_t> sets;
    std::unordered_map<std::uint32_t, std::uint32_t> bindings;
    std::unordered_map<std::uint32_t, std::uint32_t> constants;
    std::unordered_map<std::uint32_t, std::pair<std::uint32_t, std::uint32_t>> selects;
    const bool readable = forEachInstruction(words, [&](std::uint32_t opcode, std::span<const std::uint32_t> instruction) {
        if (opcode == spv::OpDecorate && instruction.size() == 4 && instruction[2] == spv::DecorationDescriptorSet) sets[instruction[1]] = instruction[3];
        if (opcode == spv::OpDecorate && instruction.size() == 4 && instruction[2] == spv::DecorationBinding) bindings[instruction[1]] = instruction[3];
        if (opcode == spv::OpConstant && instruction.size() == 4) constants[instruction[2]] = instruction[3];
        if (opcode == spv::OpSelect && instruction.size() == 6) selects[instruction[2]] = {instruction[4], instruction[5]};
    });
    if (!readable) return false;
    std::unordered_set<std::uint32_t> buffers;
    for (const auto& [id, number] : bindings) {
        if (const auto found = sets.find(id); number == binding && found != sets.end() && found->second == set) buffers.insert(id);
    }
    const auto constantBelow = [&](std::uint32_t id, std::uint32_t limit) {
        const auto below = [&](std::uint32_t value) {
            const auto found = constants.find(value);
            return found != constants.end() && found->second < limit;
        };
        const auto selected = selects.find(id);
        return below(id) || (selected != selects.end() && below(selected->second.first) && below(selected->second.second));
    };
    const auto chainsBuffer = [&](std::uint32_t opcode, std::span<const std::uint32_t> instruction) {
        return (opcode == spv::OpAccessChain || opcode == spv::OpInBoundsAccessChain) && instruction.size() > 3 && buffers.contains(instruction[3]);
    };
    bool reportOnly = !buffers.empty();
    std::unordered_set<std::uint32_t> reportPointers;
    forEachInstruction(words, [&](std::uint32_t opcode, std::span<const std::uint32_t> instruction) {
        if (!chainsBuffer(opcode, instruction)) return;
        reportOnly = reportOnly && instruction.size() == 6 && constantBelow(instruction[4], 1) && constantBelow(instruction[5], reportWords);
        reportPointers.insert(instruction[2]);
    });
    forEachInstruction(words, [&](std::uint32_t opcode, std::span<const std::uint32_t> instruction) {
        if (!reportOnly || referencesNoValue(opcode) || chainsBuffer(opcode, instruction) || (opcode == spv::OpVariable && instruction.size() > 2 && buffers.contains(instruction[2]))) return;
        const auto accessed = opcode == spv::OpLoad || opcode == spv::OpAtomicLoad ? (instruction.size() > 3 ? instruction[3] : 0u) : pointerOperandStored(opcode, instruction);
        const auto references = std::count_if(instruction.begin() + 1, instruction.end(), [&](std::uint32_t word) { return buffers.contains(word) || reportPointers.contains(word); });
        reportOnly = references == (reportPointers.contains(accessed) ? 1 : 0);
    });
    return reportOnly;
}

bool ShaderResources::prepareAddressBindings(std::span<const CompiledShader> shaders, std::span<const GuestMemorySnapshot> snapshots, bool cachedOnly) {
    static const bool loopGuarded = std::getenv("APS5_LOOP_GUARD") != nullptr;
    for (const auto& shader : shaders) {
        Require(shader.program != nullptr, "missing compiled shader");
        std::uint32_t tables = 0;
        std::uint32_t faults = 0;
        for (const auto& binding : shader.program->bindings) {
            if (binding.role != ShaderRecompiler::DescriptorRole::BdaPagetable && binding.role != ShaderRecompiler::DescriptorRole::FaultBuffer) continue;
            Require(binding.kind == ShaderRecompiler::DescriptorKind::StorageBuffer && binding.count == 1 && binding.guestDescriptor.empty() && !binding.readOnly, "invalid BDA descriptor contract");
            if (binding.role == ShaderRecompiler::DescriptorRole::BdaPagetable) {
                ++tables;
            } else {
                ++faults;
                faultReportOnly = faultReportOnly && faultReportOnlyCached(shader.program->spirv, binding.descriptorSet, binding.binding);
            }
        }
        const bool faultOnly = tables == 0 && faults == 1 && shader.program->bdaAbiVersion == ShaderRecompiler::BdaAbi::Version;
        Require((tables == faults || faultOnly) && tables <= 1 && faults <= 1, "invalid BDA table and fault descriptors");
        Require(shader.program->bdaAbiVersion == (faults == 0 ? 0u : ShaderRecompiler::BdaAbi::Version), "incompatible BDA ABI version");
        // Rect-list validation needs a fault buffer, but never accesses guest addresses.
        usesBda = usesBda || tables != 0;
        if (tables != 0 && ShaderStoresThroughAddresses(shader.program->spirv)) bdaReadOnly = false;
        usesFaultBuffer = usesFaultBuffer || faults != 0;
        const bool tableFaultsOnly = std::any_of(shader.program->bindings.begin(), shader.program->bindings.end(), [](const ShaderRecompiler::DescriptorBinding& binding) { return binding.role == ShaderRecompiler::DescriptorRole::ImageTableMap; });
        faultChecks = faultChecks || tables != 0 || (faults != 0 && (!tableFaultsOnly || shader.program->imageTableFaults != 0 || shader.program->poisonedSrtReads != 0 || shader.program->windowLaneGuards != 0 || shader.program->descriptorFaults != 0 || shader.program->splitStateLanes != 0 || loopGuarded));
    }
    if (usesBda) {
        Require(context.bufferDeviceAddress, "buffer device address is not enabled");
        static const bool profile = std::getenv("APS5_PROFILE_DRAW") != nullptr;
        if (cachedOnly) {
            if (!guestMemory.AcquireRegisteredCached()) {
                usesBda = false;
                bdaReadOnly = true;
                usesFaultBuffer = false;
                faultChecks = false;
                faultReportOnly = true;
                return false;
            }
        } else {
            guestMemory.AcquireRegistered();
        }
        if (!bdaReadOnly) guestMemory.AllowAddressStores();
        static const bool noShadowOverlay = std::getenv("APS5_NO_BDA_SHADOW_OVERLAY") != nullptr;
        if (!noShadowOverlay && context.bufferDeviceAddress) guestMemory.AllowShadowOverlay();
        const auto snapshotsStart = profile ? std::chrono::steady_clock::now() : std::chrono::steady_clock::time_point{};
        for (const auto& snapshot : snapshots) guestMemory.AddSnapshot(snapshot);
        if (profile) GuestBufferMemory::CountAddressBuild(std::chrono::duration<double, std::micro>(std::chrono::steady_clock::now() - snapshotsStart).count());
    }
    return true;
}

VkDescriptorBufferInfo ShaderResources::descriptor(Allocation& allocation) {
    if (allocation.guest) return wholeDwordRange(guestMemory.Descriptor(allocation.address, allocation.size, allocation.adjustment, allocation.atomic ? GuestBufferMemory::WidestAtomicBytes : GuestBufferMemory::DwordBytes), allocation.written);
    if (allocation.role == ShaderRecompiler::DescriptorRole::GuestBuffers) {
        if (allocation.oversized && context.nullDescriptors) return {VK_NULL_HANDLE, 0, VK_WHOLE_SIZE};
        const auto placeholder = allocation.oversized ? context.oversizedBuffer : context.emptyBuffer;
        Require(placeholder != VK_NULL_HANDLE, "no placeholder buffer for a null V#");
        return {placeholder, 0, allocation.size};
    }
    if (allocation.role == ShaderRecompiler::DescriptorRole::BdaPagetable || allocation.role == ShaderRecompiler::DescriptorRole::FaultBuffer) {
        Require(bda != nullptr, "BDA descriptors have no memory owner");
        return allocation.role == ShaderRecompiler::DescriptorRole::BdaPagetable ? bda->Table() : bda->Fault();
    }
    Require(allocation.buffer != nullptr, "shader data has no buffer owner");
    return {allocation.buffer->Handle(), 0, allocation.size};
}

VkDescriptorBufferInfo ShaderResources::wholeDwordRange(VkDescriptorBufferInfo info, bool written) const {
    if (context.exactRobustLoads && !written && info.range >= 4u) info.range &= ~VkDeviceSize{3};
    return info;
}

}
