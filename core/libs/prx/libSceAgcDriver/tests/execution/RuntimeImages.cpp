#include "prx/libSceAgcDriver/Graphics/include/Draw.hpp"
#include "Recompiler.hpp"
#include "Optimization/ResourceProgram.hpp"
#include "VulkanTestDevice.hpp"
#include <algorithm>
#include <array>
#include <bit>
#include <cstring>
#include <iostream>
#include <vector>

namespace {

using AgcDriver::Graphics::Require;

alignas(256) std::array<std::array<std::uint32_t, 64>, 2> textures{};
alignas(256) std::array<std::uint32_t, 64> output{};
constexpr std::array<std::uint32_t, 10> code{0x7e3c02ffu, 0x3fa00000u, 0x7e3e02ffu, 0x3f000000u, 0xf09c0108u, 0x00610a1eu, 0x34060082u, 0xe0701000u, 0x80000a03u, 0xbf810000u};

void Run(AgcDriver::VulkanDevice& device) {
    ShaderRecompiler::CompiledShaderArtifact first;
    const std::array formats{20u, 21u, 22u, 34u};
    for (std::uint32_t iteration = 0u; iteration < 17u; ++iteration) {
        const auto format = formats[iteration % formats.size()];
        const bool clamped = (iteration & 4u) != 0u;
        const bool swizzled = (iteration & 8u) != 0u;
        auto& texels = textures[iteration % textures.size()];
        for (std::uint32_t pixel = 0u; pixel < 32u; ++pixel) {
            texels[pixel] = format == 22u ? std::bit_cast<std::uint32_t>(static_cast<float>(pixel + 100u)) : format == 21u ? 0u - pixel - 100u : format == 34u ? (pixel + 100u) | ((pixel + 200u) << 11u) | ((pixel + 300u) << 22u) : pixel + 100u;
        }
        output.fill(0xdeadbeefu);
        const auto bufferAddress = reinterpret_cast<std::uintptr_t>(output.data());
        const auto imageAddress = reinterpret_cast<std::uintptr_t>(texels.data());
        const auto swizzle = swizzled ? (format == 34u ? 0xfadu : 0xfa9u) : 0xfacu;
        std::array<std::uint32_t, 16> userData{static_cast<std::uint32_t>(bufferAddress), static_cast<std::uint32_t>(bufferAddress >> 32u), 256u, 0x31016facu, static_cast<std::uint32_t>(imageAddress >> 8u), static_cast<std::uint32_t>(imageAddress >> 40u) | (format << 20u) | (3u << 30u), 7u, 0x90000000u | swizzle, 0u, 0u, 0u, 0u, clamped ? 2u : 0u, 0u, 0u, 0u};
        if (iteration == 16u) std::fill(userData.begin() + 4u, userData.begin() + 12u, 0u);
        const ShaderRecompiler::ShaderComputeStageInfo compute{{32u, 1u, 1u}, 0u, {false, false, false}, false, 1u};
        ShaderRecompiler::RecompileRequest request{{ShaderRecompiler::ShaderStage::Compute, reinterpret_cast<std::uintptr_t>(code.data()), code, 0u, {}}, {32u, 0u, userData, compute, std::nullopt, std::nullopt, {}}, device.Target(), {0u, 0u, 0u, 128u}};
        const auto shader = ShaderRecompiler::Recompile(request);
        if (first.variantId == 0u) first = shader;
        else Require(shader.cacheHit && shader.variantId == first.variantId, "T#/S# changed the compiled artifact");
        device.Dispatch(shader, 1u, 1u, 1u);
        device.WaitIdle();
        const auto pixel = clamped ? 31u : 8u;
        const auto expected = iteration == 16u ? 0u : swizzled ? (format == 34u ? pixel + 200u : format == 22u ? 0x3f800000u : 1u) : format == 34u ? pixel + 100u : texels[pixel];
        for (std::uint32_t lane = 0u; lane < 32u; ++lane) Require(output[lane] == expected, "runtime image/sampler selection failed: iteration=" + std::to_string(iteration) + " value=" + std::to_string(output[lane]) + " expected=" + std::to_string(expected));
    }
}

bool RunMixedAlpha(AgcDriver::VulkanDevice& device, std::uint32_t pushBytes, bool bufferPipelineExists) {
    auto alphaCode = code;
    alphaCode[4] = 0xf0800808u;
    struct Case {
        std::uint32_t format;
        std::uint32_t swizzle;
        std::uint32_t expected;
    };
    const std::array cases{
        Case{22u, 0x3acu, 0x3f800000u}, Case{22u, 0x9acu, 0x3e800000u},
        Case{20u, 0x3acu, 1u}, Case{56u, 0xfacu, 0u}, Case{22u, 0x1acu, 0u},
        Case{22u, 0x3acu, 0x3f800000u}, Case{22u, 0x9acu, 0x3e800000u}
    };
    std::shared_ptr<const ShaderRecompiler::SourceHandle> prepared;
    ShaderRecompiler::PipelineIdentity floatIdentity{};
    ShaderRecompiler::SharedSpirv floatWords;
    bool push = false;
    const auto before = device.ComputePipelineCounts().created;
    for (std::size_t i = 0; i < cases.size(); ++i) {
        const auto& test = cases[i];
        auto& texels = textures.front();
        texels.fill(test.format == 22u ? 0x3e800000u : 0x00102030u);
        output.fill(0xdeadbeefu);
        const auto bufferAddress = reinterpret_cast<std::uintptr_t>(output.data());
        const auto imageAddress = reinterpret_cast<std::uintptr_t>(texels.data());
        std::array<std::uint32_t, 16> userData{static_cast<std::uint32_t>(bufferAddress), static_cast<std::uint32_t>(bufferAddress >> 32u), 256u, 0x31016facu, static_cast<std::uint32_t>(imageAddress >> 8u), static_cast<std::uint32_t>(imageAddress >> 40u) | (test.format << 20u) | (3u << 30u), 7u, 0x90000000u | test.swizzle, 0u, 0u, 0u, 0u, 0x92u, 0u, 0u, 0u};
        const ShaderRecompiler::ShaderComputeStageInfo compute{{32u, 1u, 1u}, 0u, {false, false, false}, false, 1u};
        ShaderRecompiler::RecompileRequest request{{ShaderRecompiler::ShaderStage::Compute, reinterpret_cast<std::uintptr_t>(alphaCode.data()), alphaCode, 0u, {}}, {32u, 0u, userData, compute, std::nullopt, std::nullopt, {}}, device.Target(), {0u, 0u, 0u, pushBytes}};
        if (!prepared) prepared = ShaderRecompiler::PrepareShader(request);
        const auto invocation = ShaderRecompiler::PreparedShaderInvocation::TryCreate(request, prepared);
        Require(invocation.has_value(), "constant alpha view stopped matching its prepared artifact");
        ShaderRecompiler::SrtRuntime runtime;
        runtime.userData = userData;
        runtime.shaderBase = request.shader.codeAddress;
        const auto captured = invocation->Capture(runtime);
        const auto shader = invocation->Materialize(*captured);
        push = !shader->pushConstants.empty();
        device.Dispatch(*shader, 1u, 1u, 1u);
        device.WaitIdle();
        for (std::uint32_t lane = 0u; lane < 32u; ++lane) Require(output[lane] == test.expected, "prepared constant alpha result is stale or has the wrong numeric type");
        if (i == 1u) {
            const auto created = device.ComputePipelineCounts().created - before;
            std::cout << "sampled component pair: push budget " << pushBytes << ", native pipelines created " << created << '\n';
            Require(created == (bufferPipelineExists && !push ? 0u : 1u), "two selector-only dispatches did not share one native pipeline");
        }
        if (test.format == 22u) {
            const auto identity = AgcDriver::Graphics::DescribedPipelineIdentity(*shader);
            if (floatIdentity.Empty()) {
                floatIdentity = identity;
                floatWords = shader->spirv;
            }
            Require(identity == floatIdentity && shader->spirv == floatWords, "changing the sampled alpha source created another compute pipeline");
        }
    }
    return push;
}


std::vector<std::uint32_t> DispatchData(const ShaderRecompiler::RecompileResult& shader) {
    std::vector<std::uint32_t> words(shader.pushConstants.size() / sizeof(std::uint32_t));
    if (!words.empty()) {
        std::memcpy(words.data(), shader.pushConstants.data(), words.size() * sizeof(std::uint32_t));
        return words;
    }
    const auto data = std::ranges::find(shader.bindings, ShaderRecompiler::DescriptorRole::ShaderData, &ShaderRecompiler::DescriptorBinding::role);
    Require(data != shader.bindings.end(), "two-image shader has neither push constants nor a shader data buffer");
    return {data->guestDescriptor.begin(), data->guestDescriptor.end()};
}

struct TwoImageRun {
    ShaderRecompiler::PipelineIdentity identity;
    bool push = false;
};

TwoImageRun RunTwoImageSelectors(AgcDriver::VulkanDevice& device, std::uint32_t pushBytes, const TwoImageRun* previous) {
    constexpr std::array program{
        0x7e3c02ffu, 0x3fa00000u, 0x7e3e02ffu, 0x3f000000u,
        0xf0800808u, 0x00610a1eu,
        0x34060082u, 0xe0701000u, 0x80000a03u,
        0xf0800808u, 0x00640a1eu,
        0xe0701080u, 0x80000a03u, 0xbf810000u
    };
    constexpr auto one = std::bit_cast<std::uint32_t>(1.0f);
    constexpr auto firstValue = std::bit_cast<std::uint32_t>(0.5f);
    constexpr auto secondValue = std::bit_cast<std::uint32_t>(0.25f);
    textures[0].fill(firstValue);
    textures[1].fill(secondValue);
    std::array<std::uint32_t, 24> userData{};
    const auto buffer = reinterpret_cast<std::uintptr_t>(output.data());
    userData[0] = static_cast<std::uint32_t>(buffer);
    userData[1] = static_cast<std::uint32_t>(buffer >> 32u);
    userData[2] = static_cast<std::uint32_t>(sizeof(output));
    userData[3] = 0x31016facu;
    userData[12] = 0x92u;
    const auto bind = [&](std::size_t slot, std::size_t image, std::uint32_t selectors) {
        const auto address = reinterpret_cast<std::uintptr_t>(textures[image].data());
        userData[slot] = static_cast<std::uint32_t>(address >> 8u);
        userData[slot + 1] = static_cast<std::uint32_t>(address >> 40u) | (22u << 20u) | (3u << 30u);
        userData[slot + 2] = 7u;
        userData[slot + 3] = 0x90000000u | selectors;
    };
    bind(4u, 0u, 0x9acu);
    const ShaderRecompiler::ShaderComputeStageInfo compute{{32u, 1u, 1u}, 0u, {false, false, false}, false, 1u};
    std::shared_ptr<const ShaderRecompiler::SourceHandle> prepared;
    ShaderRecompiler::PipelineIdentity firstIdentity{};
    std::vector<std::uint32_t> firstData;
    bool firstPush = false;
    const auto before = device.ComputePipelineCounts().created;
    for (const bool constant : {true, false}) {
        bind(16u, 1u, constant ? 0x3acu : 0x9acu);
        output.fill(0xdeadbeefu);
        ShaderRecompiler::RecompileRequest request{{ShaderRecompiler::ShaderStage::Compute, reinterpret_cast<std::uintptr_t>(program.data()), program, 0u, {}}, {32u, 0u, userData, compute, std::nullopt, std::nullopt, {}}, device.Target(), {0u, 0u, 0u, pushBytes}};
        if (!prepared) prepared = ShaderRecompiler::PrepareShader(request);
        const auto invocation = ShaderRecompiler::PreparedShaderInvocation::TryCreate(request, prepared);
        Require(invocation.has_value(), "second image selectors stopped matching the prepared artifact");
        ShaderRecompiler::SrtRuntime runtime;
        runtime.userData = userData;
        runtime.shaderBase = request.shader.codeAddress;
        const auto captured = invocation->Capture(runtime);
        Require(captured != nullptr, "two-image shader capture failed");
        const auto shader = invocation->Materialize(*captured);
        Require(shader != nullptr, "two-image shader materialization failed");
        const bool push = shader->shaderDataDwords != 0u && shader->shaderDataDwords * sizeof(std::uint32_t) <= pushBytes;
        Require(shader->pushConstants.empty() != push, "two-image shader used the wrong dispatch data path");
        const auto data = DispatchData(*shader);
        if (constant) {
            firstData = data;
            firstPush = push;
        } else Require(data != firstData, "the second image selectors did not travel in the dispatch data");
        const auto identity = AgcDriver::Graphics::DescribedPipelineIdentity(*shader);
        Require(!identity.Empty(), "two-image shader has no compute pipeline identity");
        if (constant) firstIdentity = identity;
        else Require(identity == firstIdentity, "changing the second image selectors changed the pipeline identity");
        device.Dispatch(*shader, 1u, 1u, 1u);
        device.WaitIdle();
        for (std::size_t lane = 0; lane < 32u; ++lane) {
            Require(output[lane] == firstValue, "first image read used the wrong selector word");
            Require(output[lane + 32u] == (constant ? one : secondValue), "second image read used the wrong selector word");
        }
    }
    const bool shared = previous != nullptr && !previous->push && !firstPush;
    if (shared) Require(firstIdentity == previous->identity, "two budgets that both use the shader data buffer gave different pipeline identities");
    const auto created = device.ComputePipelineCounts().created - before;
    Require(created == (shared ? 0u : 1u), "two-image selector change created another native pipeline");
    return {firstIdentity, firstPush};
}

}

int main() {
    try {
        const auto device = OpenVulkanTestDevice();
        if (!device) return VulkanTestSkipped;
        Run(*device);
        const bool mixedPush = RunMixedAlpha(*device, 128u, false);
        static_cast<void>(RunMixedAlpha(*device, 0u, !mixedPush));
        const auto pushed = RunTwoImageSelectors(*device, 128u, nullptr);
        static_cast<void>(RunTwoImageSelectors(*device, 0u, &pushed));
        std::cout << "runtime image and sampler tests passed\n";
        return 0;
    } catch (const std::exception& error) {
        std::cerr << error.what() << '\n';
        return 1;
    }
}
