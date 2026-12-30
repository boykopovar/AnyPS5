#include "IntermediateRepresentation/IrProgram.hpp"
#include "IntermediateRepresentation/IrBuilder.hpp"
#include "Optimization/ResourceTracker.hpp"
#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <initializer_list>
#include <stdexcept>
#include <string>
#include <vector>

using namespace ShaderRecompiler;

namespace {

struct Window {
    std::uint32_t base;
    std::uint32_t stride;
    std::uint32_t records;
    bool runtimeRecords = false;
    std::uint32_t word3 = 0x30005004u;
    bool runtimeWord3 = false;
};

enum class Kind { Load, Store, Atomic, LoadPair, StorePair };

struct Access {
    Kind kind;
    Window window;
    bool addressed;
    bool coherent = false;
};

void Check(const std::string& name, IrShaderStage stage, const std::vector<Access>& accesses) {
    IrProgram program;
    auto& block = program.CreateBlock();
    program.BlockOrder().push_back(&block);
    program.SetEntryBlock(block);
    program.Resources().stage = stage;
    program.Resources().srtPlanComplete = true;
    program.Resources().userDataCount = 1u;
    const auto constant = [&](std::uint32_t word) -> IrValue& {
        auto& value = program.CreateValue(IrOpcode::Void, IrType::U32);
        value.SetImmediateU32(word);
        return value;
    };
    const auto emit = [&](IrOpcode opcode, IrType type, std::initializer_list<IrValue*> arguments) -> IrValue& {
        auto& value = program.CreateValue(opcode, type);
        for (auto* argument : arguments) value.AddArgument(argument);
        block.AppendInstruction(&value);
        return value;
    };
    IrBuilder builder(program);
    builder.SetInsertionPoint(block);
    auto& user = builder.GetUserData(static_cast<ScalarReg>(0u));
    auto& enabled = program.CreateValue(IrOpcode::Void, IrType::Bool);
    enabled.SetImmediateBool(true);
    for (const auto& access : accesses) {
        auto& addressHigh = emit(IrOpcode::BitwiseAnd32, IrType::U32, {&user, &constant(0xffffu)});
        auto& word1 = emit(IrOpcode::BitwiseOr32, IrType::U32, {&addressHigh, &constant(access.window.stride << 16u)});
        auto& records = access.window.runtimeRecords ? user : constant(access.window.records);
        auto& word3 = access.window.runtimeWord3 ? user : constant(access.window.word3);
        auto& handle = emit(IrOpcode::GetBufferResource, IrType::BufferResource, {&constant(access.window.base), &word1, &records, &word3});
        MemoryInfo memory;
        memory.kind = ResourceKind::Buffer;
        memory.coherent = access.coherent;
        const auto index = static_cast<std::uint32_t>(program.Resources().memoryInfo.size());
        program.Resources().memoryInfo.push_back(memory);
        IrValue* instruction = nullptr;
        if (access.kind == Kind::Store) instruction = &emit(IrOpcode::StoreBufferU32, IrType::Void, {&handle, &constant(0u), &user, &constant(0u), &constant(7u), &enabled});
        else if (access.kind == Kind::Atomic) instruction = &emit(IrOpcode::BufferAtomicIAdd32, IrType::U32, {&handle, &constant(0u), &user, &constant(0u), &constant(7u), &enabled});
        else if (access.kind == Kind::StorePair) instruction = &emit(IrOpcode::StoreBufferU32x2, IrType::Void, {&handle, &constant(0u), &user, &constant(0u), &emit(IrOpcode::CompositeConstructU32x2, IrType::U32x2, {&constant(7u), &constant(8u)}), &enabled});
        else if (access.kind == Kind::LoadPair) {
            auto& previous = emit(IrOpcode::CompositeConstructU32x2, IrType::U32x2, {&constant(0u), &constant(0u)});
            instruction = &emit(IrOpcode::LoadBufferU32x2, IrType::U32x2, {&handle, &constant(0u), &user, &constant(0u), &previous, &enabled});
        } else instruction = &emit(IrOpcode::LoadBufferU32, IrType::U32, {&handle, &constant(0u), &user, &constant(0u), &constant(0u), &enabled});
        instruction->SetFlags(MemoryFlags{index, 0u});
        if (access.kind == Kind::LoadPair) emit(IrOpcode::ReferenceU32, IrType::Void, {&emit(IrOpcode::CompositeExtractU32x2, IrType::U32, {instruction, &constant(0u)})});
        else if (access.kind == Kind::Load || access.kind == Kind::Atomic) emit(IrOpcode::ReferenceU32, IrType::Void, {instruction});
    }
    ResourceTracker{}.Track(program);
    bool addressed = false;
    bool addressedWrite = false;
    for (std::size_t index = 0; index < accesses.size(); ++index) {
        const auto& access = accesses[index];
        addressed = addressed || access.addressed;
        addressedWrite = addressedWrite || (access.addressed && access.kind != Kind::Load && access.kind != Kind::LoadPair);
        if (program.Resources().memoryInfo.at(index).gpuDescriptor != access.addressed) throw std::runtime_error(name + ": access " + std::to_string(index) + (access.addressed ? " kept its storage buffer" : " lost its storage buffer"));
    }
    if (program.Info().usesDma != addressed || program.Info().bdaWrites != addressedWrite) throw std::runtime_error(name + ": the program's address use does not match its accesses");
}

}

