#include "BdaAbi.hpp"
#include "Recompiler.hpp"
#include "ControlFlow/GraphBuilder.hpp"
#include "RdnaDecoder/RdnaInstructionDecoder.hpp"
#include "Translation/InstructionTranslator.hpp"
#include <spirv/unified1/spirv.hpp>
#include <algorithm>
#include <array>
#include <cstdint>
#include <cstdio>
#include <exception>
#include <initializer_list>
#include <span>
#include <stdexcept>
#include <string>
#include <string_view>
#include <vector>

namespace {

using namespace ShaderRecompiler;

constexpr std::uint32_t MoveM0Two = 0xbefc0382u;
constexpr std::uint32_t MoveM0GroupX = 0xbefc0304u;
constexpr std::uint32_t MoveV4One = 0x7e0802f2u;
constexpr std::uint32_t MoveV4Two = 0x7e0802f4u;
constexpr std::uint32_t MoveV5Two = 0x7e0a02f4u;
constexpr std::uint32_t MoveV6Four = 0x7e0c02f6u;
constexpr std::uint32_t MovrelsV1V4 = 0x7e028704u;
constexpr std::uint32_t MovreldV4V0 = 0x7e088500u;
constexpr std::uint32_t MoveV1V5 = 0x7e020305u;
constexpr std::uint32_t EndProgram = 0xbf810000u;
constexpr std::uint32_t MoveV2Zero = 0x7e040280u;
constexpr std::uint32_t MoveV3Zero = 0x7e060280u;
constexpr std::uint32_t WritelaneV4 = 0xd7610004u;
constexpr std::uint32_t FromS8Lane0 = 0x00010008u;
constexpr std::uint32_t ReadlaneS8 = 0xd7600008u;
constexpr std::uint32_t FromV4Lane0 = 0x00010104u;
constexpr std::uint32_t ImageSampleLz2d = 0xf09c0f08u;
constexpr std::uint32_t SampleV8V2S0S8 = 0x00400802u;
constexpr std::uint32_t AddV8V1V8 = 0x4a101101u;
constexpr std::uint32_t BufferStoreDword = 0xe0700000u;
constexpr std::uint32_t StoreV8WithS12 = 0x80030800u;
constexpr std::uint32_t AndM0GroupXOne = 0x877c8104u;
constexpr std::uint32_t MovreldV2V0 = 0x7e048500u;
constexpr std::uint32_t MoveS16Two = 0xbe900382u;
constexpr std::uint32_t FromS9Lane0 = 0x00010009u;
constexpr std::uint32_t FromS16Lane1 = 0x00010210u;
constexpr std::uint32_t CompareS4NotZero = 0xbf078004u;
constexpr std::uint32_t CompareS5NotZero = 0xbf078005u;
constexpr std::uint32_t BranchForwardTwo = 0xbf820002u;
constexpr std::uint32_t BranchForwardEight = 0xbf820008u;
constexpr std::uint32_t BranchForwardTwoOnScc = 0xbf850002u;
constexpr std::uint32_t BranchForwardThreeOnScc = 0xbf850003u;
constexpr std::uint32_t BranchForwardNineOnScc = 0xbf850009u;
constexpr std::uint32_t SubtractS16One = 0x80908110u;
constexpr std::uint32_t CompareS16NotZero = 0xbf078010u;
constexpr std::uint32_t BranchBackFourOnScc = 0xbf85fffcu;
constexpr std::uint32_t BranchBackFiveOnScc = 0xbf85fffbu;
constexpr std::uint32_t MovreldV4V4 = 0x7e088504u;
constexpr std::uint32_t MovreldV6V4 = 0x7e0c8504u;
constexpr std::uint32_t MoveV2V6 = 0x7e040306u;

struct Shape {
    std::size_t functionArrays = 0;
    std::uint32_t arrayLength = 0;
    std::size_t accessChains = 0;
    std::size_t selects = 0;
};

void Require(bool condition, const std::string& message) {
    if (!condition) throw std::runtime_error(message);
}

RecompileResult RecompileCompute(std::span<const std::uint32_t> code, std::span<const std::uint32_t> userData) {
    const std::array<std::uint32_t, 7> capabilities{spv::CapabilityShader, spv::CapabilityGroupNonUniform, spv::CapabilityGroupNonUniformBallot, spv::CapabilityGroupNonUniformVote, spv::CapabilityGroupNonUniformShuffle, spv::CapabilityInt64, spv::CapabilityPhysicalStorageBufferAddresses};
    const std::array<std::string_view, 2> extensions{"SPV_KHR_physical_storage_buffer", "SPV_KHR_8bit_storage"};
    RecompileRequest request{};
    request.shader = {ShaderStage::Compute, 0x20000u, code, 0, {}};
    request.context.waveSize = 32;
    request.context.userDataBaseRegister = 0;
    request.context.userData = userData;
    request.context.compute = ShaderComputeStageInfo{{64u, 1u, 1u}, 4u, {true, false, false}, false, 1u};
    request.target.vulkanVersion = 0x00403000u;
    request.target.spirvVersion = 0x00010600u;
    request.target.subgroupSize = 32;
    request.target.bdaAbiVersion = ShaderRecompiler::BdaAbi::Version;
    request.target.supportedCapabilities = capabilities;
    request.target.supportedExtensions = extensions;
    request.target.maxWorkgroupSize = {1024u, 1024u, 64u};
    request.target.maxWorkgroupInvocations = 1024;
    request.target.maxWorkgroupSharedMemoryBytes = 49152;
    request.layout = {0, 0, 0, 128};
    request.useCache = false;
    auto result = Recompile(request);
    Require(!result.spirv.empty(), "the relative-addressing program did not recompile");
    return result;
}

std::vector<std::uint32_t> RecompileProgram(std::span<const std::uint32_t> code, std::span<const std::uint32_t> userData) {
    const auto result = RecompileCompute(code, userData);
    return std::vector<std::uint32_t>(result.spirv.Words().begin(), result.spirv.Words().end());
}

std::uint32_t Samplers(const RecompileResult& result) {
    std::uint32_t samplers = 0;
    for (const auto& binding : result.bindings) {
        if (binding.kind == DescriptorKind::Sampler) samplers += binding.count;
    }
    return samplers;
}

std::vector<std::uint32_t> RecompileProgram(std::span<const std::uint32_t> code) {
    const std::array<std::uint32_t, 4> userData{0x10000000u, 0u, 0x40u, 0x31016facu};
    return RecompileProgram(code, userData);
}

Shape Scan(std::span<const std::uint32_t> words) {
    Shape shape;
    std::vector<std::pair<std::uint32_t, std::uint32_t>> constants;
    std::vector<std::pair<std::uint32_t, std::uint32_t>> arrays;
    std::vector<std::pair<std::uint32_t, std::uint32_t>> functionPointers;
    std::vector<std::uint32_t> windowVariables;
    for (std::size_t cursor = 5; cursor < words.size();) {
        const auto count = words[cursor] >> spv::WordCountShift;
        const auto op = static_cast<spv::Op>(words[cursor] & spv::OpCodeMask);
        Require(count != 0 && cursor + count <= words.size(), "truncated SPIR-V instruction");
        if (op == spv::OpConstant && count == 4) constants.emplace_back(words[cursor + 2], words[cursor + 3]);
        if (op == spv::OpTypeArray) arrays.emplace_back(words[cursor + 1], words[cursor + 3]);
        if (op == spv::OpTypePointer && words[cursor + 2] == spv::StorageClassFunction) functionPointers.emplace_back(words[cursor + 1], words[cursor + 3]);
        if (op == spv::OpVariable && words[cursor + 3] == spv::StorageClassFunction) {
            for (const auto& [pointer, pointee] : functionPointers) {
                if (pointer != words[cursor + 1]) continue;
                for (const auto& [array, length] : arrays) {
                    if (array != pointee) continue;
                    ++shape.functionArrays;
                    windowVariables.push_back(words[cursor + 2]);
                    for (const auto& [constant, value] : constants) {
                        if (constant == length) shape.arrayLength = value;
                    }
                }
            }
        }
        if (op == spv::OpAccessChain) {
            for (const auto variable : windowVariables) {
                if (words[cursor + 3] == variable) ++shape.accessChains;
            }
        }
        if (op == spv::OpSelect) ++shape.selects;
        cursor += count;
    }
    return shape;
}

std::size_t WindowStores(std::span<const std::uint32_t> words) {
    std::vector<std::uint32_t> functionPointers;
    std::vector<std::uint32_t> pointers;
    std::size_t stores = 0;
    const auto contains = [](const std::vector<std::uint32_t>& ids, std::uint32_t id) { return std::find(ids.begin(), ids.end(), id) != ids.end(); };
    for (std::size_t cursor = 5; cursor < words.size();) {
        const auto count = words[cursor] >> spv::WordCountShift;
        const auto op = static_cast<spv::Op>(words[cursor] & spv::OpCodeMask);
        Require(count != 0 && cursor + count <= words.size(), "truncated SPIR-V instruction");
        if (op == spv::OpTypePointer && words[cursor + 2] == spv::StorageClassFunction) functionPointers.push_back(words[cursor + 1]);
        if (op == spv::OpVariable && words[cursor + 3] == spv::StorageClassFunction && contains(functionPointers, words[cursor + 1])) pointers.push_back(words[cursor + 2]);
        if (op == spv::OpAccessChain && contains(pointers, words[cursor + 3])) pointers.push_back(words[cursor + 2]);
        if (op == spv::OpStore && contains(pointers, words[cursor + 1])) ++stores;
        cursor += count;
    }
    return stores;
}

std::size_t DynamicFunctionAccesses(std::span<const std::uint32_t> words) {
    std::vector<std::uint32_t> constants;
    std::vector<std::uint32_t> functionPointers;
    std::vector<std::uint32_t> variables;
    std::size_t dynamic = 0;
    const auto contains = [](const std::vector<std::uint32_t>& ids, std::uint32_t id) { return std::find(ids.begin(), ids.end(), id) != ids.end(); };
    for (std::size_t cursor = 5; cursor < words.size();) {
        const auto count = words[cursor] >> spv::WordCountShift;
        const auto op = static_cast<spv::Op>(words[cursor] & spv::OpCodeMask);
        Require(count != 0 && cursor + count <= words.size(), "truncated SPIR-V instruction");
        if (op == spv::OpConstant) constants.push_back(words[cursor + 2]);
        if (op == spv::OpTypePointer && words[cursor + 2] == spv::StorageClassFunction) functionPointers.push_back(words[cursor + 1]);
        if (op == spv::OpVariable && words[cursor + 3] == spv::StorageClassFunction && contains(functionPointers, words[cursor + 1])) variables.push_back(words[cursor + 2]);
        if (op == spv::OpAccessChain && count > 4 && contains(variables, words[cursor + 3])) {
            for (std::uint32_t index = 4; index < count; ++index) {
                if (!contains(constants, words[cursor + index])) {
                    ++dynamic;
                    break;
                }
            }
        }
        cursor += count;
    }
    return dynamic;
}

constexpr std::array<std::uint32_t, 34> WindowInit{
    0x34020086, 0x34060088, 0x4a140680, 0x4a160681, 0x4a180682, 0x4a1a0683, 0x4a1c0684, 0x4a1e0685,
    0x4a200686, 0x4a220687, 0x4a240688, 0x4a260689, 0x4a28068a, 0x4a2a068b, 0x4a2c068c, 0x4a2e068d,
    0x4a30068e, 0x4a32068f, 0x4a340690, 0x4a360691, 0x4a380692, 0x4a3a0693, 0x4a3c0694, 0x4a3e0695,
    0x4a400696, 0x4a420697, 0x4a440698, 0x4a460699, 0x4a48069a, 0x4a4a069b, 0x4a4c069c, 0x4a4e069d,
    0x4a50069e, 0x4a52069f,
};
constexpr std::uint32_t MoveM0BoundedS8 = 0x877c8308u;
constexpr std::uint32_t MoveM0S9 = 0xbefc0309u;
constexpr std::uint32_t MovrelsV4V10 = 0x7e08870au;

std::vector<std::uint32_t> NarrowingProgram(std::uint32_t unbounded) {
    std::vector<std::uint32_t> code(WindowInit.begin(), WindowInit.end());
    code.push_back(MoveM0BoundedS8);
    code.push_back(MovrelsV4V10);
    code.push_back(0xe0701ffcu);
    code.push_back(0x80010401u);
    code.push_back(MoveM0S9);
    for (std::uint32_t read = 0; read < unbounded; ++read) {
        const std::uint32_t destination = 42u + read % 100u;
        code.push_back((MovrelsV4V10 & ~(0xffu << 17u)) | (destination << 17u));
        code.push_back(0xe0701000u | ((read * 4u) & 0xfffu));
        code.push_back(0x80010001u | destination << 8u);
    }
    code.push_back(EndProgram);
    return code;
}

std::vector<std::uint32_t> RecompileNarrowing(std::uint32_t unbounded) {
    std::array<std::uint32_t, 10> userData{0u, 0u, 0u, 0u, 0x10000000u, 0u, 0x40u, 0x31016facu, 3u, 5u};
    return RecompileProgram(NarrowingProgram(unbounded), userData);
}

struct Narrowing {
    std::uint32_t functionVariables = 0;
    std::uint32_t switchCases = 0;
};

Narrowing ScanNarrowing(std::span<const std::uint32_t> words) {
    Narrowing result;
    for (std::size_t cursor = 5; cursor < words.size();) {
        const auto count = words[cursor] >> spv::WordCountShift;
        const auto op = static_cast<spv::Op>(words[cursor] & spv::OpCodeMask);
        Require(count != 0 && cursor + count <= words.size(), "truncated SPIR-V instruction");
        if (op == spv::OpVariable && words[cursor + 3] == spv::StorageClassFunction) ++result.functionVariables;
        if (op == spv::OpSwitch) result.switchCases += (count - 3u) / 2u;
        cursor += count;
    }
    return result;
}

IrProgram TranslateStage(ShaderStageKind stage, std::uint32_t waveSize, std::uint32_t base = 0u, std::uint32_t fetchStart = 0u, std::uint32_t fetchCount = 0u) {
    ShaderComputeInputInfo compute{};
    compute.threadIdsNum = 3;
    compute.threadsNum[0] = waveSize;
    ShaderVertexInputInfo vertex{};
    vertex.mesh.threadsNum[0] = waveSize;
    vertex.mesh.inputPrimitive = 1u;
    vertex.mesh.primitivesPerGroup = 1u;
    vertex.mesh.verticesPerGroup = 1u;
    vertex.mesh.esgsItemSize = 1u;
    ShaderPixelInputInfo pixel{};
    std::uint32_t next = 0u;
    for (const auto input : {PixelInput::PerspectiveCenter, PixelInput::PerspectiveCentroid, PixelInput::LinearCenter, PixelInput::LinearCentroid,
                            PixelInput::PositionX, PixelInput::PositionY, PixelInput::PositionZ, PixelInput::PositionW,
                            PixelInput::FrontFace, PixelInput::Ancillary, PixelInput::LineStipple, PixelInput::PositionFixedPoint}) {
        pixel.psInputVgpr[static_cast<std::uint32_t>(input)] = next;
        next += PixelInputVgprCount(input);
    }
    std::vector<std::uint32_t> code{MoveM0Two};
    if (fetchCount != 0u) {
        code.push_back(0xbe802102u);
        code.push_back(0x7e008700u | base);
        code.push_back(0x7e1002f2u);
        vertex.resourcesNum = 1;
        vertex.resourcesDst[0] = {static_cast<int>(fetchStart), static_cast<int>(fetchCount), 0, 0u};
    }
    code.push_back(0x7e008700u | base);
    code.push_back(EndProgram);
    const auto decoded = RdnaInstructionDecoder{}.Decode(code);
    if (fetchCount != 0u) {
        const auto& call = decoded.instructions.at(1);
        Require(call.op == RdnaOpcode::SSwappcB64 && call.family == RdnaInstructionFamily::SOP1 && call.opcodeId == 0x21u &&
                call.destination.kind == RdnaOperandKind::ScalarRegister && call.destination.reg == 0u &&
                call.source0.kind == RdnaOperandKind::ScalarRegister && call.source0.reg == 2u,
                "external fetch fixture did not decode s_swappc_b64 s[0:1], s[2:3]");
    }
    const SwappcInfo swappc{fetchCount != 0u, 0u, 8u};
    const auto graph = GraphBuilder{}.Build(decoded, &swappc);
    Require(graph.hasFetchCall == (fetchCount != 0u), "stage fixture did not identify its external fetch call");
    TranslateOptions options{};
    options.stage = stage;
    options.waveSize = waveSize;
    options.userDataCount = 8u;
    options.inputInfo = {&vertex, &pixel, &compute};
    return InstructionTranslator{}.Translate(decoded, graph, options);
}

void RequireWindow(const IrProgram& program, std::uint32_t base, std::uint32_t limit, std::span<const std::uint32_t> initialized) {
    Require(program.Metadata().vectorWindowBase == base && program.Metadata().vectorWindowSize == limit - base, "relative window does not include exactly the initialized stage registers");
    std::array<bool, NumVectorRegs> stored{};
    for (const auto* instruction : program.BlockOrder().front()->Instructions()) {
        if (instruction->Opcode() == IrOpcode::StoreVectorWindow) {
            Require(instruction->Argument(0)->HasImmediate(), "stage input uses a dynamic window index");
            const auto index = base + instruction->Argument(0)->ImmediateU32();
            Require(index < limit, "stage input lies past the window");
            stored[index] = true;
        } else if (instruction->Opcode() == IrOpcode::SetVectorRegister) {
            const auto index = instruction->Argument(0)->Register().index;
            Require(index < base || !program.Metadata().vectorWindowIndexedWrites, "stage input escaped the relative window into SSA");
            if (index < base) stored[index] = true;
        }
    }
    for (const auto index : initialized) Require(stored[index], "stage input v" + std::to_string(index) + " was not initialized");
    bool bounded = false;
    for (const auto& block : program.Blocks()) {
        for (const auto* instruction : block->Instructions()) {
            if (instruction->Opcode() == IrOpcode::ULessThan32 && instruction->Argument(1)->HasImmediate() && instruction->Argument(1)->ImmediateU32() == limit - base) bounded = true;
        }
    }
    Require(bounded, "relative access did not use the final stage window bound");
}

IrProgram TranslateCompute(const std::vector<std::uint32_t>& code) {
    ShaderComputeInputInfo compute{};
    compute.threadIdsNum = 1;
    compute.threadsNum[0] = 32u;
    const auto decoded = RdnaInstructionDecoder{}.Decode(code);
    const SwappcInfo swappc{false, 0u, 8u};
    const auto graph = GraphBuilder{}.Build(decoded, &swappc);
    TranslateOptions options{};
    options.stage = ShaderStageKind::Compute;
    options.waveSize = 32u;
    options.userDataCount = 8u;
    options.inputInfo = {nullptr, nullptr, &compute};
    return InstructionTranslator{}.Translate(decoded, graph, options);
}

template<typename TAction>
bool RunStage(const char* name, TAction action) {
    try {
        action();
        std::printf("vector window stage inputs: %s passed\n", name);
        return true;
    } catch (const std::exception& error) {
        std::fprintf(stderr, "vector window stage inputs: %s: %s\n", name, error.what());
        return false;
    }
}

bool StageInputs() {
    bool passed = true;
    const auto stage = [&](const char* name, ShaderStageKind kind, std::uint32_t limit, std::initializer_list<std::uint32_t> initialized) {
        passed &= RunStage(name, [&] {
            for (const auto wave : {32u, 64u}) RequireWindow(TranslateStage(kind, wave), 0u, limit, {initialized.begin(), initialized.size()});
        });
    };
    stage("compute", ShaderStageKind::Compute, 3u, {0u, 1u, 2u});
    stage("vertex", ShaderStageKind::Vertex, 9u, {5u, 8u});
    stage("local", ShaderStageKind::Local, 6u, {2u, 3u, 5u});
    stage("tessellation control", ShaderStageKind::TessellationControl, 2u, {0u, 1u});
    stage("tessellation evaluation", ShaderStageKind::TessellationEvaluation, 9u, {0u, 5u, 6u, 7u, 8u});
    stage("mesh", ShaderStageKind::Mesh, 9u, {0u, 1u, 2u, 3u, 4u, 5u, 6u, 7u, 8u});
    stage("pixel", ShaderStageKind::Pixel, 16u, {0u, 1u, 2u, 3u, 4u, 5u, 6u, 7u, 8u, 9u, 10u, 11u, 12u, 13u, 14u, 15u});
    passed &= RunStage("SSA prefix", [] {
        const std::array<std::uint32_t, 3> local{2u, 3u, 5u};
        const std::array<std::uint32_t, 2> vertex{5u, 8u};
        for (const auto wave : {32u, 64u}) {
            RequireWindow(TranslateStage(ShaderStageKind::Local, wave, 4u), 4u, 6u, local);
            RequireWindow(TranslateStage(ShaderStageKind::Vertex, wave, 16u), 16u, 17u, vertex);
        }
    });
    passed &= RunStage("external fetch", [] {
        const std::array<std::uint32_t, 2> vertex{5u, 8u};
        for (const auto wave : {32u, 64u}) {
            for (const auto start : {20u, 252u}) {
                for (const auto count : {1u, 2u, 3u, 4u}) {
                    const auto program = TranslateStage(ShaderStageKind::Vertex, wave, 0u, start, count);
                    RequireWindow(program, 0u, start + count, vertex);
                    std::uint32_t fetched = 0u;
                    std::uint32_t boundedReads = 0u;
                    for (const auto& block : program.Blocks()) {
                        for (const auto* instruction : block->Instructions()) {
                            if (instruction->Opcode() == IrOpcode::StoreVectorWindow) {
                                const auto* value = instruction->Argument(1);
                                if (value->Opcode() == IrOpcode::SelectU32) value = value->Argument(1);
                                if (value->Opcode() == IrOpcode::GetAttribute) {
                                    Require(instruction->Argument(0)->ImmediateU32() == start + fetched && value->Argument(1)->ImmediateU32() == fetched,
                                            "external fetch did not initialize its entire window span");
                                    ++fetched;
                                }
                            }
                            if (instruction->Opcode() == IrOpcode::ULessThan32 && instruction->Argument(1)->HasImmediate() && instruction->Argument(1)->ImmediateU32() == start + count) ++boundedReads;
                        }
                    }
                    Require(fetched == count && boundedReads == 2u, "relative accesses to the external fetch disagree about the window");
                }
            }
        }
    });
    if (passed) std::puts("Vector window stage input and fetch tests passed");
    return passed;
}

bool run(const char* name, bool (*test)()) {
    try {
        if (test()) return true;
        std::fprintf(stderr, "%s\n", name);
    } catch (const std::exception& error) {
        std::fprintf(stderr, "%s: %s\n", name, error.what());
    }
    return false;
}

}

