#include "prx/libSceAgcDriver/Graphics/include/BarycentricGeometryCache.hpp"
#include <algorithm>
#include <spirv/unified1/spirv.hpp>
#include <utility>

namespace AgcDriver::Graphics {

std::size_t BarycentricGeometryCache::KeyHash::operator()(const Key& key) const {
    std::uint64_t hash = key.vertex.low ^ (key.vertex.high << 1u);
    const auto mix = [&](std::uint64_t value) {
        hash = (hash ^ value) * 0x9e3779b97f4a7c15ull;
        hash ^= hash >> 29u;
    };
    mix(key.parameters.size());
    for (const auto& parameter : key.parameters) mix(parameter.location | (static_cast<std::uint64_t>(parameter.sourceLocation) << 32u) | (parameter.perVertex ? 1ull << 31u : 0u) | (parameter.flat ? 1ull << 30u : 0u));
    mix((key.emulation.smooth ? 1u : 0u) | (key.emulation.linear ? 2u : 0u) | (key.emulation.smoothOffset ? 4u : 0u));
    return static_cast<std::size_t>(hash);
}

BarycentricGeometryCache::Key BarycentricGeometryCache::KeyOf(const ShaderRecompiler::RecompileResult& vertex, const ShaderRecompiler::RecompileResult& fragment, const ShaderRecompiler::SpirvTarget& target, const ShaderRecompiler::GeometryStageLimits& limits) {
    const auto supports = [&](spv::Capability capability) { return static_cast<std::uint32_t>(std::ranges::find(target.supportedCapabilities, static_cast<std::uint32_t>(capability)) != target.supportedCapabilities.end()); };
    return {vertex.spirv.ContentHash(), vertex.parameterExports, fragment.fragmentParameters, fragment.barycentricEmulation,
        {target.vulkanVersion, target.spirvVersion, supports(spv::CapabilityGeometry), supports(spv::CapabilityClipDistance), limits.maxGeometryInputComponents, limits.maxGeometryOutputComponents, limits.maxGeometryOutputVertices, limits.maxGeometryTotalOutputComponents, limits.maxFragmentInputComponents}};
}

std::shared_ptr<const ShaderRecompiler::RecompileResult> BarycentricGeometryCache::Find(const ShaderRecompiler::RecompileResult& vertex, const ShaderRecompiler::RecompileResult& fragment, const ShaderRecompiler::SpirvTarget& target, const ShaderRecompiler::GeometryStageLimits& limits) const {
    const auto key = KeyOf(vertex, fragment, target, limits);
    std::lock_guard lock(mutex);
    const auto found = entries.find(key);
    return found == entries.end() ? nullptr : found->second;
}

std::shared_ptr<const ShaderRecompiler::RecompileResult> BarycentricGeometryCache::Build(const ShaderRecompiler::RecompileResult& vertex, const ShaderRecompiler::RecompileResult& fragment, const ShaderRecompiler::SpirvTarget& target, const std::optional<ShaderRecompiler::GeometryStageLimits>& limits) {
    auto stage = ShaderRecompiler::TryBuildBarycentricGeometryShader(vertex, fragment, target, limits);
    if (!stage) return nullptr;
    auto built = std::make_shared<const ShaderRecompiler::RecompileResult>(std::move(*stage));
    auto key = KeyOf(vertex, fragment, target, *limits);
    std::lock_guard lock(mutex);
    if (entries.size() >= maxEntries) entries.clear();
    return entries.try_emplace(std::move(key), std::move(built)).first->second;
}

std::size_t BarycentricGeometryCache::Size() const {
    std::lock_guard lock(mutex);
    return entries.size();
}

}
