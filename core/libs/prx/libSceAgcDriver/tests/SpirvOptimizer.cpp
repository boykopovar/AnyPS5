#include "SpirvBackend/SpirvOptimizer.hpp"
#include "SpirvBackend/SpirvSpecialization.hpp"
#include <spirv-tools/libspirv.hpp>
#include <spirv/unified1/spirv.hpp>
#include <array>
#include <cstdio>
#include <cstdlib>
#include <exception>
#include <map>
#include <optional>
#include <set>
#include <string>
#include <utility>
#include <vector>

namespace {

int failures = 0;
constexpr std::uint32_t Vulkan11 = 0x00401000u;
constexpr std::uint32_t Vulkan13 = 0x00403000u;
constexpr std::uint32_t Spirv11 = 0x00010100u;
constexpr std::uint32_t Spirv13 = 0x00010300u;
constexpr std::uint32_t Spirv16 = 0x00010600u;

void check(bool condition, const std::string& message) {
    if (!condition) {
        std::fprintf(stderr, "%s\n", message.c_str());
        ++failures;
    }
}

struct NarrowType {
    const char* name;
    unsigned width;
    bool signedInteger;
    bool floating;
    const char* arithmeticCapability;
    const char* unrelatedCapability;
};

constexpr std::array Types{
    NarrowType{"u8", 8, false, false, "Int8", "Int16"},
    NarrowType{"i8", 8, true, false, "Int8", "Int16"},
    NarrowType{"u16", 16, false, false, "Int16", "Int8"},
    NarrowType{"i16", 16, true, false, "Int16", "Int8"},
    NarrowType{"f16", 16, false, true, "Float16", "Int8"},
};

enum class ArithmeticSupport { StorageOnly, Explicit, ImpliedInt8 };

std::string moduleSource(const NarrowType& type, bool vector, ArithmeticSupport support) {
    const auto width = std::to_string(type.width);
    const std::string typeOp = type.floating ? "OpTypeFloat " : "OpTypeInt ";
    const std::string signedness = type.floating ? "" : (type.signedInteger ? " 1" : " 0");
    const std::string conversion = type.floating ? "OpFConvert" : (type.signedInteger ? "OpSConvert" : "OpUConvert");
    const std::string wide = type.floating || type.signedInteger ? "%wide" : "%index";
    std::string text = "OpCapability Shader\nOpCapability ";
    text += type.width == 8 ? "StorageBuffer8BitAccess\n" : "StorageBuffer16BitAccess\n";
    text += "OpCapability " + std::string(type.unrelatedCapability) + "\n";
    if (support == ArithmeticSupport::Explicit) text += "OpCapability " + std::string(type.arithmeticCapability) + "\n";
    if (support == ArithmeticSupport::ImpliedInt8) {
        text += "OpCapability DotProductInput4x8BitKHR\nOpExtension \"SPV_KHR_integer_dot_product\"\n";
    }
    text += type.width == 8 ? "OpExtension \"SPV_KHR_8bit_storage\"\n" : "OpExtension \"SPV_KHR_16bit_storage\"\n";
    text += R"(OpExtension "SPV_KHR_storage_buffer_storage_class"
OpMemoryModel Logical GLSL450
OpEntryPoint GLCompute %main "main"
OpExecutionMode %main LocalSize 1 1 1
OpDecorate %block Block
OpMemberDecorate %block 0 Offset 0
OpDecorate %buffer DescriptorSet 0
OpDecorate %buffer Binding 0
%void = OpTypeVoid
%function = OpTypeFunction %void
%index = OpTypeInt 32 0
%zero = OpConstant %index 0
)";
    if (wide == "%wide") text += "%wide = " + typeOp + "32" + signedness + "\n";
    text += "%small = " + typeOp + width + signedness + "\n";
    text += "%zeroValue = OpConstant " + wide + " 0\n";
    text += "%value = OpConstant " + wide + " " + std::string(type.floating ? "1.5" : (type.signedInteger ? "-257" : "257")) + "\n";
    if (vector) {
        text += "%wideValue = OpTypeVector " + wide + " 2\n%narrow = OpTypeVector %small 2\n";
        text += "%input = OpConstantComposite %wideValue %zeroValue %value\n";
    }
    const std::string narrow = vector ? "%narrow" : "%small";
    text += "%block = OpTypeStruct " + narrow + "\n";
    text += "%blockPointer = OpTypePointer StorageBuffer %block\n";
    text += "%pointer = OpTypePointer StorageBuffer " + narrow + "\n";
    text += R"(%buffer = OpVariable %blockPointer StorageBuffer
%main = OpFunction %void None %function
%entry = OpLabel
%address = OpAccessChain %pointer %buffer %zero
%dead = OpIAdd %index %zero %zero
)";
    if (vector) {
        text += "%converted = " + conversion + " " + narrow + " %input\n";
        text += "OpStore %address %converted\n";
    } else {
        text += "%convertedZero = " + conversion + " " + narrow + " %zeroValue\n";
        text += "OpStore %address %convertedZero\n";
        text += "%converted = " + conversion + " " + narrow + " %value\n";
        text += "OpStore %address %converted\n";
    }
    return text + "OpReturn\nOpFunctionEnd\n";
}

std::vector<std::uint32_t> assemble(const std::string& source, std::uint32_t options = SPV_TEXT_TO_BINARY_OPTION_NONE) {
    spvtools::SpirvTools tools(SPV_ENV_VULKAN_1_1);
    tools.SetMessageConsumer([](spv_message_level_t, const char*, const spv_position_t&, const char* message) {
        std::fprintf(stderr, "SPIRV-Tools: %s\n", message);
    });
    std::vector<std::uint32_t> words;
    check(tools.Assemble(source, &words, options), "test shader did not assemble");
    return words;
}

std::size_t opcodeCount(const std::vector<std::uint32_t>& words, spv::Op opcode) {
    std::size_t count = 0;
    for (std::size_t offset = 5; offset < words.size(); offset += words[offset] >> spv::WordCountShift) {
        if ((words[offset] & spv::OpCodeMask) == static_cast<std::uint32_t>(opcode)) ++count;
    }
    return count;
}

std::set<std::uint32_t> capabilities(const std::vector<std::uint32_t>& words) {
    std::set<std::uint32_t> result;
    for (std::size_t offset = 5; offset < words.size(); offset += words[offset] >> spv::WordCountShift) {
        if ((words[offset] & spv::OpCodeMask) == spv::OpCapability) result.insert(words[offset + 1]);
    }
    return result;
}

std::vector<std::uint32_t> swapByteOrder(std::vector<std::uint32_t> words) {
    for (auto& word : words) {
        word = (word >> 24u) | ((word & 0x00ff0000u) >> 8u) |
               ((word & 0x0000ff00u) << 8u) | (word << 24u);
    }
    return words;
}

void testNarrowConversions(bool optimizationEnabled) {
    spvtools::SpirvTools validator(SPV_ENV_VULKAN_1_1);
    for (const auto& type : Types) {
        for (const bool vector : {false, true}) {
            for (const auto support : {ArithmeticSupport::StorageOnly, ArithmeticSupport::Explicit, ArithmeticSupport::ImpliedInt8}) {
                if (support == ArithmeticSupport::ImpliedInt8 && (type.width != 8 || !vector)) continue;
                const bool arithmetic = support != ArithmeticSupport::StorageOnly;
                const std::string name = std::string(type.name) + (vector ? " vector" : " scalar") +
                    (support == ArithmeticSupport::ImpliedInt8 ? " implied Int8" : (arithmetic ? " arithmetic" : " storage only"));
                auto native = assemble(moduleSource(type, vector, support));
                for (const auto& [version, swapped] : {std::pair{Spirv13, false}, std::pair{Spirv11, false}, std::pair{Spirv11, true}}) {
                    native[1] = version;
                    const auto input = swapped ? swapByteOrder(native) : native;
                    const auto label = name + (version == Spirv13 ? " SPIR-V 1.3" : " SPIR-V 1.1") + (swapped ? " swapped" : " native");
                    if (!validator.Validate(input)) {
                        check(false, label + ": invalid test input");
                        continue;
                    }
                    try {
                        const auto output = ShaderRecompiler::ValidateAndOptimizeSpirv(input, Vulkan11, Spirv13, false);
                        if (!validator.Validate(output)) {
                            check(false, label + ": optimizer returned invalid SPIR-V");
                            continue;
                        }
                        const auto normalized = output.front() == spv::MagicNumber ? output : swapByteOrder(output);
                        check(capabilities(normalized) == capabilities(native), label + ": optimizer changed device capabilities");
                        check(opcodeCount(normalized, spv::OpStore) == (vector ? 1u : 2u), label + ": optimizer lost buffer stores");
                        if (!optimizationEnabled) {
                            check(output == input, label + ": none mode changed the shader");
                            const auto specialized = ShaderRecompiler::ValidateAndOptimizeSpirv(input, Vulkan11, Spirv13, false, true, true);
                            check(specialized == input, label + ": none mode changed the specialized shader");
                        } else {
                            check(opcodeCount(normalized, spv::OpIAdd) == 0, label + ": optimizer did not remove dead arithmetic");
                            if (arithmetic && !type.floating) {
                                const auto conversion = type.signedInteger ? spv::OpSConvert : spv::OpUConvert;
                                check(opcodeCount(normalized, conversion) == 0, label + ": safe constant folding was disabled");
                            }
                        }
                    } catch (const std::exception& error) {
                        check(false, label + ": " + error.what());
                    }
                }
            }
        }
    }
}

void expectRejected(const std::vector<std::uint32_t>& words, std::uint32_t vulkanVersion, std::uint32_t spirvVersion, const char* reason, const char* diagnostic = nullptr) {
    try {
        static_cast<void>(ShaderRecompiler::ValidateAndOptimizeSpirv(words, vulkanVersion, spirvVersion, false));
        check(false, std::string("accepted ") + reason);
    } catch (const std::exception& error) {
        if (diagnostic != nullptr) check(std::string(error.what()).starts_with(diagnostic), std::string(reason) + ": unexpected rejection: " + error.what());
    }
}

