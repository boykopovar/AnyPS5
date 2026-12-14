#include "prx/libSceAgcDriver/Execution/include/Driver/Driver.hpp"
#include "prx/libSceAgcDriver/Graphics/include/ShaderResources.hpp"
#include "Recompiler.hpp"
#include <array>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <exception>
#include <memory>
#include <utility>
#include <vector>

namespace AgcDriver::DriverDetail {

struct DriverTestAccess {
    static void CheckDrawKeyPatches();
};

namespace {

ShaderRecompiler::DescriptorBinding GuestBuffer(std::vector<std::uint32_t> descriptor, bool written) {
    ShaderRecompiler::DescriptorBinding binding{ShaderRecompiler::DescriptorKind::StorageBuffer, ShaderRecompiler::DescriptorRole::GuestBuffers, 0, 0, 1, std::move(descriptor)};
    binding.bufferWritten = {written};
    binding.bufferAtomic = {false};
    binding.bufferRead = {true};
    return binding;
}

}

void DriverTestAccess::CheckDrawKeyPatches() {
    using Graphics::Require;
    using ShaderRecompiler::RecompileResult;
    using ShaderRecompiler::DescriptorKind;
    using ShaderRecompiler::DescriptorRole;
    const bool movable = std::getenv("APS5_NO_MOVED_BUFFER_TEMPLATES") == nullptr;
    const auto key = [&](const RecompileResult& result) {
        const Graphics::CompiledShader shader{ShaderRecompiler::ShaderStage::Vertex, &result, 0};
        return Graphics::ShaderResources::ContentKey(shader, true, movable);
    };
    const auto source = std::make_shared<RecompileResult>();
    source->bindings.push_back(GuestBuffer({0x1000u, 16u << 16u, 4u, 0x20077facu}, false));
    source->bindings.push_back(GuestBuffer({0x2000u, 16u << 16u, 4u, 0x20077facu}, true));
    source->bindings.push_back({DescriptorKind::StorageBuffer, DescriptorRole::ShaderData, 0, 2, 1, {7u}});
    source->bindings.push_back({DescriptorKind::StorageBuffer, DescriptorRole::FlattenedSrt, 0, 3, 1, {8u}});
    source->bindings.push_back(GuestBuffer({0x4000u, 0u, 2u, 0u, 0x5000u, 0u, 2u, 0u}, false));
    source->bindings.back().count = 2;
    source->bindings.push_back(GuestBuffer({0x6000u, 0u, 2u}, false));
    source->pushConstants.resize(8);
    const auto stored = std::make_shared<const std::vector<std::uint32_t>>(key(*source));
    const auto seed = [&](RecompileResult& result) {
        result.drawKeyMemo.words.store(stored);
        result.drawKeyMemo.raw.store(stored.get());
    };
    seed(*source);
    const auto check = [&](const RecompileResult& result, bool same, const char* message) {
        const auto memo = result.drawKeyMemo.words.load();
        const auto raw = result.drawKeyMemo.raw.load();
        Require((key(result) == *stored) == same, "draw key: unexpected key from the patched words");
        Require(same ? memo == stored && raw == stored.get() : !memo && raw == nullptr, message);
    };
    RecompileResult forwarded = *source;
    Require(!forwarded.drawKeyMemo.words.load() && !forwarded.drawKeyMemo.raw.load(), "draw key: an ordinary copy kept the memo");
    seed(forwarded);
    Driver::patchForwardedWord(forwarded, 0, 7u);
    check(forwarded, true, "draw key: lost the key after forwarding an unchanged word");
    Driver::patchForwardedWord(forwarded, 0, 9u);
    check(forwarded, movable, "draw key: stale key after forwarding an indirect user word");
    DispatchVariant flat;
    flat.compiled = source;
    flat.flatBinding = 3;
    flat.dataPositions = {0};
    flat.dataSlots = {0};
    const auto fresh = Driver::patchDataWords(flat, {19u});
    Require(fresh->bindings[3].guestDescriptor[0] == 19u, "draw key: the flat word was not patched");
    check(*fresh, movable, "draw key: lost or stale key after a flat data patch");
    flat.shaderDataPatches = {{0u, 13u}};
    const std::vector<std::uint32_t> words{19u};
    Driver::applyShaderDataPatches(flat, &words);
    Require(flat.compiled->bindings[3].guestDescriptor[0] == 19u && flat.compiled->bindings[2].guestDescriptor[0] == 13u,
            "draw key: a combined patch lost shader or flat words");
    check(*flat.compiled, movable, "draw key: lost or stale key after a combined patch");
    const auto moved = [&](std::vector<std::array<std::uint32_t, 3>> patches, bool same, std::uint32_t slot = 0u) {
        DispatchVariant variant;
        variant.compiled = source;
        variant.shaderDataPatches = {{slot, 13u}};
        variant.descriptorPatches = std::move(patches);
        Driver::applyShaderDataPatches(variant);
        Require(variant.compiled->bindings[2].guestDescriptor[0] == (slot == 0 ? 13u : 7u), "draw key: wrong patched shader word");
        check(*variant.compiled, same, "draw key: lost or stale key after relocation");
    };
    moved({}, movable);
    moved({}, true, 1u);
    moved({{0, 2, 0u}, {0, 2, 4u}}, true, 1u);
    moved({{0, 0, 0x3000u}, {0, 1, (16u << 16u) | 2u}, {0, 2, 12u}}, movable);
    moved({{0, 0, 0u}}, false);
    moved({{0, 1, 8u << 16u}}, false);
    moved({{0, 2, 0u}}, false);
    moved({{0, 3, 0u}}, false);
    moved({{1, 0, 0x3000u}}, false);
    moved({{4, 0, 0x3000u}}, movable);
    moved({{4, 4, 0x3000u}}, false);
    moved({{5, 0, 0x3000u}}, false);
    check(*source, true, "draw key: donor key changed");
    Require(source->bindings[2].guestDescriptor[0] == 7u && source->bindings[3].guestDescriptor[0] == 8u, "draw key: donor data changed");
}

}

int main() {
    try {
        AgcDriver::DriverDetail::DriverTestAccess::CheckDrawKeyPatches();
        return 0;
    } catch (const std::exception& error) {
        std::fprintf(stderr, "%s\n", error.what());
        return 1;
    }
}
