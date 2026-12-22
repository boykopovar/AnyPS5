#include "prx/libSceAgcDriver/Graphics/include/ShaderResources.hpp"
#include <cstdio>
#include <optional>
#include <stdexcept>
#include <vector>

using namespace AgcDriver;
using Graphics::ContentKeyComponent;
using Graphics::ContentKeyDiff;
using Graphics::ShaderResources;
using ShaderRecompiler::DescriptorImageShape;
using ShaderRecompiler::DescriptorRole;

namespace {

void check(bool condition, const char* message) {
    if (!condition) throw std::runtime_error(message);
}

struct Binding {
    DescriptorRole role;
    std::vector<std::uint32_t> words;
    std::uint32_t count = 1;
    std::vector<DescriptorImageShape> shapes;
    bool extraMipLoad = false;
};

std::vector<std::uint32_t> shaderKey(bool dataWords, bool movable, const std::vector<Binding>& bindings) {
    ShaderRecompiler::RecompileResult program{};
    program.variantId = 7;
    for (const auto& binding : bindings) {
        auto& descriptor = program.bindings.emplace_back();
        descriptor.role = binding.role;
        descriptor.count = binding.count;
        descriptor.guestDescriptor = binding.words;
        descriptor.imageShapes = binding.shapes;
        if (binding.role == DescriptorRole::GuestImages) descriptor.imageExtraMipLoad = {binding.extraMipLoad};
    }
    return ShaderResources::ContentKey({ShaderRecompiler::ShaderStage::Compute, &program, 0}, dataWords, movable);
}

std::vector<std::uint32_t> drawKey(std::uint32_t device, const std::vector<std::uint32_t>& stage, std::uint32_t target) {
    std::vector<std::uint32_t> key{0xffffffffu, device, 0u, 1u, static_cast<std::uint32_t>(stage.size())};
    key.insert(key.end(), stage.begin(), stage.end());
    key.push_back(1u);
    for (const auto word : {target, 0u, 0x100u, 0u, 0u, 0u, 0u, 0u}) key.push_back(word);
    return key;
}

std::vector<Binding> bindings() {
    return {{DescriptorRole::GuestBuffers, {10, 11, 12, 13}}, {DescriptorRole::GuestImages, {20, 21, 22, 23, 24, 25, 26, 27}}, {DescriptorRole::GuestSamplers, {30, 31, 32, 33}}, {DescriptorRole::ShaderData, {40, 41, 42, 43}}};
}

void expectOnly(const ContentKeyDiff& diff, std::optional<ContentKeyComponent> component, const char* message) {
    for (std::size_t i = 0; i < diff.size(); ++i) {
        check(diff[i] == (component && i == static_cast<std::size_t>(*component)), message);
    }
}

void testDispatchKey() {
    ContentKeyDiff diff;
    const auto base = shaderKey(true, false, bindings());
    check(ShaderResources::DiffContentKeys(base, base, false, diff), "equal keys were not comparable");
    expectOnly(diff, std::nullopt, "equal keys reported a difference");
    const auto change = [&](std::size_t binding, std::size_t word, ContentKeyComponent expected, const char* message) {
        auto changed = bindings();
        changed[binding].words[word] += 1;
        check(ShaderResources::DiffContentKeys(base, shaderKey(true, false, changed), false, diff), message);
        expectOnly(diff, expected, message);
    };
    change(0, 0, ContentKeyComponent::BufferWord0, "V# word 0");
    change(0, 1, ContentKeyComponent::BufferWord1, "V# word 1");
    change(0, 2, ContentKeyComponent::BufferWord2, "V# word 2");
    change(0, 3, ContentKeyComponent::BufferWord3, "V# word 3");
    change(1, 5, ContentKeyComponent::Image, "image descriptor word");
    change(2, 1, ContentKeyComponent::Sampler, "sampler word");
    change(3, 2, ContentKeyComponent::ShaderData, "shader data word");
    auto extraMip = bindings();
    extraMip[1].extraMipLoad = true;
    check(ShaderResources::DiffContentKeys(base, shaderKey(true, false, extraMip), false, diff), "extra mip load flag was not comparable");
    expectOnly(diff, ContentKeyComponent::Other, "extra mip load flag");
    auto two = bindings();
    two[0].words[0] += 1;
    two[0].words[3] += 1;
    check(ShaderResources::DiffContentKeys(base, shaderKey(true, false, two), false, diff), "two components");
    check(diff[static_cast<std::size_t>(ContentKeyComponent::BufferWord0)] && diff[static_cast<std::size_t>(ContentKeyComponent::BufferWord3)] && !diff[static_cast<std::size_t>(ContentKeyComponent::BufferWord1)], "two components in one miss are both counted");
    auto fewer = bindings();
    fewer.pop_back();
    check(!ShaderResources::DiffContentKeys(base, shaderKey(true, false, fewer), false, diff), "different shapes were compared");
    expectOnly(diff, ContentKeyComponent::Layout, "shape change is a layout change");
    const auto noData = shaderKey(false, false, bindings());
    auto changedData = bindings();
    changedData[3].words[0] += 1;
    check(ShaderResources::DiffContentKeys(noData, shaderKey(false, false, changedData), false, diff), "data words left out");
    expectOnly(diff, std::nullopt, "data words are not part of the key without dataWords");
    std::vector<Binding> table{{DescriptorRole::ImageTable, {50, 51, 52, 53, 54, 55, 56, 57}, 1, {DescriptorImageShape::Image2D}}, {DescriptorRole::SamplerTable, {60, 61, 62, 63}}};
    const auto tableBase = shaderKey(true, false, table);
    auto tableWord = table;
    tableWord[0].words[2] += 1;
    check(ShaderResources::DiffContentKeys(tableBase, shaderKey(true, false, tableWord), false, diff), "image table word");
    expectOnly(diff, ContentKeyComponent::Image, "image table word");
    auto tableShape = table;
    tableShape[0].shapes[0] = DescriptorImageShape::Image2DArray;
    check(ShaderResources::DiffContentKeys(tableBase, shaderKey(true, false, tableShape), false, diff), "image table shape");
    expectOnly(diff, ContentKeyComponent::Image, "image table shape");
    auto samplerWord = table;
    samplerWord[1].words[1] += 1;
    check(ShaderResources::DiffContentKeys(tableBase, shaderKey(true, false, samplerWord), false, diff), "sampler table word");
    expectOnly(diff, ContentKeyComponent::Sampler, "sampler table word");
}

std::vector<std::uint32_t> withDevice(std::vector<std::uint32_t> key, std::uint32_t device) {
    key.push_back(device);
    key.push_back(0u);
    return key;
}

void testDispatchKeyWithDevice() {
    ContentKeyDiff diff;
    const auto base = withDevice(shaderKey(false, false, bindings()), 5);
    check(ShaderResources::DiffContentKeys(base, base, false, diff), "dispatch key with device words was not comparable");
    expectOnly(diff, std::nullopt, "equal dispatch keys with device words reported a difference");
    auto buffer = bindings();
    buffer[0].words[0] += 1;
    check(ShaderResources::DiffContentKeys(base, withDevice(shaderKey(false, false, buffer), 5), false, diff), "dispatch V# word 0 with device words");
    expectOnly(diff, ContentKeyComponent::BufferWord0, "dispatch V# word 0 with device words");
    check(ShaderResources::DiffContentKeys(base, withDevice(shaderKey(false, false, bindings()), 6), false, diff), "dispatch device change");
    expectOnly(diff, ContentKeyComponent::Other, "dispatch device change");
}

void testRealContentKey() {
    using namespace ShaderRecompiler;
    RecompileResult program;
    program.variantId = 0x123456789abcdef0ull;
    DescriptorBinding table{};
    table.kind = DescriptorKind::StorageImage;
    table.role = DescriptorRole::ImageStorageTable;
    table.descriptorSet = 0;
    table.binding = RuntimeAbi::ImageStorageTableBinding;
    table.count = 33;
    table.guestDescriptor.resize(static_cast<std::size_t>(table.count) * 8u);
    for (std::size_t i = 0; i < table.guestDescriptor.size(); ++i) table.guestDescriptor[i] = static_cast<std::uint32_t>(0x1000u + i);
    table.imageWritten.assign(table.count, true);
    table.imageUintStorage.assign(table.count, false);
    table.samplerDepthCompare.assign(table.count, false);
    table.imageDepthCompare.assign(table.count, false);
    table.imageAtomic.assign(table.count, false);
    table.samplerUnnormalized.assign(table.count, false);
    table.samplerIntegerBorder.assign(table.count, false);
    table.samplerCoordinatesIgnored.assign(table.count, false);
    table.imageUnnormalized.assign(table.count, false);
    table.imageUnnormalizedBaseLevel.assign(table.count, false);
    table.imageExtraMipLoad.assign(table.count, false);
    table.bufferWritten.assign(table.count, false);
    table.imageSamplers.assign(table.count, 0x12345678u);
    table.imageShapes.assign(table.count, DescriptorImageShape::Image2D);
    program.bindings.push_back(std::move(table));
    DescriptorBinding buffers{};
    buffers.kind = DescriptorKind::StorageBuffer;
    buffers.role = DescriptorRole::GuestBuffers;
    buffers.descriptorSet = 0;
    buffers.binding = 0;
    buffers.count = 33;
    buffers.guestDescriptor.resize(static_cast<std::size_t>(buffers.count) * 4u);
    for (std::size_t i = 0; i < buffers.guestDescriptor.size(); ++i) buffers.guestDescriptor[i] = static_cast<std::uint32_t>(0x2000u + i);
    buffers.bufferWritten.assign(buffers.count, false);
    buffers.bufferReadExtent.assign(buffers.count, 12u);
    program.bindings.push_back(std::move(buffers));

    const Graphics::CompiledShader shader{ShaderStage::Compute, &program, 0};
    const auto base = ShaderResources::ContentKey(shader, true, false);
    const auto packedWords = [](std::size_t bits) { return (bits + 31u) / 32u; };
    std::size_t expectedWords = 5u;
    for (const auto& binding : program.bindings) {
        expectedWords += 8u + binding.guestDescriptor.size() + 12u + 1u + binding.imageSamplers.size() * 2u + 1u + binding.imageShapes.size()
            + 1u + binding.bufferReadExtent.size();
        for (const auto* flags : {&binding.imageWritten, &binding.imageUintStorage, &binding.samplerDepthCompare, &binding.imageDepthCompare, &binding.imageAtomic, &binding.samplerUnnormalized, &binding.samplerIntegerBorder, &binding.samplerCoordinatesIgnored, &binding.imageUnnormalized, &binding.imageUnnormalizedBaseLevel, &binding.imageExtraMipLoad, &binding.bufferWritten}) {
            expectedWords += packedWords(flags->size());
        }
    }
    check(base.size() == expectedWords, "real content key serialized a different word count than expected");
    std::vector<std::uint32_t> appended;
    ShaderResources::AppendContentKey(shader, true, false, appended);
    check(appended == base, "AppendContentKey disagreed with ContentKey");
    ContentKeyDiff diff;
    check(ShaderResources::DiffContentKeys(base, base, false, diff), "real content key was not self-comparable");
    expectOnly(diff, std::nullopt, "real self key reported a difference");

    const auto original = program.bindings;
    const auto changed = [&](auto mutate, ContentKeyComponent expected, const char* message) {
        mutate();
        const auto key = ShaderResources::ContentKey(shader, true, false);
        program.bindings = original;
        check(ShaderResources::DiffContentKeys(base, key, false, diff), message);
        expectOnly(diff, expected, message);
    };
    changed([&] { program.bindings[0].imageWritten[32] = false; }, ContentKeyComponent::Other, "real imageWritten word");
    changed([&] { program.bindings[0].imageUintStorage[32] = true; }, ContentKeyComponent::Other, "real imageUintStorage word");
    changed([&] { program.bindings[0].imageExtraMipLoad[32] = true; }, ContentKeyComponent::Other, "real imageExtraMipLoad word");
    changed([&] { program.bindings[0].bufferWritten[32] = true; }, ContentKeyComponent::Other, "real table bufferWritten word");
    changed([&] { program.bindings[0].imageSamplers[32] += 1u; }, ContentKeyComponent::Sampler, "real sampler association");
    changed([&] { program.bindings[0].imageShapes[32] = DescriptorImageShape::Image3D; }, ContentKeyComponent::Image, "real image shape");
    changed([&] { program.bindings[1].guestDescriptor[0] += 1u; }, ContentKeyComponent::BufferWord0, "real buffer word");
    changed([&] { program.bindings[1].bufferWritten[32] = true; }, ContentKeyComponent::Other, "real bufferWritten word");
    changed([&] { program.bindings[1].bufferReadExtent[32] = 4u; }, ContentKeyComponent::Other, "real buffer read extent");
}

void testDrawKey() {
    ContentKeyDiff diff;
    const auto base = drawKey(5, shaderKey(true, true, bindings()), 0x1000);
    const auto compare = [&](const std::vector<std::uint32_t>& key, std::optional<ContentKeyComponent> expected, const char* message) {
        check(ShaderResources::DiffContentKeys(base, key, true, diff), message);
        expectOnly(diff, expected, message);
    };
    compare(drawKey(5, shaderKey(true, true, bindings()), 0x2000), ContentKeyComponent::DrawTarget, "draw target");
    compare(drawKey(6, shaderKey(true, true, bindings()), 0x1000), ContentKeyComponent::Other, "device");
    auto buffer = bindings();
    buffer[0].words[0] += 1;
    compare(drawKey(5, shaderKey(true, true, buffer), 0x1000), ContentKeyComponent::BufferWord0, "draw V# word 0");
    auto data = bindings();
    data[3].words[0] += 1;
    compare(drawKey(5, shaderKey(true, true, data), 0x1000), std::nullopt, "movable draw keys leave data words out");
}

}

int main() {
    try {
        testDispatchKey();
        testDispatchKeyWithDevice();
        testRealContentKey();
        testDrawKey();
        std::puts("Key miss attribution passed");
        return 0;
    } catch (const std::exception& error) {
        std::fprintf(stderr, "%s\n", error.what());
        return 1;
    }
}