void testSpecializedSelectionExit() {
    for (const bool useSwitch : {false, true}) {
        const std::string source = std::string(R"(OpCapability Shader
OpMemoryModel Logical GLSL450
OpEntryPoint GLCompute %main "main" %index
OpExecutionMode %main LocalSize 8 1 1
OpDecorate %index BuiltIn LocalInvocationIndex
%void = OpTypeVoid
%bool = OpTypeBool
%uint = OpTypeInt 32 0
%input = OpTypePointer Input %uint
%private = OpTypePointer Private %uint
%function = OpTypeFunction %void
%zero = OpConstant %uint 0
%true = OpConstantTrue %bool
%index = OpVariable %input Input
%output = OpVariable %private Private
%main = OpFunction %void None %function
%entry = OpLabel
%lane = OpLoad %uint %index
%condition = OpIEqual %bool %lane %zero
OpSelectionMerge %exit None
)") + (useSwitch ? "OpSwitch %zero %body 1 %dead\n" : "OpBranchConditional %true %body %dead\n") + R"(%body = OpLabel
OpBranchConditional %condition %exit %nested
%nested = OpLabel
OpSelectionMerge %join None
OpBranchConditional %condition %write %join
%write = OpLabel
OpStore %output %lane
OpBranch %join
%join = OpLabel
OpBranch %exit
%dead = OpLabel
OpStore %output %zero
OpBranch %exit
%exit = OpLabel
OpReturn
OpFunctionEnd
)";
        try {
            const auto words = assemble(source);
            static_cast<void>(ShaderRecompiler::ValidateAndOptimizeSpirv(words, Vulkan11, Spirv13, false, false));
            const auto specialized = ShaderRecompiler::SpecializeSpirv(words);
            static_cast<void>(ShaderRecompiler::ValidateAndOptimizeSpirv(specialized, Vulkan11, Spirv13, false, false));
            check(opcodeCount(specialized, spv::OpStore) == 1u, "specialization retained the dead selection arm");
            check(ShaderRecompiler::SpecializeSpirv(specialized) == specialized, "selection exit specialization is not stable");
        } catch (const std::exception& error) {
            check(false, std::string("specialized selection exit: ") + error.what());
        }
    }
}

void testSpecializedStructuredSwitchAndSameTargetBranch() {
    for (const int mode : {0, 1, 2}) {
        const std::string branch = mode == 0 ? "OpSwitch %zero %body 1 %dead\n" : mode == 1 ? "OpSwitch %lane %body\n" : "OpBranchConditional %condition %body %body\n";
        const std::string deadBlock = mode == 0 ? "%dead = OpLabel\nOpStore %output %zero\nOpBranch %exit\n" : "";
        const std::string source = std::string(R"(OpCapability Shader
OpMemoryModel Logical GLSL450
OpEntryPoint GLCompute %main "main" %index
OpExecutionMode %main LocalSize 8 1 1
OpDecorate %index BuiltIn LocalInvocationIndex
%void = OpTypeVoid
%bool = OpTypeBool
%uint = OpTypeInt 32 0
%input = OpTypePointer Input %uint
%private = OpTypePointer Private %uint
%function = OpTypeFunction %void
%zero = OpConstant %uint 0
%index = OpVariable %input Input
%output = OpVariable %private Private
%main = OpFunction %void None %function
%entry = OpLabel
%lane = OpLoad %uint %index
%condition = OpIEqual %bool %lane %zero
OpSelectionMerge %exit None
)") + branch + R"(%body = OpLabel
OpSelectionMerge %join None
OpBranchConditional %condition %write %join
%write = OpLabel
OpStore %output %lane
OpBranch %join
%join = OpLabel
OpBranch %exit
)" + deadBlock + R"(%exit = OpLabel
OpReturn
OpFunctionEnd
)";
        const std::string label = mode == 0 ? "constant switch with inner selection" : mode == 1 ? "0-case switch with inner selection" : "same-target conditional branch";
        try {
            const auto words = assemble(source);
            static_cast<void>(ShaderRecompiler::ValidateAndOptimizeSpirv(words, Vulkan11, Spirv13, false, false));
            const auto specialized = ShaderRecompiler::SpecializeSpirv(words);
            static_cast<void>(ShaderRecompiler::ValidateAndOptimizeSpirv(specialized, Vulkan11, Spirv13, false, false));
            check(opcodeCount(specialized, spv::OpSwitch) == 0u, label + ": specialization retained the outer switch");
            check(opcodeCount(specialized, spv::OpSelectionMerge) == 1u, label + ": specialization retained the outer selection merge");
            check(opcodeCount(specialized, spv::OpBranchConditional) == 1u, label + ": specialization retained the redundant branch");
            check(opcodeCount(specialized, spv::OpStore) == 1u, label + ": specialization kept the dead store");
            check(opcodeCount(specialized, spv::OpLabel) == 3u, label + ": single-predecessor blocks did not merge");
            check(ShaderRecompiler::SpecializeSpirv(specialized) == specialized, label + ": specialization is not stable");
        } catch (const std::exception& error) {
            check(false, label + ": " + error.what());
        }
    }
}

void testSpecializedEarlyReturnNestedSelection() {
    for (const int mode : {0, 1, 2}) {
        const std::string branch = mode == 0 ? "OpSwitch %zero %body 1 %dead\n" : mode == 1 ? "OpSwitch %lane %body\n" : "OpBranchConditional %condition %body %body\n";
        const std::string deadBlock = mode == 0 ? "%dead = OpLabel\nOpStore %output %zero\nOpBranch %exit\n" : "";
        const std::string source = std::string(R"(OpCapability Shader
OpMemoryModel Logical GLSL450
OpEntryPoint GLCompute %main "main" %index
OpExecutionMode %main LocalSize 8 1 1
OpDecorate %index BuiltIn LocalInvocationIndex
%void = OpTypeVoid
%bool = OpTypeBool
%uint = OpTypeInt 32 0
%input = OpTypePointer Input %uint
%private = OpTypePointer Private %uint
%function = OpTypeFunction %void
%zero = OpConstant %uint 0
%index = OpVariable %input Input
%output = OpVariable %private Private
%main = OpFunction %void None %function
%entry = OpLabel
%lane = OpLoad %uint %index
%condition = OpIEqual %bool %lane %zero
OpSelectionMerge %exit None
)") + branch + R"(%body = OpLabel
OpSelectionMerge %join None
OpBranchConditional %condition %early %join
%early = OpLabel
OpStore %output %lane
OpReturn
%join = OpLabel
OpBranch %exit
)" + deadBlock + R"(%exit = OpLabel
OpReturn
OpFunctionEnd
)";
        const std::string label = mode == 0 ? "constant switch with early-return inner selection" : mode == 1 ? "0-case switch with early-return inner selection" : "same-target branch with early-return inner selection";
        try {
            const auto words = assemble(source);
            static_cast<void>(ShaderRecompiler::ValidateAndOptimizeSpirv(words, Vulkan11, Spirv13, false, false));
            const auto specialized = ShaderRecompiler::SpecializeSpirv(words);
            static_cast<void>(ShaderRecompiler::ValidateAndOptimizeSpirv(specialized, Vulkan11, Spirv13, false, false));
            check(opcodeCount(specialized, spv::OpSelectionMerge) == 2u, label + ": specialization dropped the outer selection merge");
            check(opcodeCount(specialized, spv::OpSwitch) == (mode == 2 ? 0u : 1u), label + ": specialization altered outer switch count");
            check(opcodeCount(specialized, spv::OpBranchConditional) == (mode == 2 ? 2u : 1u), label + ": specialization altered branch count");
            check(opcodeCount(specialized, spv::OpStore) == 1u, label + ": specialization kept the dead store");
            check(opcodeCount(specialized, spv::OpLabel) == 5u, label + ": unexpected block count after preserving outer merge");
            check(opcodeCount(specialized, spv::OpReturn) == 2u, label + ": early return was not preserved");
            check(ShaderRecompiler::SpecializeSpirv(specialized) == specialized, label + ": specialization is not stable");
        } catch (const std::exception& error) {
            check(false, label + ": " + error.what());
        }
    }
}

void testSpecializedTrampolineChainCollapses() {
    const std::string source = R"(OpCapability Shader
OpMemoryModel Logical GLSL450
OpEntryPoint GLCompute %main "main" %index
OpExecutionMode %main LocalSize 8 1 1
OpDecorate %index BuiltIn LocalInvocationIndex
%void = OpTypeVoid
%uint = OpTypeInt 32 0
%input = OpTypePointer Input %uint
%private = OpTypePointer Private %uint
%function = OpTypeFunction %void
%one = OpConstant %uint 1
%index = OpVariable %input Input
%output = OpVariable %private Private
%main = OpFunction %void None %function
%entry = OpLabel
%lane = OpLoad %uint %index
OpBranch %t1
%t1 = OpLabel
OpBranch %t2
%t2 = OpLabel
OpBranch %t3
%t3 = OpLabel
%sum = OpIAdd %uint %lane %one
OpBranch %done
%done = OpLabel
OpStore %output %sum
OpReturn
OpFunctionEnd
)";
    try {
        const auto words = assemble(source);
        static_cast<void>(ShaderRecompiler::ValidateAndOptimizeSpirv(words, Vulkan11, Spirv13, false, false));
        const auto specialized = ShaderRecompiler::SpecializeSpirv(words);
        static_cast<void>(ShaderRecompiler::ValidateAndOptimizeSpirv(specialized, Vulkan11, Spirv13, false, false));
        check(opcodeCount(specialized, spv::OpLabel) == 1u, "trampoline chain did not collapse to one block");
        check(opcodeCount(specialized, spv::OpBranch) == 0u, "trampoline chain retained empty branches");
        check(opcodeCount(specialized, spv::OpStore) == 1u, "trampoline chain lost its store");
        check(ShaderRecompiler::SpecializeSpirv(specialized) == specialized, "trampoline chain specialization is not stable");
    } catch (const std::exception& error) {
        check(false, std::string("trampoline chain: ") + error.what());
    }
}