int main() {
    try {
        constexpr Window whole{0x10000u, 1u, 0xffffffffu};
        constexpr auto compute = IrShaderStage::Compute;
        Check("store", compute, {{Kind::Store, whole, true}});
        Check("atomic", compute, {{Kind::Atomic, whole, true}});
        Check("raw store", compute, {{Kind::Store, {0x10000u, 0u, 0xffffffffu}, true}});
        Check("structured store of 4 GiB", compute, {{Kind::Store, {0x10000u, 16u, 0x10000000u}, true}});
        Check("structured store below 4 GiB", compute, {{Kind::Store, {0x10000u, 16u, 0x0fffffffu}, false}});
        Check("store of 2 GiB", compute, {{Kind::Store, {0x10000u, 1u, 0x80000000u}, false}});
        Check("store of runtime records", compute, {{Kind::Store, {0x10000u, 1u, 0u, true}, false}});
        Check("load", compute, {{Kind::Load, whole, true}});
        Check("load of 2 GiB", compute, {{Kind::Load, {0x10000u, 1u, 0x80000000u}, false}});
        Check("load of runtime records", compute, {{Kind::Load, {0x10000u, 1u, 0u, true}, false}});
        Check("load beside a small store", compute, {{Kind::Load, whole, true}, {Kind::Store, {0x20000u, 4u, 64u}, false}});
        Check("store through TYPE 2", compute, {{Kind::Store, {0x10000u, 1u, 0xffffffffu, false, 0xb0005004u}, false}});
        Check("store through TYPE 3", compute, {{Kind::Store, {0x10000u, 1u, 0xffffffffu, false, 0xf0005004u}, false}});
        Check("store through a runtime TYPE", compute, {{Kind::Store, {0x10000u, 1u, 0xffffffffu, false, 0u, true}, false}});
        Check("two dword store", compute, {{Kind::StorePair, whole, true}});
        Check("two dword load", compute, {{Kind::LoadPair, whole, true}});
        Check("coherent store", compute, {{Kind::Store, whole, true, true}});
        Check("coherent two dword store", compute, {{Kind::StorePair, whole, false, true}});
        Check("coherent two dword load", compute, {{Kind::LoadPair, whole, false, true}});
        Check("pixel store", IrShaderStage::Pixel, {{Kind::Store, whole, false}});
        Check("pixel load", IrShaderStage::Pixel, {{Kind::Load, whole, false}});
        std::puts("whole window buffer tests passed");
        return 0;
    } catch (const std::exception& error) {
        std::fprintf(stderr, "%s\n", error.what());
        return 1;
    }
}