int main(int argc, char** argv) {
    if (argc == 2 && std::string_view(argv[1]) == "--stage-inputs-only") return StageInputs() ? 0 : 1;
    if (argc != 1) return 2;
    bool passed = true;

    passed &= run("observable relative reads and writes index a function-scope window", [] {
        const std::array<std::uint32_t, 12> code{MoveM0GroupX, MoveV4One, MoveV5Two, MoveV6Four, MovrelsV1V4,
            0xe0700000u, 0x80000100u, MovreldV4V0, MoveV1V5, 0xe0700004u, 0x80000100u, EndProgram};
        const auto shape = Scan(RecompileProgram(code));
        if (shape.functionArrays != 1 || shape.arrayLength != 3 || shape.accessChains < 2) std::fprintf(stderr, "  window shape: arrays %zu length %u access chains %zu selects %zu\n", shape.functionArrays, shape.arrayLength, shape.accessChains, shape.selects);
        return shape.functionArrays == 1 && shape.arrayLength == 3 && shape.accessChains >= 2;
    });

    passed &= run("a program without relative addressing keeps its registers in SSA values", [] {
        const std::array<std::uint32_t, 7> code{MoveV4One, MoveV5Two, MoveV6Four, MoveV1V5, 0xe0700000u, 0x80000100u, EndProgram};
        const auto shape = Scan(RecompileProgram(code));
        return shape.functionArrays == 0 && shape.accessChains == 0;
    });

    passed &= run("relative writes confined to a loop keep the registers outside the loop out of the window", [] {
        const std::vector<std::uint32_t> code{MoveV4One, MoveV5Two, MoveV6Four, MoveM0GroupX, MoveS16Two, MovrelsV1V4, MovreldV4V0, SubtractS16One, CompareS16NotZero, BranchBackFiveOnScc, MoveV1V5, 0xe0700000u, 0x80000100u, EndProgram};
        const auto program = TranslateCompute(code);
        const auto& metadata = program.Metadata();
        std::size_t directWrites = 0;
        std::size_t relativeReads = 0;
        for (const auto& block : program.Blocks()) {
            for (const auto* instruction : block->Instructions()) {
                if (instruction->Opcode() == IrOpcode::SetVectorRegister && instruction->Argument(0)->Register().index >= metadata.vectorWindowBase) ++directWrites;
                if (instruction->Opcode() == IrOpcode::LoadVectorWindow && !instruction->Argument(0)->Resolve()->HasImmediate()) ++relativeReads;
            }
        }
        if (!metadata.vectorWindowIndexedWrites || directWrites < 3u || relativeReads == 0u) std::fprintf(stderr, "  window base %u, indexed writes %d, direct window register writes %zu, relative reads %zu\n", metadata.vectorWindowBase, metadata.vectorWindowIndexedWrites, directWrites, relativeReads);
        return metadata.vectorWindowIndexedWrites && directWrites >= 3u && relativeReads != 0u;
    });

    passed &= run("a sampler dword spilled into a window register with ordinary writes keeps its definition past a relative write", [] {
        const std::array<std::uint32_t, 16> userData{};
        const std::array<std::uint32_t, 14> spilled{AndM0GroupXOne, MoveV2Zero, MoveV3Zero, MoveV4One, WritelaneV4, FromS8Lane0, MovreldV2V0, ReadlaneS8, FromV4Lane0, ImageSampleLz2d, SampleV8V2S0S8, BufferStoreDword, StoreV8WithS12, EndProgram};
        return Scan(RecompileProgram(spilled, userData)).functionArrays == 1;
    });

    passed &= run("a sampler dword spilled into a window register and overwritten by an ordinary write before its v_readlane stays a run-time value", [] {
        const std::array<std::uint32_t, 16> userData{};
        const std::array<std::uint32_t, 14> overwritten{AndM0GroupXOne, MoveV2Zero, MoveV3Zero, WritelaneV4, FromS8Lane0, MovreldV2V0, MoveV4One, ReadlaneS8, FromV4Lane0, ImageSampleLz2d, SampleV8V2S0S8, BufferStoreDword, StoreV8WithS12, EndProgram};
        try {
            RecompileProgram(overwritten, userData);
        } catch (const std::exception& error) {
            return std::string_view(error.what()).find("GetSamplerResource dword 0 is not a valid runtime value; chain: ReadLane(LoadVectorWindow(Immediate), Immediate)") != std::string_view::npos;
        }
        return false;
    });

    passed &= run("a sampler dword spilled into a window register before a loop entered at its condition keeps its definition past the loop's relative write", [] {
        const std::array<std::uint32_t, 16> userData{};
        const std::array<std::uint32_t, 18> code{AndM0GroupXOne, MoveV2Zero, MoveV3Zero, WritelaneV4, FromS8Lane0, MoveS16Two, BranchForwardTwo, MovreldV2V0, SubtractS16One, CompareS16NotZero, BranchBackFourOnScc, ReadlaneS8, FromV4Lane0, ImageSampleLz2d, SampleV8V2S0S8, BufferStoreDword, StoreV8WithS12, EndProgram};
        return Scan(RecompileProgram(code, userData)).functionArrays == 1;
    });

    passed &= run("a sampler dword spilled into a window register with ordinary writes before a loop entered at its condition keeps its definition past the loop's relative write", [] {
        const std::array<std::uint32_t, 16> userData{};
        const std::array<std::uint32_t, 19> code{AndM0GroupXOne, MoveV2Zero, MoveV3Zero, MoveV4One, WritelaneV4, FromS8Lane0, MoveS16Two, BranchForwardTwo, MovreldV2V0, SubtractS16One, CompareS16NotZero, BranchBackFourOnScc, ReadlaneS8, FromV4Lane0, ImageSampleLz2d, SampleV8V2S0S8, BufferStoreDword, StoreV8WithS12, EndProgram};
        return Scan(RecompileProgram(code, userData)).functionArrays == 1;
    });

    passed &= run("a sampler dword spilled before a loop that spills its counter beside it keeps its definition past a later relative write", [] {
        const std::array<std::uint32_t, 16> userData{};
        const std::array<std::uint32_t, 19> code{AndM0GroupXOne, MoveV2Zero, MoveV3Zero, WritelaneV4, FromS8Lane0, MoveS16Two, WritelaneV4, FromS16Lane1, SubtractS16One, CompareS16NotZero, BranchBackFiveOnScc, MovreldV2V0, ReadlaneS8, FromV4Lane0, ImageSampleLz2d, SampleV8V2S0S8, BufferStoreDword, StoreV8WithS12, EndProgram};
        const auto result = RecompileCompute(code, userData);
        if (result.windowLaneGuards != 1u || Samplers(result) != 1u) std::fprintf(stderr, "  %u checked relative writes, %u samplers\n", result.windowLaneGuards, Samplers(result));
        return result.windowLaneGuards == 1u && Samplers(result) == 1u;
    });

    passed &= run("a sampler dword spilled with another value on each side of a branch keeps both past a later relative write", [] {
        const std::array<std::uint32_t, 16> userData{};
        const std::array<std::uint32_t, 18> code{AndM0GroupXOne, MoveV2Zero, MoveV3Zero, CompareS4NotZero, BranchForwardThreeOnScc, WritelaneV4, FromS8Lane0, BranchForwardTwo, WritelaneV4, FromS9Lane0, MovreldV2V0, ReadlaneS8, FromV4Lane0, ImageSampleLz2d, SampleV8V2S0S8, BufferStoreDword, StoreV8WithS12, EndProgram};
        const auto result = RecompileCompute(code, userData);
        if (result.windowLaneGuards != 1u || Samplers(result) != 2u) std::fprintf(stderr, "  %u checked relative writes, %u samplers\n", result.windowLaneGuards, Samplers(result));
        return result.windowLaneGuards == 1u && Samplers(result) == 2u;
    });

    passed &= run("a sampler dword spilled on one side of a branch over an ordinary write stays a run-time value past a later relative write", [] {
        const std::array<std::uint32_t, 16> userData{};
        const std::array<std::uint32_t, 16> code{AndM0GroupXOne, MoveV2Zero, MoveV3Zero, MoveV4One, CompareS4NotZero, BranchForwardTwoOnScc, WritelaneV4, FromS8Lane0, MovreldV2V0, ReadlaneS8, FromV4Lane0, ImageSampleLz2d, SampleV8V2S0S8, BufferStoreDword, StoreV8WithS12, EndProgram};
        try {
            RecompileCompute(code, userData);
        } catch (const std::exception& error) {
            return std::string_view(error.what()).find("GetSamplerResource dword 0 is not a valid runtime value; chain: ReadLane(LoadVectorWindow(Immediate), Immediate)") != std::string_view::npos;
        }
        return false;
    });

    passed &= run("a sampler dword spilled on two sides of each of two branches stays a run-time value where relative writes of both reach it", [] {
        const std::array<std::uint32_t, 16> userData{};
        const std::array<std::uint32_t, 30> code{AndM0GroupXOne, MoveV2Zero, MoveV3Zero, CompareS4NotZero, BranchForwardNineOnScc, CompareS5NotZero, BranchForwardThreeOnScc, WritelaneV4, FromS8Lane0, BranchForwardTwo, WritelaneV4, FromS9Lane0, MovreldV2V0, BranchForwardEight, CompareS5NotZero, BranchForwardThreeOnScc, WritelaneV4, FromS9Lane0, BranchForwardTwo, WritelaneV4, FromS8Lane0, MovreldV2V0, MovreldV2V0, ReadlaneS8, FromV4Lane0, ImageSampleLz2d, SampleV8V2S0S8, BufferStoreDword, StoreV8WithS12, EndProgram};
        try {
            RecompileCompute(code, userData);
        } catch (const std::exception& error) {
            return std::string_view(error.what()).find("GetSamplerResource dword 0 is not a valid runtime value; chain: ReadLane(LoadVectorWindow(Immediate), Immediate)") != std::string_view::npos;
        }
        return false;
    });

    passed &= run("a sampler dword spilled into a relatively read register keeps its definition through v_readlane", [] {
        const std::array<std::uint32_t, 14> code{MoveM0GroupX, MoveV2Zero, MoveV3Zero, WritelaneV4, FromS8Lane0, MovrelsV1V4, ReadlaneS8, FromV4Lane0, ImageSampleLz2d, SampleV8V2S0S8, AddV8V1V8, BufferStoreDword, StoreV8WithS12, EndProgram};
        const std::array<std::uint32_t, 16> userData{};
        const auto shape = Scan(RecompileProgram(code, userData));
        return shape.functionArrays == 1;
    });

    passed &= run("a window register written twice before a relative read keeps only its last window store", [] {
        const std::array<std::uint32_t, 9> overwritten{MoveM0GroupX, MoveV4One, MoveV4Two, MoveV5Two, MoveV6Four, MovrelsV1V4, 0xe0700000u, 0x80000100u, EndProgram};
        const std::array<std::uint32_t, 8> once{MoveM0GroupX, MoveV4Two, MoveV5Two, MoveV6Four, MovrelsV1V4, 0xe0700000u, 0x80000100u, EndProgram};
        const auto twice = WindowStores(RecompileProgram(overwritten));
        const auto single = WindowStores(RecompileProgram(once));
        if (twice != single || single < 3u) std::fprintf(stderr, "  window stores: written twice %zu, written once %zu\n", twice, single);
        return twice == single && single >= 3u;
    });

    passed &= run("a window with a few unproven relative reads keeps its unindexed slots out of the array", [] {
        const auto few = ScanNarrowing(RecompileNarrowing(2));
        if (few.functionVariables <= 8u || few.switchCases == 0u) std::fprintf(stderr, "  two unproven reads: %u function variables, %u switch cases\n", few.functionVariables, few.switchCases);
        return few.functionVariables > 8u && few.switchCases != 0u;
    });

    passed &= run("a window with hundreds of unproven relative reads does not grow a switch for each of them", [] {
        const auto many = ScanNarrowing(RecompileNarrowing(300));
        const auto few = ScanNarrowing(RecompileNarrowing(2));
        if (many.switchCases > 4096u || many.functionVariables >= few.functionVariables) std::fprintf(stderr, "  300 unproven reads: %u function variables, %u switch cases (2 reads: %u, %u)\n", many.functionVariables, many.switchCases, few.functionVariables, few.switchCases);
        return many.switchCases <= 4096u && many.functionVariables < few.functionVariables;
    });

    passed &= run("a window whose relative reads each take one of a few indexes reads only constant slots", [] {
        const auto bounded = DynamicFunctionAccesses(RecompileNarrowing(0));
        const auto unbounded = DynamicFunctionAccesses(RecompileNarrowing(2));
        if (bounded != 0u || unbounded == 0u) std::fprintf(stderr, "  dynamic window accesses: %zu with only a masked index, %zu with two unproven reads\n", bounded, unbounded);
        return bounded == 0u && unbounded != 0u;
    });

    passed &= run("an indexed write above the window base keeps direct accesses to lower registers in SSA values", [] {
        const std::vector<std::uint32_t> code{MoveM0GroupX, MoveV4One, MoveV5Two, MoveV6Four, MovrelsV1V4, MovreldV6V4, MoveV1V5, MoveV2V6,
            0xe0700000u, 0x80000100u, 0xe0700004u, 0x80000200u, EndProgram};
        const auto program = TranslateCompute(code);
        const auto& metadata = program.Metadata();
        std::size_t directReads = 0;
        std::size_t routedReads = 0;
        std::size_t windowWrites = 0;
        for (const auto& block : program.Blocks()) {
            for (const auto* instruction : block->Instructions()) {
                if (instruction->Opcode() == IrOpcode::GetVectorRegister && instruction->Argument(0)->Register().index == 5u) ++directReads;
                if (instruction->Opcode() == IrOpcode::LoadVectorWindow && instruction->Argument(0)->Resolve()->HasImmediate() && instruction->Argument(0)->Resolve()->ImmediateU32() == 2u) ++routedReads;
                if (instruction->Opcode() == IrOpcode::StoreVectorWindow && instruction->Argument(0)->Resolve()->HasImmediate() && instruction->Argument(0)->Resolve()->ImmediateU32() == 1u) ++windowWrites;
            }
        }
        if (!metadata.vectorWindowIndexedWrites || metadata.vectorWindowBase != 4u || metadata.vectorWindowIndexedWriteSlot != 2u || directReads == 0u || routedReads == 0u || windowWrites == 0u)
            std::fprintf(stderr, "  window base %u indexed write slot %u, direct v5 reads %zu, windowed v6 reads %zu, windowed v5 writes %zu\n", metadata.vectorWindowBase, metadata.vectorWindowIndexedWriteSlot, directReads, routedReads, windowWrites);
        return metadata.vectorWindowIndexedWrites && metadata.vectorWindowBase == 4u && metadata.vectorWindowIndexedWriteSlot == 2u && directReads != 0u && routedReads != 0u && windowWrites != 0u;
    });

    passed &= run("direct accesses below a window's lowest relative write shrink its SPIR-V against one whose relative write spans the window", [] {
        const std::array<std::uint32_t, 13> highWrite{MoveM0GroupX, MoveV4One, MoveV5Two, MoveV6Four, MovrelsV1V4, MovreldV6V4, MoveV1V5, MoveV2V6,
            0xe0700000u, 0x80000100u, 0xe0700004u, 0x80000200u, EndProgram};
        std::array<std::uint32_t, 13> lowWrite = highWrite;
        lowWrite[5] = MovreldV4V4;
        const auto high = RecompileProgram(highWrite);
        const auto low = RecompileProgram(lowWrite);
        const auto highShape = Scan(high);
        const auto lowShape = Scan(low);
        if (highShape.functionArrays != 1u || lowShape.functionArrays != 1u || highShape.accessChains > lowShape.accessChains || high.size() >= low.size())
            std::fprintf(stderr, "  relative write at v6: %zu arrays, %zu access chains, %zu words; at v4: %zu arrays, %zu access chains, %zu words\n", highShape.functionArrays, highShape.accessChains, high.size(), lowShape.functionArrays, lowShape.accessChains, low.size());
        return highShape.functionArrays == 1u && lowShape.functionArrays == 1u && highShape.accessChains <= lowShape.accessChains && high.size() < low.size();
    });

    passed &= run("a direct access under a relative write's base register stays in SSA inside the write's loop", [] {
        const std::vector<std::uint32_t> code{MoveV4One, MoveV5Two, MoveV6Four, MoveM0GroupX, MoveS16Two, MovrelsV1V4, MovreldV6V4, MoveV1V5, SubtractS16One, CompareS16NotZero, BranchBackFiveOnScc, 0xe0700000u, 0x80000100u, EndProgram};
        const auto program = TranslateCompute(code);
        const auto& metadata = program.Metadata();
        bool loopSsaRead = false;
        for (const auto& block : program.Blocks()) {
            const bool relative = std::any_of(block->Instructions().begin(), block->Instructions().end(), [](const IrValue* instruction) {
                return instruction->Opcode() == IrOpcode::LoadVectorWindow && !instruction->Argument(0)->Resolve()->HasImmediate();
            });
            if (!relative) continue;
            for (const auto* instruction : block->Instructions())
                if (instruction->Opcode() == IrOpcode::GetVectorRegister && instruction->Argument(0)->Register().index == 5u) loopSsaRead = true;
        }
        if (!metadata.vectorWindowIndexedWrites || metadata.vectorWindowIndexedWriteSlot != 2u || !loopSsaRead)
            std::fprintf(stderr, "  indexed write slot %u, ssa read of v5 in the relative block: %d\n", metadata.vectorWindowIndexedWriteSlot, loopSsaRead);
        return metadata.vectorWindowIndexedWrites && metadata.vectorWindowIndexedWriteSlot == 2u && loopSsaRead;
    });

    if (passed) std::puts("Vector window shape and SSA control tests passed");
    return passed ? 0 : 1;
}