void testSpecializedDeadContinue() {
    for (const bool folded : {false, true}) {
        const std::string source = std::string(R"(OpCapability Shader
OpMemoryModel Logical GLSL450
OpEntryPoint GLCompute %main "main"
OpExecutionMode %main LocalSize 8 1 1
%void = OpTypeVoid
%bool = OpTypeBool
%uint = OpTypeInt 32 0
%private = OpTypePointer Private %uint
%function = OpTypeFunction %void
%zero = OpConstant %uint 0
%one = OpConstant %uint 1
%false = OpConstantFalse %bool
%output = OpVariable %private Private
%main = OpFunction %void None %function
%entry = OpLabel
OpBranch %header
%header = OpLabel
%count = OpPhi %uint %zero %entry %next %continue
OpLoopMerge %exit %continue None
OpBranch %body
%body = OpLabel
OpStore %output %count
)") + (folded ? "OpBranchConditional %false %continue %exit\n" : "OpBranch %exit\n") + R"(%continue = OpLabel
%next = OpIAdd %uint %count %one
OpBranch %header
%exit = OpLabel
OpReturn
OpFunctionEnd
)";
        const std::string label = folded ? "loop exit on a constant condition" : "loop with an unreachable continue target";
        try {
            const auto words = assemble(source);
            static_cast<void>(ShaderRecompiler::ValidateAndOptimizeSpirv(words, Vulkan11, Spirv13, false, false));
            const auto specialized = ShaderRecompiler::SpecializeSpirv(words);
            static_cast<void>(ShaderRecompiler::ValidateAndOptimizeSpirv(specialized, Vulkan11, Spirv13, false, false));
            check(opcodeCount(specialized, spv::OpLoopMerge) == 1u, label + ": specialization lost the loop");
            check(opcodeCount(specialized, spv::OpIAdd) == 0u, label + ": specialization retained the dead continue block");
            check(ShaderRecompiler::SpecializeSpirv(specialized) == specialized, label + ": specialization is not stable");
        } catch (const std::exception& error) {
            check(false, label + ": " + error.what());
        }
    }
}

void testLargeFunctionArray() {
    constexpr std::uint32_t elementCount = 1000;
    const auto source = std::string(R"(OpCapability Shader
OpCapability StorageBuffer8BitAccess
OpExtension "SPV_KHR_8bit_storage"
OpExtension "SPV_KHR_storage_buffer_storage_class"
OpMemoryModel Logical GLSL450
OpEntryPoint GLCompute %main "main"
OpExecutionMode %main LocalSize 1 1 1
OpDecorate %input Block
OpMemberDecorate %input 0 Offset 0
OpDecorate %inputBuffer DescriptorSet 0
OpDecorate %inputBuffer Binding 0
OpDecorate %secondInputBuffer DescriptorSet 0
OpDecorate %secondInputBuffer Binding 1
OpDecorate %output Block
OpMemberDecorate %output 0 Offset 0
OpDecorate %outputBuffer DescriptorSet 0
OpDecorate %outputBuffer Binding 2
OpDecorate %flag Block
OpMemberDecorate %flag 0 Offset 0
OpDecorate %flagBuffer DescriptorSet 0
OpDecorate %flagBuffer Binding 3
OpDecorate %array ArrayStride 4
%void = OpTypeVoid
%bool = OpTypeBool
%uint = OpTypeInt 32 0
%small = OpTypeInt 8 0
%function = OpTypeFunction %void
%zero = OpConstant %uint 0
%scope = OpConstant %uint 2
%semantics = OpConstant %uint 264
%length = OpConstant %uint )") + std::to_string(elementCount) + R"(
%array = OpTypeArray %uint %length
%arrayPointer = OpTypePointer Function %array
%arrayPointerStorage = OpTypePointer StorageBuffer %array
%input = OpTypeStruct %array
%inputPointer = OpTypePointer StorageBuffer %input
%flag = OpTypeStruct %uint
%flagPointer = OpTypePointer StorageBuffer %flag
%uintPointerStorage = OpTypePointer StorageBuffer %uint
%output = OpTypeStruct %array
%outputPointer = OpTypePointer StorageBuffer %output
%inputBuffer = OpVariable %inputPointer StorageBuffer
%secondInputBuffer = OpVariable %inputPointer StorageBuffer
%outputBuffer = OpVariable %outputPointer StorageBuffer
%flagBuffer = OpVariable %flagPointer StorageBuffer
%main = OpFunction %void None %function
%entry = OpLabel
%local = OpVariable %arrayPointer Function
%flagPointerValue = OpAccessChain %uintPointerStorage %flagBuffer %zero
%flagValue = OpLoad %uint %flagPointerValue
%condition = OpINotEqual %bool %flagValue %zero
OpSelectionMerge %merge None
OpBranchConditional %condition %then %else
%then = OpLabel
%inputArray = OpAccessChain %arrayPointerStorage %inputBuffer %zero
%inputValue = OpLoad %array %inputArray
OpStore %local %inputValue
OpBranch %merge
%else = OpLabel
%secondInputArray = OpAccessChain %arrayPointerStorage %secondInputBuffer %zero
%secondInputValue = OpLoad %array %secondInputArray
OpStore %local %secondInputValue
OpBranch %merge
%merge = OpLabel
OpMemoryBarrier %scope %semantics
%localValue = OpLoad %array %local
%outputArray = OpAccessChain %arrayPointerStorage %outputBuffer %zero
OpStore %outputArray %localValue
OpReturn
OpFunctionEnd
)";
    try {
        const auto input = assemble(source);
        const auto output = ShaderRecompiler::ValidateAndOptimizeSpirv(input, Vulkan11, Spirv13, false);
        spvtools::SpirvTools validator(SPV_ENV_VULKAN_1_1);
        check(validator.Validate(output), "large function array optimizer output is invalid");
        check(output.size() < input.size() * 4u, "large function array was scalarized");
    } catch (const std::exception& error) {
        check(false, std::string("large function array: ") + error.what());
    }
}

std::optional<std::pair<std::uint32_t, std::uint32_t>> storedLaneFunction(const std::vector<std::uint32_t>& words) {
    std::map<std::uint32_t, std::pair<std::uint32_t, std::uint32_t>> values;
    std::set<std::uint32_t> inputs;
    std::optional<std::pair<std::uint32_t, std::uint32_t>> stored;
    bool function = false;
    for (std::size_t offset = 5; offset < words.size(); offset += words[offset] >> spv::WordCountShift) {
        const auto opcode = static_cast<spv::Op>(words[offset] & spv::OpCodeMask);
        const auto* operands = words.data() + offset + 1;
        if (opcode == spv::OpFunction) function = true;
        if (opcode == spv::OpConstant) values[operands[1]] = {0u, operands[2]};
        if (opcode == spv::OpVariable && operands[2] == spv::StorageClassInput) inputs.insert(operands[1]);
        if (!function) continue;
        const auto operand = [&](std::uint32_t id) -> std::optional<std::pair<std::uint32_t, std::uint32_t>> {
            const auto found = values.find(id);
            return found != values.end() ? std::optional(found->second) : std::nullopt;
        };
        switch (opcode) {
        case spv::OpFunction:
        case spv::OpLabel:
        case spv::OpVariable:
        case spv::OpReturn:
        case spv::OpFunctionEnd:
            break;
        case spv::OpLoad:
            if (!inputs.contains(operands[2])) return std::nullopt;
            values[operands[1]] = {1u, 0u};
            break;
        case spv::OpCopyObject: {
            const auto source = operand(operands[2]);
            if (!source) return std::nullopt;
            values[operands[1]] = *source;
            break;
        }
        case spv::OpIAdd: {
            const auto left = operand(operands[2]);
            const auto right = operand(operands[3]);
            if (!left || !right) return std::nullopt;
            values[operands[1]] = {left->first + right->first, left->second + right->second};
            break;
        }
        case spv::OpStore: {
            const auto value = operand(operands[1]);
            if (!value || stored) return std::nullopt;
            stored = value;
            break;
        }
        default:
            return std::nullopt;
        }
    }
    return stored;
}

void testSpecializedConstantsAreShared() {
    const std::string source = R"(OpCapability Shader
OpMemoryModel Logical GLSL450
OpEntryPoint GLCompute %main "main" %index
OpExecutionMode %main LocalSize 8 1 1
OpName %103 "unused"
OpDecorate %index BuiltIn LocalInvocationIndex
%void = OpTypeVoid
%bool = OpTypeBool
%uint = OpTypeInt 32 0
%float = OpTypeFloat 32
%input = OpTypePointer Input %uint
%private = OpTypePointer Private %uint
%function = OpTypeFunction %void
%one = OpConstant %uint 1
%two = OpConstant %uint 2
%three = OpConstant %uint 3
%index = OpVariable %input Input
%output = OpVariable %private Private
%main = OpFunction %void None %function
%entry = OpLabel
%lane = OpLoad %uint %index
%100 = OpIAdd %uint %one %one
%101 = OpIMul %uint %two %one
%102 = OpShiftLeftLogical %uint %one %one
%103 = OpIAdd %uint %two %three
%104 = OpIEqual %bool %103 %three
%105 = OpSelect %uint %104 %100 %101
%106 = OpIAdd %uint %103 %two
%107 = OpIAdd %uint %three %103
%108 = OpIAdd %uint %lane %100
%109 = OpIAdd %uint %108 %101
%110 = OpIAdd %uint %109 %102
%111 = OpBitcast %float %110
%112 = OpBitcast %uint %111
%113 = OpBitcast %uint %112
%114 = OpIAdd %uint %113 %105
%115 = OpIAdd %uint %114 %106
%116 = OpIAdd %uint %115 %107
OpStore %output %116
OpReturn
OpFunctionEnd
)";
    try {
        const auto words = assemble(source, SPV_TEXT_TO_BINARY_OPTION_PRESERVE_NUMERIC_IDS);
        const auto specialized = ShaderRecompiler::SpecializeSpirv(words);
        static_cast<void>(ShaderRecompiler::ValidateAndOptimizeSpirv(specialized, Vulkan11, Spirv13, false, false));
        std::map<std::pair<std::uint32_t, std::uint32_t>, std::size_t> constants;
        std::size_t names = 0;
        for (std::size_t offset = 5; offset < specialized.size(); offset += specialized[offset] >> spv::WordCountShift) {
            const auto opcode = specialized[offset] & spv::OpCodeMask;
            if (opcode == spv::OpConstant) ++constants[{specialized[offset + 1], specialized[offset + 3]}];
            if (opcode == spv::OpName) ++names;
        }
        bool shared = true;
        for (const auto& [constant, count] : constants) shared &= count == 1u;
        check(shared, "specialization emitted one value of one type as several constants");
        check(constants.size() == 5u, "specialization kept an unreferenced folded constant or lost a referenced one");
        check(opcodeCount(specialized, spv::OpConstantTrue) + opcodeCount(specialized, spv::OpConstantFalse) == 0u, "specialization kept an unreferenced folded condition");
        check(names == 0u, "specialization kept the name of a dropped constant");
        check(opcodeCount(specialized, spv::OpBitcast) == 0u, "specialization kept a bitcast to the operand's own type or back to the original type");
        check(opcodeCount(specialized, spv::OpCopyObject) == 0u, "specialization left a copy of a shared constant or bitcast");
        check(opcodeCount(specialized, spv::OpIAdd) == 6u, "specialization folded " + std::to_string(10u - opcodeCount(specialized, spv::OpIAdd)) + " of the 4 lane-independent additions");
        const auto stored = storedLaneFunction(specialized);
        check(stored == std::optional(std::pair{1u, 23u}), "specialization stored " + (stored ? "lane * " + std::to_string(stored->first) + " + " + std::to_string(stored->second) : std::string("a value that is not a sum of the lane and constants")) + ", expected lane + 23");
        check(ShaderRecompiler::SpecializeSpirv(specialized) == specialized, "constant sharing specialization is not stable");
    } catch (const std::exception& error) {
        check(false, std::string("specialized constant sharing: ") + error.what());
    }
}

