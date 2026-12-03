#include "prx/libSceAgcDriver/Execution/include/VulkanDevice.hpp"
#include <spirv/unified1/spirv.hpp>
#include <cstddef>
#include <cstdint>
#include <initializer_list>
#include <iostream>
#include <stdexcept>
#include <string>
#include <vector>

namespace {

void Require(bool condition, const std::string& message) {
    if (!condition) throw std::runtime_error("compute build shape: " + message);
}

struct Module {
    std::vector<std::uint32_t> words{0x07230203u, 0x00010000u, 0u, 20u, 0u};
    std::size_t firstFunction = 0;
    std::size_t firstFunctionWords = 0;

    void Op(spv::Op opcode, std::initializer_list<std::uint32_t> operands) {
        words.push_back((static_cast<std::uint32_t>(operands.size() + 1u) << 16u) | static_cast<std::uint32_t>(opcode));
        words.insert(words.end(), operands);
    }
};

Module TwoFunctions() {
    Module module;
    module.Op(spv::OpCapability, {1u});
    module.firstFunction = module.words.size();
    module.Op(spv::OpFunction, {2u, 3u, 0u, 4u});
    module.Op(spv::OpLabel, {5u});
    module.Op(spv::OpSelectionMerge, {6u, 0u});
    module.Op(spv::OpBranchConditional, {7u, 8u, 6u});
    module.Op(spv::OpLabel, {8u});
    module.Op(spv::OpLoopMerge, {9u, 10u, 0u});
    module.Op(spv::OpBranch, {10u});
    module.Op(spv::OpLabel, {10u});
    module.Op(spv::OpSwitch, {11u, 9u});
    module.Op(spv::OpLabel, {9u});
    module.Op(spv::OpFunctionCall, {2u, 12u, 13u});
    module.Op(spv::OpReturn, {});
    module.Op(spv::OpFunctionEnd, {});
    module.firstFunctionWords = module.words.size() - module.firstFunction;
    module.Op(spv::OpFunction, {2u, 13u, 0u, 4u});
    module.Op(spv::OpLabel, {14u});
    module.Op(spv::OpSwitch, {15u, 16u});
    module.Op(spv::OpLabel, {16u});
    module.Op(spv::OpReturn, {});
    module.Op(spv::OpFunctionEnd, {});
    return module;
}

std::string Describe(const AgcDriver::SpirvShape& shape) {
    return std::to_string(shape.functions) + " functions, largest " + std::to_string(shape.largestFunctionWords) + " words, " + std::to_string(shape.loops) + " loops, " + std::to_string(shape.switches) + " switches, " + std::to_string(shape.selections) + " selections, " + std::to_string(shape.calls) + " calls";
}

void CountsTheShape() {
    const auto module = TwoFunctions();
    const auto shape = AgcDriver::DescribeSpirvShape(module.words);
    const auto expected = "2 functions, largest " + std::to_string(module.firstFunctionWords) + " words, 1 loops, 2 switches, 1 selections, 1 calls";
    Require(Describe(shape) == expected, "a module of two functions was described as " + Describe(shape) + ", expected " + expected);
}

void StopsAtAZeroWordCount() {
    auto module = TwoFunctions();
    module.words.push_back(static_cast<std::uint32_t>(spv::OpLoopMerge));
    module.Op(spv::OpLoopMerge, {9u, 10u, 0u});
    const auto shape = AgcDriver::DescribeSpirvShape(module.words);
    Require(shape.loops == 1u && shape.functions == 2u, "the walk went past an instruction with a zero word count: " + Describe(shape));
    Require(AgcDriver::DescribeSpirvShape(std::span<const std::uint32_t>(module.words.data(), 5u)).functions == 0u, "a header without instructions was described with functions");
}

void FormatsTheDetails() {
    const auto shape = AgcDriver::DescribeSpirvShape(TwoFunctions().words);
    const auto atUse = AgcDriver::ComputePipelineBuildDetails(0x1064a9b000ull, AgcDriver::ComputeBuildOrigin::AtUse, shape);
    Require(atUse == "program 0x1064a9b000, at use; " + Describe(shape), "a build at use was described as \"" + atUse + "\"");
    const auto ahead = AgcDriver::ComputePipelineBuildDetails(0x1064a9b000ull, AgcDriver::ComputeBuildOrigin::Ahead, shape);
    Require(ahead == "program 0x1064a9b000, ahead; " + Describe(shape), "a build ahead was described as \"" + ahead + "\"");
    const auto replayed = AgcDriver::ComputePipelineBuildDetails(0, AgcDriver::ComputeBuildOrigin::JournalReplay, shape);
    Require(replayed == "program 0x0, journal replay; " + Describe(shape), "a journal replay build was described as \"" + replayed + "\"");
}

}

int main() {
    try {
        CountsTheShape();
        StopsAtAZeroWordCount();
        FormatsTheDetails();
        std::cout << "compute build shape tests passed\n";
        return 0;
    } catch (const std::exception& error) {
        std::cerr << error.what() << '\n';
        return 1;
    }
}
