#include "IntermediateRepresentation/IrBuilder.hpp"
#include "Optimization/PixelScratchLowerer.hpp"
#include <cstdint>
#include <cstdio>
#include <stdexcept>
#include <string>
#include <vector>

using namespace ShaderRecompiler;

namespace {

constexpr std::uint32_t WaveOffsetSgpr = 9;
constexpr std::uint32_t AddThreadId = 1u << 23u;
constexpr std::uint32_t IndexStride32 = 2u << 21u;
constexpr std::uint32_t SwizzleEnable = 1u << 31u;

void Require(bool condition, const std::string& message) {
    if (!condition) throw std::runtime_error(message);
}

struct Program {
    IrProgram program;
    IrBuilder builder{program};
    IrValue* lane = nullptr;
    IrValue* active = nullptr;
    IrValue* waveOffset = nullptr;
    IrValue* previous = nullptr;

    Program() {
        auto& block = program.CreateBlock();
        program.BlockOrder().push_back(&block);
        BlockInfo info;
        info.id = 0;
        info.terminator.kind = TerminatorKind::Return;
        program.Metadata().blockInfo.push_back(info);
        program.SetEntryBlock(block);
        builder.SetInsertionPoint(block);
        lane = &builder.Emit(IrOpcode::LaneId, IrType::U32, {});
        active = &builder.Emit(IrOpcode::ULessThan32, IrType::Bool, {lane, &builder.Constant(5u)});
        waveOffset = &builder.GetUserData(static_cast<ScalarReg>(WaveOffsetSgpr));
        previous = &builder.Emit(IrOpcode::IAdd32, IrType::U32, {lane, &builder.Constant(0x77u)});
    }

    IrValue& Resource(std::uint32_t type) {
        return builder.Emit(IrOpcode::GetBufferResource, IrType::BufferResource, {&builder.Constant(0x1000u), &builder.Constant(SwizzleEnable | (64u << 16u)), &builder.Constant(0xffffffffu), &builder.Constant(AddThreadId | IndexStride32 | (type << 30u))});
    }

    std::uint32_t Memory(std::uint32_t components) {
        MemoryInfo memory;
        memory.kind = ResourceKind::Buffer;
        memory.dataBits = 32u;
        memory.dataDwords = components;
        memory.componentCount = components;
        program.Resources().memoryInfo.push_back(memory);
        return static_cast<std::uint32_t>(program.Resources().memoryInfo.size() - 1u);
    }

    IrValue& Load(IrOpcode opcode, IrType type, IrValue& resource, std::uint32_t components, IrValue& previousValue) {
        return builder.Emit(opcode, type, {&resource, &builder.Constant(0u), &builder.Constant(16u), waveOffset, &previousValue, active}, MemoryFlags{Memory(components), 0x40u});
    }

    PixelScratchLoweringStats Lower() {
        PixelScratchLayout layout;
        layout.offsetSgpr = WaveOffsetSgpr;
        layout.waveSize = 32u;
        layout.laneDwords = 32u;
        layout.maxLaneDwords = 64u;
        return PixelScratchLowerer{}.Lower(program, layout);
    }

    std::vector<const IrValue*> Find(IrOpcode opcode) {
        std::vector<const IrValue*> found;
        for (const auto& block : program.Blocks()) {
            for (const IrValue* value : block->Instructions()) {
                if (value->Opcode() == opcode) found.push_back(value);
            }
        }
        return found;
    }
};

void CheckLoadTakesItsExec() {
    Program p;
    auto& resource = p.Resource(0u);
    auto& loaded = p.Load(IrOpcode::LoadBufferU32, IrType::U32, resource, 1u, *p.previous);
    auto& use = p.builder.Emit(IrOpcode::ReferenceU32, IrType::Void, {&loaded});
    Require(p.Lower().loweredAccesses == 1u, "a one dword load through the wave scratch V# was not lowered");
    const auto lowered = p.Find(IrOpcode::LoadAddressU32);
    Require(lowered.size() == 1u, "the lowered load is missing");
    Require(lowered.front()->Argument(lowered.front()->ArgumentCount() - 1u)->Resolve() == p.active, "the lowered load does not run under the exec of the buffer load (it took the previous destination)");
    Require(use.Argument(0)->Resolve() == lowered.front(), "the buffer load result is not replaced by the lowered load");
}

void CheckWideLoadTakesItsExec() {
    Program p;
    auto& resource = p.Resource(0u);
    auto& previous = p.builder.Emit(IrOpcode::CompositeConstructU32x2, IrType::U32x2, {p.previous, p.lane});
    static_cast<void>(p.Load(IrOpcode::LoadBufferU32x2, IrType::U32x2, resource, 2u, previous));
    Require(p.Lower().loweredAccesses == 1u, "a two dword load through the wave scratch V# was not lowered");
    const auto lowered = p.Find(IrOpcode::LoadAddressU32);
    Require(lowered.size() == 2u, "a two dword load is not lowered to two dword loads");
    for (const IrValue* load : lowered) Require(load->Argument(load->ArgumentCount() - 1u)->Resolve() == p.active, "a lowered dword of a wide load does not run under the exec of the buffer load");
}

void CheckStoreTakesItsExec() {
    Program p;
    auto& resource = p.Resource(0u);
    static_cast<void>(p.builder.Emit(IrOpcode::StoreBufferU32, IrType::Void, {&resource, &p.builder.Constant(0u), &p.builder.Constant(16u), p.waveOffset, p.previous, p.active}, MemoryFlags{p.Memory(1u), 0x44u}));
    Require(p.Lower().loweredAccesses == 1u, "a store through the wave scratch V# was not lowered");
    const auto lowered = p.Find(IrOpcode::StoreAddressU32);
    Require(lowered.size() == 1u, "the lowered store is missing");
    Require(lowered.front()->Argument(lowered.front()->ArgumentCount() - 1u)->Resolve() == p.active, "the lowered store does not run under the exec of the buffer store");
    Require(lowered.front()->Argument(lowered.front()->ArgumentCount() - 2u)->Resolve() == p.previous, "the lowered store does not store the data of the buffer store");
}

void CheckType2Refused() {
    Program p;
    auto& resource = p.Resource(2u);
    static_cast<void>(p.Load(IrOpcode::LoadBufferU32, IrType::U32, resource, 1u, *p.previous));
    bool refused = false;
    try {
        static_cast<void>(p.Lower());
    } catch (const std::runtime_error&) {
        refused = true;
    }
    Require(refused, "a load through a TYPE 2 V# was lowered to a scratch read although it keeps its destination");
}

}

int main() {
    try {
        CheckLoadTakesItsExec();
        CheckWideLoadTakesItsExec();
        CheckStoreTakesItsExec();
        CheckType2Refused();
    } catch (const std::exception& error) {
        std::fprintf(stderr, "pixel scratch lowering: %s\n", error.what());
        return 1;
    }
    std::puts("pixel scratch lowering passed");
    return 0;
}