void testFoldedConstantUsedByUndecodedInstructionIsKept() {
    const std::string source = R"(OpCapability Shader
%glsl = OpExtInstImport "GLSL.std.450"
OpMemoryModel Logical GLSL450
OpEntryPoint GLCompute %main "main" %index
OpExecutionMode %main LocalSize 8 1 1
OpDecorate %index BuiltIn LocalInvocationIndex
%void = OpTypeVoid
%uint = OpTypeInt 32 0
%input = OpTypePointer Input %uint
%private = OpTypePointer Private %uint
%function = OpTypeFunction %void
%one = OpConstant %uint 1
%index = OpVariable %input Input
%output = OpVariable %private Private
%main = OpFunction %void None %function
%entry = OpLabel
%lane = OpLoad %uint %index
%two = OpIAdd %uint %one %one
%limited = OpExtInst %uint %glsl UMin %lane %two
OpStore %output %limited
OpReturn
OpFunctionEnd
)";
    try {
        const auto words = assemble(source, SPV_TEXT_TO_BINARY_OPTION_PRESERVE_NUMERIC_IDS);
        const auto specialized = ShaderRecompiler::SpecializeSpirv(words);
        static_cast<void>(ShaderRecompiler::ValidateAndOptimizeSpirv(specialized, Vulkan11, Spirv13, false, false));
        check(opcodeCount(specialized, spv::OpExtInst) == 1u, "specialization dropped the live extended instruction");
        check(opcodeCount(specialized, spv::OpIAdd) == 0u, "specialization kept the folded addition");
        bool kept = false;
        for (std::size_t offset = 5; offset < specialized.size(); offset += specialized[offset] >> spv::WordCountShift) {
            if ((specialized[offset] & spv::OpCodeMask) == spv::OpConstant && specialized[offset + 3] == 2u) kept = true;
        }
        check(kept, "specialization dropped a folded constant used only by an undecoded instruction");
    } catch (const std::exception& error) {
        check(false, std::string("folded constant used by an undecoded instruction: ") + error.what());
    }
}

std::map<std::uint32_t, bool> booleanConstants(const std::vector<std::uint32_t>& words) {
    std::map<std::uint32_t, bool> constants;
    for (std::size_t offset = 5; offset < words.size(); offset += words[offset] >> spv::WordCountShift) {
        const auto opcode = words[offset] & spv::OpCodeMask;
        if (opcode == spv::OpConstantTrue) constants[words[offset + 2]] = true;
        if (opcode == spv::OpConstantFalse) constants[words[offset + 2]] = false;
    }
    return constants;
}

std::vector<std::uint32_t> ballotPredicates(const std::vector<std::uint32_t>& words) {
    std::vector<std::uint32_t> predicates;
    for (std::size_t offset = 5; offset < words.size(); offset += words[offset] >> spv::WordCountShift) {
        if ((words[offset] & spv::OpCodeMask) == spv::OpGroupNonUniformBallot) predicates.push_back(words[offset + 4]);
    }
    return predicates;
}

void testSharedConstantsAreNotCopiedForUndecodedUsers() {
    const std::string source = R"(OpCapability Shader
OpCapability GroupNonUniformBallot
OpMemoryModel Logical GLSL450
OpEntryPoint GLCompute %main "main"
OpExecutionMode %main LocalSize 8 1 1
%void = OpTypeVoid
%bool = OpTypeBool
%uint = OpTypeInt 32 0
%uvec4 = OpTypeVector %uint 4
%private = OpTypePointer Private %uvec4
%function = OpTypeFunction %void
%one = OpConstant %uint 1
%two = OpConstant %uint 2
%three = OpConstant %uint 3
%subgroup = OpConstant %uint 3
%output = OpVariable %private Private
%main = OpFunction %void None %function
%entry = OpLabel
%a = OpIEqual %bool %one %one
%b = OpIEqual %bool %two %two
%c = OpIEqual %bool %three %three
%d = OpINotEqual %bool %one %two
%ballotA = OpGroupNonUniformBallot %uvec4 %subgroup %a
%ballotB = OpGroupNonUniformBallot %uvec4 %subgroup %b
%ballotC = OpGroupNonUniformBallot %uvec4 %subgroup %c
%ballotD = OpGroupNonUniformBallot %uvec4 %subgroup %d
%sumAB = OpIAdd %uvec4 %ballotA %ballotB
%sumCD = OpIAdd %uvec4 %ballotC %ballotD
%sum = OpIAdd %uvec4 %sumAB %sumCD
OpStore %output %sum
OpReturn
OpFunctionEnd
)";
    try {
        const auto words = assemble(source);
        const auto specialized = ShaderRecompiler::SpecializeSpirv(words);
        static_cast<void>(ShaderRecompiler::ValidateAndOptimizeSpirv(specialized, Vulkan11, Spirv13, false, false));
        spvtools::SpirvTools tools(SPV_ENV_VULKAN_1_1);
        check(tools.Validate(specialized), "specialized module with live ballots does not validate");
        check(opcodeCount(specialized, spv::OpCopyObject) == 0u, "specialization left copies of folded predicates for live ballots");
        check(opcodeCount(specialized, spv::OpIEqual) + opcodeCount(specialized, spv::OpINotEqual) == 0u, "specialization kept a constant predicate");
        check(opcodeCount(specialized, spv::OpGroupNonUniformBallot) == 4u, "specialization dropped a live ballot");
        check(specialized.size() < words.size(), "specialization made a module with constant predicates larger");
        check(opcodeCount(specialized, spv::OpConstantTrue) + opcodeCount(specialized, spv::OpConstantFalse) == 1u, "specialization did not share one constant between equal live predicates");
        const auto constants = booleanConstants(specialized);
        const auto predicates = ballotPredicates(specialized);
        check(predicates.size() == 4u, "specialization changed the number of ballot predicates");
        for (std::size_t index = 0; index < predicates.size(); ++index) {
            const auto found = constants.find(predicates[index]);
            check(found != constants.end() && found->second, "ballot " + std::to_string(index) + " is not fed by a true predicate constant");
        }
    } catch (const std::exception& error) {
        check(false, std::string("shared constants for undecoded users: ") + error.what());
    }
}

void testSharedBooleanConstantsKeepTheirValues() {
    const std::string source = R"(OpCapability Shader
OpCapability GroupNonUniformBallot
OpMemoryModel Logical GLSL450
OpEntryPoint GLCompute %main "main" %index
OpExecutionMode %main LocalSize 8 1 1
OpDecorate %index BuiltIn LocalInvocationIndex
%void = OpTypeVoid
%bool = OpTypeBool
%uint = OpTypeInt 32 0
%uvec4 = OpTypeVector %uint 4
%input = OpTypePointer Input %uint
%private = OpTypePointer Private %uvec4
%function = OpTypeFunction %void
%one = OpConstant %uint 1
%two = OpConstant %uint 2
%subgroup = OpConstant %uint 3
%index = OpVariable %input Input
%output = OpVariable %private Private
%main = OpFunction %void None %function
%entry = OpLabel
%lane = OpLoad %uint %index
%yes = OpIEqual %bool %one %one
%no = OpIEqual %bool %one %two
%runtime = OpULessThan %bool %lane %two
%picked = OpSelect %bool %runtime %yes %no
%ballotYes = OpGroupNonUniformBallot %uvec4 %subgroup %yes
%ballotNo = OpGroupNonUniformBallot %uvec4 %subgroup %no
%ballotPicked = OpGroupNonUniformBallot %uvec4 %subgroup %picked
%sumYesNo = OpIAdd %uvec4 %ballotYes %ballotNo
%sum = OpIAdd %uvec4 %sumYesNo %ballotPicked
OpStore %output %sum
OpReturn
OpFunctionEnd
)";
    try {
        const auto words = assemble(source);
        const auto specialized = ShaderRecompiler::SpecializeSpirv(words);
        static_cast<void>(ShaderRecompiler::ValidateAndOptimizeSpirv(specialized, Vulkan11, Spirv13, false, false));
        spvtools::SpirvTools tools(SPV_ENV_VULKAN_1_1);
        check(tools.Validate(specialized), "specialized module with a true and a false predicate does not validate");
        std::uint32_t trueId = 0u, falseId = 0u, trueCount = 0u, falseCount = 0u;
        for (std::size_t offset = 5; offset < specialized.size(); offset += specialized[offset] >> spv::WordCountShift) {
            const auto opcode = specialized[offset] & spv::OpCodeMask;
            if (opcode == spv::OpConstantTrue) {
                trueId = specialized[offset + 2];
                ++trueCount;
            } else if (opcode == spv::OpConstantFalse) {
                falseId = specialized[offset + 2];
                ++falseCount;
            }
        }
        check(trueCount == 1u && falseCount == 1u, "specialization did not emit one true and one false predicate constant");
        const auto constants = booleanConstants(specialized);
        const auto predicates = ballotPredicates(specialized);
        check(predicates.size() == 3u, "specialization changed the number of ballot predicates");
        if (predicates.size() == 3u) {
            check(predicates[0] == trueId && constants.count(predicates[0]) != 0u && constants.at(predicates[0]), "ballotYes is not fed by the true predicate constant");
            check(predicates[1] == falseId && constants.count(predicates[1]) != 0u && !constants.at(predicates[1]), "ballotNo is not fed by the false predicate constant");
        }
        bool distinctSelect = false;
        for (std::size_t offset = 5; offset < specialized.size(); offset += specialized[offset] >> spv::WordCountShift) {
            if ((specialized[offset] & spv::OpCodeMask) == spv::OpSelect && specialized[offset + 4] == trueId && specialized[offset + 5] == falseId) distinctSelect = true;
        }
        check(distinctSelect, "the select on a runtime condition lost its true and false arms");
    } catch (const std::exception& error) {
        check(false, std::string("true and false predicates: ") + error.what());
    }
}

void testInvalidInputIsRejected() {
    const auto valid = assemble(moduleSource(Types.front(), false, ArithmeticSupport::StorageOnly));
    expectRejected(valid, 0x00400000u, Spirv13, "SPIR-V 1.3 with Vulkan 1.0");
    expectRejected(valid, Vulkan11, 0x00010200u, "a module newer than the requested SPIR-V version");
    expectRejected(valid, 0u, Spirv13, "an unsupported Vulkan version");
    auto invalid = moduleSource(Types.front(), false, ArithmeticSupport::StorageOnly);
    invalid.insert(invalid.find("%main = OpFunction"), "%illegal = OpConstantNull %small\n");
    expectRejected(assemble(invalid), Vulkan11, Spirv13, "an illegal storage-only narrow constant even when unused");
    const auto rejectMalformed = [](const std::vector<std::uint32_t>& words, const char* reason) {
        auto native = words;
        if (native.size() > 1) native[1] = Spirv11;
        constexpr auto diagnostic = "SPIR-V validation before optimization failed:";
        expectRejected(native, Vulkan11, Spirv13, reason, diagnostic);
        expectRejected(swapByteOrder(native), Vulkan11, Spirv13, (std::string(reason) + " (swapped)").c_str(), diagnostic);
    };
    for (std::size_t length = 0; length < 5; ++length) {
        rejectMalformed(std::vector<std::uint32_t>(valid.begin(), valid.begin() + length), "an incomplete module header");
    }
    auto malformed = valid;
    malformed[0] = 0;
    rejectMalformed(malformed, "an invalid module magic");
    malformed = valid;
    malformed[5] = spv::OpCapability;
    rejectMalformed(malformed, "a zero-length SPIR-V instruction");
    malformed[5] = (0xffffu << spv::WordCountShift) | spv::OpCapability;
    rejectMalformed(malformed, "an instruction extending beyond the module");
    for (const auto& instruction : {
             std::vector<std::uint32_t>{(1u << spv::WordCountShift) | spv::OpCapability},
             std::vector<std::uint32_t>{(3u << spv::WordCountShift) | spv::OpTypeInt, 1u, 8u},
             std::vector<std::uint32_t>{(2u << spv::WordCountShift) | spv::OpTypeFloat, 1u}}) {
        malformed.assign(valid.begin(), valid.begin() + 5);
        malformed.insert(malformed.end(), instruction.begin(), instruction.end());
        rejectMalformed(malformed, "truncated capability or type operands");
    }
}

void testSpecializedSelectionExitSpirv16(bool maximal = false) {
    std::string source = R"(OpCapability Shader
OpMemoryModel Logical GLSL450
OpEntryPoint GLCompute %main "main" %index %output
OpExecutionMode %main LocalSize 8 1 1
OpDecorate %index BuiltIn LocalInvocationIndex
%void = OpTypeVoid
%bool = OpTypeBool
%uint = OpTypeInt 32 0
%input = OpTypePointer Input %uint
%private = OpTypePointer Private %uint
%function = OpTypeFunction %void
%zero = OpConstant %uint 0
%true = OpConstantTrue %bool
%index = OpVariable %input Input
%output = OpVariable %private Private
%main = OpFunction %void None %function
%entry = OpLabel
%lane = OpLoad %uint %index
%condition = OpIEqual %bool %lane %zero
OpSelectionMerge %exit None
OpBranchConditional %true %body %dead
%body = OpLabel
OpBranchConditional %condition %exit %nested
%nested = OpLabel
OpSelectionMerge %join None
OpBranchConditional %condition %write %join
%write = OpLabel
OpStore %output %lane
OpBranch %join
%join = OpLabel
%sum = OpIAdd %uint %lane %lane
OpBranch %exit
%dead = OpLabel
OpBranch %exit
%exit = OpLabel
%value = OpPhi %uint %zero %body %sum %join %zero %dead
OpStore %output %value
OpReturn
OpFunctionEnd
)";
    if (maximal) {
        source.insert(source.find("OpMemoryModel"), "OpExtension \"SPV_KHR_maximal_reconvergence\"\n");
        source.insert(source.find("OpDecorate"), "OpExecutionMode %main MaximallyReconvergesKHR\n");
    }
    const std::string variant = maximal ? "SPIR-V 1.4 MaximallyReconvergesKHR" : "SPIR-V 1.6";
    try {
        auto words = assemble(source);
        const auto version = maximal ? 0x00010400u : Spirv16;
        words[1] = version;
        static_cast<void>(ShaderRecompiler::ValidateAndOptimizeSpirv(words, Vulkan13, version, false, false));
        const auto specialized = ShaderRecompiler::SpecializeSpirv(words);
        static_cast<void>(ShaderRecompiler::ValidateAndOptimizeSpirv(specialized, Vulkan13, version, false, false));
        check(ShaderRecompiler::SpecializeSpirv(specialized) == specialized, variant + " selection exit specialization is not stable");
    } catch (const std::exception& error) {
        check(false, "specialized " + variant + " selection exit: " + error.what());
    }
}

void testLongControlFlow(bool optimizationEnabled, bool large) {
    const char* mode = std::getenv("APS5_SPIRV_OPT");
    const bool full = mode != nullptr && std::string(mode) == "full";
    const std::size_t blocks = large && optimizationEnabled && !full ? 512 : 8;
    std::string source = R"(OpCapability Shader
OpCapability StorageBuffer8BitAccess
OpExtension "SPV_KHR_8bit_storage"
OpMemoryModel Logical GLSL450
OpEntryPoint GLCompute %main "main"
OpExecutionMode %main LocalSize 1 1 1
OpDecorate %array ArrayStride 4
OpMemberDecorate %buffer 0 Offset 0
OpDecorate %buffer Block
OpDecorate %data DescriptorSet 0
OpDecorate %data Binding 0
OpDecorate %byteArray ArrayStride 1
OpMemberDecorate %byteBuffer 0 Offset 0
OpDecorate %byteBuffer Block
OpDecorate %bytes DescriptorSet 0
OpDecorate %bytes Binding 1
%void = OpTypeVoid
%uint = OpTypeInt 32 0
%boolean = OpTypeBool
%byte = OpTypeInt 8 0
%byteArray = OpTypeRuntimeArray %byte
%byteBuffer = OpTypeStruct %byteArray
%byteBufferPointer = OpTypePointer StorageBuffer %byteBuffer
%bytePointer = OpTypePointer StorageBuffer %byte
%array = OpTypeRuntimeArray %uint
%buffer = OpTypeStruct %array
%bufferPointer = OpTypePointer StorageBuffer %buffer
%valuePointer = OpTypePointer StorageBuffer %uint
%function = OpTypeFunction %void
%data = OpVariable %bufferPointer StorageBuffer
%bytes = OpVariable %byteBufferPointer StorageBuffer
%zero = OpConstant %uint 0
%one = OpConstant %uint 1
%two = OpConstant %uint 2
)";
    for (std::size_t i = 0; i < blocks * 4; ++i) source += "%index" + std::to_string(i) + " = OpConstant %uint " + std::to_string(i + 1) + "\n";
    source += "%main = OpFunction %void None %function\n%entry = OpLabel\n%input = OpAccessChain %valuePointer %data %zero %zero\n%seed = OpLoad %uint %input Volatile\n%condition = OpINotEqual %boolean %seed %zero\nOpBranch %block0\n";
    for (std::size_t i = 0; i < blocks; ++i) {
        const auto number = std::to_string(i);
        const auto previous = i == 0 ? "%seed" : "%next" + std::to_string(i - 1);
        source += "%block" + number + " = OpLabel\n%sum" + number + " = OpIAdd %uint " + previous + " %one\n";
        source += "%duplicate" + number + " = OpIAdd %uint " + previous + " %one\n%shared" + number + " = OpIAdd %uint %seed %one\n";
        for (std::size_t j = 0; j < 3; ++j) {
            const auto index = std::to_string(i * 4 + j);
            source += "%slot" + index + " = OpAccessChain %valuePointer %data %zero %index" + index + "\n";
            source += "OpStore %slot" + index + " %" + (j == 0 ? "sum" : j == 1 ? "duplicate" : "shared") + number + " Volatile\n";
        }
        const auto branchIndex = std::to_string(i * 4 + 3);
        source += "%branchSlot" + number + " = OpAccessChain %valuePointer %data %zero %index" + branchIndex + "\n";
        source += "OpSelectionMerge %join" + number + " None\nOpBranchConditional %condition %left" + number + " %right" + number + "\n";
        source += "%left" + number + " = OpLabel\n%leftValue" + number + " = OpIAdd %uint %sum" + number + " %one\nOpStore %branchSlot" + number + " %leftValue" + number + " Volatile\nOpBranch %join" + number + "\n";
        source += "%right" + number + " = OpLabel\n%rightCopy" + number + " = OpIAdd %uint %sum" + number + " %one\nOpStore %branchSlot" + number + " %rightCopy" + number + " Volatile\n";
        source += "%rightValue" + number + " = OpIAdd %uint %sum" + number + " %two\nOpStore %branchSlot" + number + " %rightValue" + number + " Volatile\nOpBranch %join" + number + "\n";
        source += "%join" + number + " = OpLabel\n%next" + number + " = OpPhi %uint %leftValue" + number + " %left" + number + " %rightValue" + number + " %right" + number + "\n";
        if (i + 1 == blocks) source += "%byteSlot = OpAccessChain %bytePointer %bytes %zero %zero\n%truncated = OpUConvert %byte %next" + number + "\nOpStore %byteSlot %truncated Volatile\nOpReturn\n";
        else source += "OpBranch %block" + std::to_string(i + 1) + "\n";
    }
    source += "OpFunctionEnd\n";
    const auto input = assemble(source);
    const auto output = ShaderRecompiler::ValidateAndOptimizeSpirv(input, Vulkan11, Spirv13, false);
    const auto stores = opcodeCount(output, spv::OpStore);
    check(stores >= blocks * 4 + 1 && stores <= blocks * 6 + 1, "long control-flow optimization discarded observable stores");
    const auto adds = opcodeCount(output, spv::OpIAdd);
    if (!optimizationEnabled) check(output == input, "disabled optimization changed the long control-flow module");
    else check(adds >= blocks && adds <= blocks * 4, "control-flow optimization lost arithmetic or retained redundant values");
}

std::size_t repeatedBlockBallots(const std::vector<std::uint32_t>& words) {
    std::size_t repeats = 0;
    std::set<std::array<std::uint32_t, 3>> seen;
    for (std::size_t offset = 5; offset < words.size(); offset += words[offset] >> spv::WordCountShift) {
        const auto opcode = words[offset] & spv::OpCodeMask;
        if (opcode == spv::OpLabel || opcode == spv::OpFunctionCall) seen.clear();
        if (opcode == spv::OpGroupNonUniformBallot && !seen.insert({words[offset + 1], words[offset + 3], words[offset + 4]}).second) ++repeats;
    }
    return repeats;
}

std::string ballotModuleSource(const std::string& body) {
    return R"(OpCapability Shader
OpCapability GroupNonUniformBallot
OpMemoryModel Logical GLSL450
OpEntryPoint GLCompute %main "main"
OpExecutionMode %main LocalSize 32 1 1
OpDecorate %runtime ArrayStride 16
OpDecorate %block Block
OpMemberDecorate %block 0 Offset 0
OpDecorate %buffer DescriptorSet 0
OpDecorate %buffer Binding 0
%void = OpTypeVoid
%function = OpTypeFunction %void
%bool = OpTypeBool
%uint = OpTypeInt 32 0
%uvec4 = OpTypeVector %uint 4
%runtime = OpTypeRuntimeArray %uvec4
%block = OpTypeStruct %runtime
%blockPointer = OpTypePointer StorageBuffer %block
%elementPointer = OpTypePointer StorageBuffer %uvec4
%buffer = OpVariable %blockPointer StorageBuffer
%zero = OpConstant %uint 0
%one = OpConstant %uint 1
%two = OpConstant %uint 2
%three = OpConstant %uint 3
%subgroup = OpConstant %uint 3
%helper = OpFunction %void None %function
%helperEntry = OpLabel
OpReturn
OpFunctionEnd
%main = OpFunction %void None %function
%entry = OpLabel
%slot0 = OpAccessChain %elementPointer %buffer %zero %zero
%slot1 = OpAccessChain %elementPointer %buffer %zero %one
%slot2 = OpAccessChain %elementPointer %buffer %zero %two
%slot3 = OpAccessChain %elementPointer %buffer %zero %three
%loaded = OpLoad %uvec4 %slot0
%value = OpCompositeExtract %uint %loaded 0
%predicate = OpINotEqual %bool %value %zero
%other = OpIEqual %bool %value %one
)" + body + "OpReturn\nOpFunctionEnd\n";
}

void testBallotsMergedIntoOneBlockShareOneBallot(bool optimizationEnabled) {
    const auto merged = assemble(ballotModuleSource(R"(%first = OpGroupNonUniformBallot %uvec4 %subgroup %predicate
OpStore %slot1 %first
OpBranch %next
%next = OpLabel
%second = OpGroupNonUniformBallot %uvec4 %subgroup %predicate
OpStore %slot2 %second
)"));
    const auto output = ShaderRecompiler::ValidateAndOptimizeSpirv(merged, Vulkan11, Spirv13, false);
    check(repeatedBlockBallots(output) == 0, "a block merged by the optimizer ballots one predicate twice");
    check(opcodeCount(output, spv::OpStore) == 2, "ballot collapse lost a store");
    if (optimizationEnabled) check(opcodeCount(output, spv::OpGroupNonUniformBallot) == 1, "blocks merged by the optimizer kept both ballots");

    const auto oneBlock = assemble(ballotModuleSource(R"(%first = OpGroupNonUniformBallot %uvec4 %subgroup %predicate
%different = OpGroupNonUniformBallot %uvec4 %subgroup %other
%second = OpGroupNonUniformBallot %uvec4 %subgroup %predicate
OpStore %slot1 %first
OpStore %slot2 %different
OpStore %slot3 %second
)"));
    for (const bool optimize : {false, true}) {
        const auto collapsed = ShaderRecompiler::ValidateAndOptimizeSpirv(oneBlock, Vulkan11, Spirv13, false, optimize);
        const auto label = std::string(optimize ? "optimized" : "unoptimized");
        check(repeatedBlockBallots(collapsed) == 0, label + ": one block ballots one predicate twice");
        check(opcodeCount(collapsed, spv::OpGroupNonUniformBallot) == 2, label + ": a different predicate lost its ballot");
    }

    const auto called = assemble(ballotModuleSource(R"(%first = OpGroupNonUniformBallot %uvec4 %subgroup %predicate
OpStore %slot1 %first
%call = OpFunctionCall %void %helper
%second = OpGroupNonUniformBallot %uvec4 %subgroup %predicate
OpStore %slot2 %second
)"));
    const auto acrossCall = ShaderRecompiler::ValidateAndOptimizeSpirv(called, Vulkan11, Spirv13, false, false);
    check(opcodeCount(acrossCall, spv::OpGroupNonUniformBallot) == 2, "a ballot was shared across a function call");
}

std::string privateTableModuleSource(const std::string& body, bool functionTable = false) {
    const std::string storage = functionTable ? "Function" : "Private";
    const std::string globalTable = functionTable ? "" : "%table = OpVariable %tableArray Private %initial\n";
    const std::string localTable = functionTable ? "%table = OpVariable %tableArray Function %initial\n" : "";
    return R"(OpCapability Shader
OpMemoryModel Logical GLSL450
OpEntryPoint GLCompute %main "main" %index
OpExecutionMode %main LocalSize 8 1 1
OpDecorate %index BuiltIn LocalInvocationIndex
%void = OpTypeVoid
%bool = OpTypeBool
%uint = OpTypeInt 32 0
%false = OpConstantFalse %bool
%zero = OpConstant %uint 0
%one = OpConstant %uint 1
%three = OpConstant %uint 3
%sixteen = OpConstant %uint 16
%twenty = OpConstant %uint 20
%thirty = OpConstant %uint 30
%array = OpTypeArray %uint %three
%initial = OpConstantComposite %array %sixteen %twenty %thirty
%input = OpTypePointer Input %uint
%tableArray = OpTypePointer )" + storage + R"( %array
%tableElement = OpTypePointer )" + storage + R"( %uint
%private = OpTypePointer Private %uint
%function = OpTypeFunction %void
%index = OpVariable %input Input
)" + globalTable + R"(%output = OpVariable %private Private
%main = OpFunction %void None %function
%entry = OpLabel
)" + localTable + R"(%lane = OpLoad %uint %index
)" + body + R"(OpReturn
OpFunctionEnd
)";
}

void testSpecializedPrivateCompositeTableLoad() {
    for (const bool functionTable : {false, true}) {
        for (const bool inBounds : {false, true}) {
            const auto accessName = inBounds ? "OpInBoundsAccessChain" : "OpAccessChain";
            const auto accessOp = inBounds ? spv::OpInBoundsAccessChain : spv::OpAccessChain;
            const std::string label = std::string(accessName) + (functionTable ? " (Function)" : " (Private)");
            try {
                const auto folded = assemble(privateTableModuleSource(
                    "%rawCond = OpUGreaterThan %bool %lane %zero\n"
                    "%cond = OpLogicalOr %bool %rawCond %false\n"
                    "%baseOffset = OpIAdd %uint %one %one\n"
                    "%offset = OpSelect %uint %cond %baseOffset %baseOffset\n"
                    "%element = " + std::string(accessName) + " %tableElement %table %offset\n"
                    "%loaded = OpLoad %uint %element\n"
                    "%sum = OpIAdd %uint %lane %loaded\n"
                    "OpStore %output %sum\n", functionTable));
                static_cast<void>(ShaderRecompiler::ValidateAndOptimizeSpirv(folded, Vulkan11, Spirv13, false, false));
                const auto specializedFolded = ShaderRecompiler::SpecializeSpirv(folded);
                static_cast<void>(ShaderRecompiler::ValidateAndOptimizeSpirv(specializedFolded, Vulkan11, Spirv13, false, false));
                check(opcodeCount(specializedFolded, accessOp) == 0u, label + ": constant-index table access chain was not removed");
                check(opcodeCount(specializedFolded, spv::OpLogicalOr) == 0u, label + ": right-false OpLogicalOr was not simplified");
                check(opcodeCount(specializedFolded, spv::OpSelect) == 0u, label + ": identical-arm OpSelect was not simplified");
                check(opcodeCount(specializedFolded, spv::OpLoad) == 1u, label + ": constant-index table load was not folded");
                check(storedLaneFunction(specializedFolded) == std::optional<std::pair<std::uint32_t, std::uint32_t>>({1u, 30u}), label + ": constant-index table load folded to the wrong value");

                const auto dynamic = assemble(privateTableModuleSource(
                    "%element = " + std::string(accessName) + " %tableElement %table %lane\n"
                    "%loaded = OpLoad %uint %element\n"
                    "OpStore %output %loaded\n", functionTable));
                static_cast<void>(ShaderRecompiler::ValidateAndOptimizeSpirv(dynamic, Vulkan11, Spirv13, false, false));
                const auto specializedDynamic = ShaderRecompiler::SpecializeSpirv(dynamic);
                static_cast<void>(ShaderRecompiler::ValidateAndOptimizeSpirv(specializedDynamic, Vulkan11, Spirv13, false, false));
                check(opcodeCount(specializedDynamic, accessOp) == 1u, label + ": dynamic-index table access chain was removed");
                check(opcodeCount(specializedDynamic, spv::OpLoad) == 2u, label + ": dynamic-index table load was folded");

                const auto mutated = assemble(privateTableModuleSource(
                    "%writeElement = " + std::string(accessName) + " %tableElement %table %zero\n"
                    "OpStore %writeElement %lane\n"
                    "%readElement = " + std::string(accessName) + " %tableElement %table %one\n"
                    "%loaded = OpLoad %uint %readElement\n"
                    "OpStore %output %loaded\n", functionTable));
                static_cast<void>(ShaderRecompiler::ValidateAndOptimizeSpirv(mutated, Vulkan11, Spirv13, false, false));
                const auto specializedMutated = ShaderRecompiler::SpecializeSpirv(mutated);
                static_cast<void>(ShaderRecompiler::ValidateAndOptimizeSpirv(specializedMutated, Vulkan11, Spirv13, false, false));
                check(opcodeCount(specializedMutated, accessOp) == 2u, label + ": mutated table access chain was removed");
                check(opcodeCount(specializedMutated, spv::OpLoad) == 2u, label + ": mutated table load was folded despite a store through an access chain");
            } catch (const std::exception& error) {
                check(false, label + " table specialization: " + error.what());
            }
        }
    }
}

void testValidatedInputSkipsOnlyThePreCheck() {
    const char* mode = std::getenv("APS5_SPIRV_OPT");
    const bool optimizationEnabled = mode == nullptr || std::string(mode) != "none";
    spvtools::SpirvTools validator(SPV_ENV_VULKAN_1_1);
    const auto valid = assemble(moduleSource(Types.front(), false, ArithmeticSupport::StorageOnly));
    check(validator.Validate(valid), "validated-input fixture is invalid");
    try {
        const auto checked = ShaderRecompiler::ValidateAndOptimizeSpirv(valid, Vulkan11, Spirv13, false, true, false, false);
        const auto trusted = ShaderRecompiler::ValidateAndOptimizeSpirv(valid, Vulkan11, Spirv13, false, true, false, true);
        check(checked == trusted, "the validated-input flag changed the optimized module");
        check(validator.Validate(trusted), "the validated-input flag produced invalid SPIR-V");
        check(ShaderRecompiler::ValidateAndOptimizeSpirv(valid, Vulkan11, Spirv13, false, false, false, false) == valid, "the untrusted none-optimization path changed the module");
        check(ShaderRecompiler::ValidateAndOptimizeSpirv(valid, Vulkan11, Spirv13, false, false, false, true) == valid, "the validated-input none-optimization path changed the module");
        if (optimizationEnabled) {
            auto invalid = moduleSource(Types.front(), false, ArithmeticSupport::StorageOnly);
            invalid.insert(invalid.find("%main = OpFunction"), "%illegal = OpConstantNull %small\n");
            invalid.insert(invalid.find("OpReturn"), "OpStore %address %illegal\n");
            const auto words = assemble(invalid);
            bool rejected = false;
            try {
                static_cast<void>(ShaderRecompiler::ValidateAndOptimizeSpirv(words, Vulkan11, Spirv13, false, true, false, true));
            } catch (const std::exception&) {
                rejected = true;
            }
            check(rejected, "the validated-input flag let invalid SPIR-V through optimization");
        }
        const std::string brokenSource =
            "OpCapability Shader\nOpMemoryModel Logical GLSL450\nOpEntryPoint GLCompute %main \"main\"\n"
            "OpExecutionMode %main LocalSize 1 1 1\nOpDecorate %v DescriptorSet 0\nOpDecorate %v Binding 0\n"
            "OpMemberDecorate %s 0 Offset 0\nOpDecorate %s Block\n%void = OpTypeVoid\n%fn = OpTypeFunction %void\n"
            "%u = OpTypeInt 32 0\n%z = OpConstant %u 0\n%s = OpTypeStruct %u\n%ps = OpTypePointer StorageBuffer %s\n"
            "%pu = OpTypePointer StorageBuffer %u\n%main = OpFunction %void None %fn\n%l = OpLabel\n"
            "%p = OpAccessChain %pu %v %z\nOpStore %p %z\nOpReturn\nOpFunctionEnd\n";
        const auto broken = assemble(brokenSource);
        check(!validator.Validate(broken), "the broken-module fixture validates");
        bool rejectedFinal = false;
        try {
            static_cast<void>(ShaderRecompiler::ValidateAndOptimizeSpirv(broken, Vulkan11, Spirv13, false, false));
        } catch (const std::exception&) {
            rejectedFinal = true;
        }
        check(rejectedFinal, "the final-step call accepted a broken module");
    } catch (const std::exception& error) {
        check(false, std::string("validated-input flag: ") + error.what());
    }
}

}

void testNoneDuplicateBallotModule() {
    const auto module = assemble(ballotModuleSource(R"(%first = OpGroupNonUniformBallot %uvec4 %subgroup %predicate
%different = OpGroupNonUniformBallot %uvec4 %subgroup %other
%second = OpGroupNonUniformBallot %uvec4 %subgroup %predicate
%third = OpGroupNonUniformBallot %uvec4 %subgroup %predicate
%sum = OpIAdd %uvec4 %second %third
OpStore %slot1 %first
OpStore %slot2 %different
OpStore %slot3 %sum
)"));
    const char* mode = std::getenv("APS5_SPIRV_OPT");
    check(mode != nullptr && std::string(mode) == "none", "duplicate ballot regression requires APS5_SPIRV_OPT=none");
    std::size_t descriptorBindings = 0;
    for (std::size_t offset = 5; offset < module.size(); offset += module[offset] >> spv::WordCountShift) {
        if ((module[offset] & spv::OpCodeMask) == spv::OpDecorate && module[offset + 2] == spv::DecorationBinding) ++descriptorBindings;
    }
    check(descriptorBindings == 1, "duplicate ballot fixture does not retain its descriptor");
    std::array<std::uint32_t, 4> ballotResults{};
    std::uint32_t ballotType = 0;
    std::size_t ballotIndex = 0;
    for (std::size_t offset = 5; offset < module.size(); offset += module[offset] >> spv::WordCountShift) {
        if ((module[offset] & spv::OpCodeMask) == spv::OpGroupNonUniformBallot) {
            ballotType = module[offset + 1];
            if (ballotIndex < ballotResults.size()) ballotResults[ballotIndex] = module[offset + 2];
            ++ballotIndex;
        }
    }
    check(ballotIndex == ballotResults.size(), "duplicate ballot fixture does not contain four ballots");
    if (ballotIndex != ballotResults.size()) return;
    try {
        const auto output = ShaderRecompiler::ValidateAndOptimizeSpirv(module, Vulkan11, Spirv13, false);
        spvtools::SpirvTools tools(SPV_ENV_VULKAN_1_1);
        check(tools.Validate(output), "collapsed duplicate-ballot module is invalid");
        check(output.size() == module.size() - 2, "duplicate ballots did not become one-word copies");
        check(opcodeCount(output, spv::OpGroupNonUniformBallot) == 2 && opcodeCount(output, spv::OpCopyObject) == 2, "duplicate ballots were not collapsed");
        check(opcodeCount(output, spv::OpStore) == opcodeCount(module, spv::OpStore), "ballot collapse changed observable stores");
        check(capabilities(output) == capabilities(module), "ballot collapse changed module capabilities");
        check(output[0] == module[0] && output[1] == module[1] && output[3] == module[3] && output[4] == module[4], "ballot collapse changed the module header");
        std::vector<std::uint32_t> copies;
        for (std::size_t offset = 5; offset < output.size(); offset += output[offset] >> spv::WordCountShift) {
            const auto opcode = output[offset] & spv::OpCodeMask;
            if (opcode != spv::OpCopyObject) continue;
            check(output[offset + 1] == ballotType, "ballot replacement has the wrong result type");
            copies.push_back(output[offset + 2]);
            check(output[offset + 3] == ballotResults[0], "a repeated ballot does not copy the first ballot result");
        }
        check(copies == std::vector<std::uint32_t>{ballotResults[2], ballotResults[3]}, "ballot replacements do not preserve consumer result ids");
        check(ShaderRecompiler::ValidateAndOptimizeSpirv(output, Vulkan11, Spirv13, false) == output, "ballot collapse is not stable");
    } catch (const std::exception& error) {
        check(false, std::string("duplicate-ballot module: ") + error.what());
    }
}

void testStorageOnlyNarrowTypesStillFoldWideConstants(bool optimizationEnabled) {
    const std::string source = R"(OpCapability Shader
OpCapability StorageBuffer8BitAccess
OpCapability SignedZeroInfNanPreserve
OpExtension "SPV_KHR_8bit_storage"
OpExtension "SPV_KHR_float_controls"
OpExtension "SPV_KHR_storage_buffer_storage_class"
OpMemoryModel Logical GLSL450
OpEntryPoint GLCompute %main "main"
OpExecutionMode %main LocalSize 1 1 1
OpExecutionMode %main SignedZeroInfNanPreserve 32
OpDecorate %block Block
OpMemberDecorate %block 0 Offset 0
OpMemberDecorate %block 1 Offset 4
OpDecorate %buf DescriptorSet 0
OpDecorate %buf Binding 0
%void = OpTypeVoid
%bool = OpTypeBool
%u8 = OpTypeInt 8 0
%u32 = OpTypeInt 32 0
%fn = OpTypeFunction %void
%zero = OpConstant %u32 0
%one = OpConstant %u32 1
%two = OpConstant %u32 2
%three = OpConstant %u32 3
%four = OpConstant %u32 4
%mask = OpConstant %u32 255
%big = OpConstant %u32 257
%block = OpTypeStruct %u8 %u32
%block_ptr = OpTypePointer StorageBuffer %block
%u8_ptr = OpTypePointer StorageBuffer %u8
%u32_ptr = OpTypePointer StorageBuffer %u32
%buf = OpVariable %block_ptr StorageBuffer
%main = OpFunction %void None %fn
%entry = OpLabel
%p8 = OpAccessChain %u8_ptr %buf %zero
%p32 = OpAccessChain %u32_ptr %buf %one
%in = OpLoad %u32 %p32
%c1 = OpIAdd %u32 %one %two
%c2 = OpShiftLeftLogical %u32 %c1 %two
%c3 = OpBitwiseAnd %u32 %c2 %mask
%c4 = OpIAdd %u32 %c3 %four
%cond = OpIEqual %bool %c1 %three
%sel = OpSelect %u32 %cond %c4 %zero
%x0 = OpBitwiseAnd %u32 %in %zero
%x1 = OpBitwiseOr %u32 %in %x0
%x2 = OpShiftLeftLogical %u32 %x1 %zero
%x3 = OpShiftRightLogical %u32 %x2 %zero
%x4 = OpIAdd %u32 %x3 %sel
OpSelectionMerge %merge None
OpBranchConditional %cond %live %dead
%live = OpLabel
%nb = OpUConvert %u8 %big
OpStore %p8 %nb
OpStore %p32 %x4
OpBranch %merge
%dead = OpLabel
%d0 = OpIAdd %u32 %in %big
%d1 = OpIAdd %u32 %d0 %c4
%d2 = OpBitwiseOr %u32 %d1 %mask
OpStore %p32 %d2
OpBranch %merge
%merge = OpLabel
OpReturn
OpFunctionEnd
)";
    const auto input = assemble(source);
    spvtools::SpirvTools validator(SPV_ENV_VULKAN_1_1);
    check(validator.Validate(input), "storage-only wide folding fixture is invalid");
    try {
        const auto output = ShaderRecompiler::ValidateAndOptimizeSpirv(input, Vulkan11, Spirv13, false, true, true);
        check(validator.Validate(output), "storage-only wide folding output is invalid");
        check(capabilities(output) == capabilities(input), "storage-only wide folding changed capabilities");
        check(opcodeCount(output, spv::OpUConvert) == 1u, "storage-only wide folding dropped or altered narrow conversion");
        if (!optimizationEnabled) {
            check(output == input, "none mode changed storage-only wide folding fixture");
        } else {
#if ANYPS5_SPIRV_TOOLS_LIMITED_USE_FOLD_GUARD
            check(opcodeCount(output, spv::OpStore) == 2u, "storage-only wide folding did not preserve live stores");
            check(opcodeCount(output, spv::OpBranchConditional) == 0u, "storage-only wide folding retained constant branch");
            check(opcodeCount(output, spv::OpSelect) == 0u, "storage-only wide folding retained constant select");
            check(opcodeCount(output, spv::OpBitwiseAnd) == 0u, "storage-only wide folding retained constant bitwise and");
            check(opcodeCount(output, spv::OpBitwiseOr) == 0u, "storage-only wide folding retained redundant bitwise or");
            check(opcodeCount(output, spv::OpShiftLeftLogical) == 0u, "storage-only wide folding retained constant shift left");
            check(opcodeCount(output, spv::OpShiftRightLogical) == 0u, "storage-only wide folding retained zero shift right");
            check(opcodeCount(output, spv::OpIAdd) == 1u, "storage-only wide folding did not fold constant additions");
            std::uint32_t u32Type = 0;
            std::map<std::uint32_t, std::uint32_t> constants32;
            std::set<std::uint32_t> loadedIds;
            std::vector<std::pair<std::uint32_t, std::uint32_t>> iaddOperands;
            for (std::size_t offset = 5; offset < output.size(); offset += output[offset] >> spv::WordCountShift) {
                const auto opcode = output[offset] & spv::OpCodeMask;
                const auto count = output[offset] >> spv::WordCountShift;
                if (opcode == spv::OpTypeInt && count == 4u && output[offset + 2u] == 32u && output[offset + 3u] == 0u) u32Type = output[offset + 1u];
                if (opcode == spv::OpConstant && count == 4u && u32Type != 0u && output[offset + 1u] == u32Type) constants32[output[offset + 2u]] = output[offset + 3u];
                if (opcode == spv::OpLoad && count >= 4u) loadedIds.insert(output[offset + 2u]);
                if (opcode == spv::OpIAdd && count == 5u) iaddOperands.emplace_back(output[offset + 3u], output[offset + 4u]);
            }
            const auto addsLoadedAnd16 = [&](std::pair<std::uint32_t, std::uint32_t> ops) {
                const auto is16 = [&](std::uint32_t id) {
                    const auto found = constants32.find(id);
                    return found != constants32.end() && found->second == 16u;
                };
                return (loadedIds.contains(ops.first) && is16(ops.second)) || (loadedIds.contains(ops.second) && is16(ops.first));
            };
            check(iaddOperands.size() == 1u && addsLoadedAnd16(iaddOperands[0]), "storage-only wide folding did not fold OpIAdd constant to 16");
#endif
        }
    } catch (const std::exception& error) {
        check(false, std::string("storage-only wide folding: ") + error.what());
    }
}

void testUnchangedOptimizerOutput() {
    const auto empty = assemble(R"(OpCapability Shader
OpMemoryModel Logical GLSL450
OpEntryPoint GLCompute %main "main"
OpExecutionMode %main LocalSize 1 1 1
%void = OpTypeVoid
%fn = OpTypeFunction %void
%main = OpFunction %void None %fn
%entry = OpLabel
OpReturn
OpFunctionEnd
)");
    const auto stored = assemble(R"(OpCapability Shader
OpExtension "SPV_KHR_storage_buffer_storage_class"
OpMemoryModel Logical GLSL450
OpEntryPoint GLCompute %main "main"
OpExecutionMode %main LocalSize 8 1 1
OpDecorate %block Block
OpMemberDecorate %block 0 Offset 0
OpDecorate %buffer DescriptorSet 0
OpDecorate %buffer Binding 0
%void = OpTypeVoid
%fn = OpTypeFunction %void
%uint = OpTypeInt 32 0
%block = OpTypeStruct %uint
%ptr = OpTypePointer StorageBuffer %block
%uintPtr = OpTypePointer StorageBuffer %uint
%zero = OpConstant %uint 0
%value = OpConstant %uint 42
%buffer = OpVariable %ptr StorageBuffer
%main = OpFunction %void None %fn
%entry = OpLabel
%element = OpAccessChain %uintPtr %buffer %zero
OpStore %element %value
OpReturn
OpFunctionEnd
)");
    spvtools::SpirvTools tools(SPV_ENV_VULKAN_1_1);
    for (const auto* source : {&empty, &stored}) {
        const auto output = ShaderRecompiler::ValidateAndOptimizeSpirv(*source, Vulkan11, Spirv13, false);
        check(output == *source, "optimizer changed a module with nothing to fold");
        check(tools.Validate(output), "unchanged optimizer output is invalid");
    }
}

void testValidatedInputUnchangedModuleIsRejected() {
    const auto invalid = assemble(R"(OpCapability Shader
OpExtension "SPV_KHR_storage_buffer_storage_class"
OpMemoryModel Logical GLSL450
OpEntryPoint GLCompute %main "main"
OpExecutionMode %main LocalSize 1 1 1
OpDecorate %block Block
OpMemberDecorate %block 0 Offset 0
OpDecorate %buffer DescriptorSet 0
OpDecorate %buffer Binding 0
%void = OpTypeVoid
%fn = OpTypeFunction %void
%uint = OpTypeInt 32 0
%float = OpTypeFloat 32
%block = OpTypeStruct %uint
%ptr = OpTypePointer StorageBuffer %block
%uintPtr = OpTypePointer StorageBuffer %uint
%zero = OpConstant %uint 0
%fvalue = OpConstant %float 1.5
%buffer = OpVariable %ptr StorageBuffer
%main = OpFunction %void None %fn
%entry = OpLabel
%element = OpAccessChain %uintPtr %buffer %zero
OpStore %element %fvalue
OpReturn
OpFunctionEnd
)");
    spvtools::SpirvTools tools(SPV_ENV_VULKAN_1_1);
    check(!tools.Validate(invalid), "the unchanged-module fixture is valid");
    bool rejected = false;
    try {
        static_cast<void>(ShaderRecompiler::ValidateAndOptimizeSpirv(invalid, Vulkan11, Spirv13, false, true, false, true));
    } catch (const std::exception&) {
        rejected = true;
    }
    check(rejected, "the validated-input flag let an unchanged invalid module through");
}

int main(int argc, char** argv) {
    if (argc == 2 && std::string(argv[1]) == "--none-duplicate-ballots") {
        testNoneDuplicateBallotModule();
        if (failures != 0) return 1;
        std::puts("SPIR-V duplicate-ballot regression passed");
        return 0;
    }
    const char* mode = std::getenv("APS5_SPIRV_OPT");
    const bool optimizationEnabled = mode == nullptr || std::string(mode) != "none";
    testNarrowConversions(optimizationEnabled);
    testStorageOnlyNarrowTypesStillFoldWideConstants(optimizationEnabled);
    testLargeFunctionArray();
    testSpecializedSelectionExitSpirv16();
    testSpecializedSelectionExitSpirv16(true);
    testInvalidInputIsRejected();
    testValidatedInputSkipsOnlyThePreCheck();
    testSpecializedSelectionExit();
    testSpecializedStructuredSwitchAndSameTargetBranch();
    testSpecializedEarlyReturnNestedSelection();
    testSpecializedTrampolineChainCollapses();
    testSpecializedDeadContinue();
    testLongControlFlow(optimizationEnabled, false);
    testLongControlFlow(optimizationEnabled, true);
    testSpecializedConstantsAreShared();
    testFoldedConstantUsedByUndecodedInstructionIsKept();
    testSharedConstantsAreNotCopiedForUndecodedUsers();
    testSharedBooleanConstantsKeepTheirValues();
    testSpecializedPrivateCompositeTableLoad();
    testBallotsMergedIntoOneBlockShareOneBallot(optimizationEnabled);
    testUnchangedOptimizerOutput();
    testValidatedInputUnchangedModuleIsRejected();
    if (failures != 0) {
        std::fprintf(stderr, "%d optimizer check(s) failed\n", failures);
        return 1;
    }
    std::puts("SPIR-V optimizer checks passed");
    return 0;
}
