#ifndef CORE_LIBS_PRX_LIBSCEAGCDRIVER_GRAPHICS_INCLUDE_BARYCENTRICGEOMETRYCACHE_HPP
#define CORE_LIBS_PRX_LIBSCEAGCDRIVER_GRAPHICS_INCLUDE_BARYCENTRICGEOMETRYCACHE_HPP

#include "Recompiler.hpp"
#include <array>
#include <cstddef>
#include <cstdint>
#include <memory>
#include <mutex>
#include <optional>
#include <unordered_map>
#include <vector>

namespace AgcDriver::Graphics {

class BarycentricGeometryCache {
public:
    explicit BarycentricGeometryCache(std::size_t maxEntries = 4096u) : maxEntries(maxEntries) {}

    std::shared_ptr<const ShaderRecompiler::RecompileResult> Find(const ShaderRecompiler::RecompileResult& vertex, const ShaderRecompiler::RecompileResult& fragment, const ShaderRecompiler::SpirvTarget& target, const ShaderRecompiler::GeometryStageLimits& limits) const;
    std::shared_ptr<const ShaderRecompiler::RecompileResult> Build(const ShaderRecompiler::RecompileResult& vertex, const ShaderRecompiler::RecompileResult& fragment, const ShaderRecompiler::SpirvTarget& target, const std::optional<ShaderRecompiler::GeometryStageLimits>& limits);
    std::size_t Size() const;

private:
    struct Key {
        ShaderRecompiler::SpirvContentHash vertex;
        std::vector<std::uint32_t> vertexExports;
        std::vector<ShaderRecompiler::FragmentParameter> parameters;
        ShaderRecompiler::BarycentricEmulation emulation;
        std::array<std::uint32_t, 9> device{};
        bool operator==(const Key&) const = default;
    };

    struct KeyHash {
        std::size_t operator()(const Key& key) const;
    };

    static Key KeyOf(const ShaderRecompiler::RecompileResult& vertex, const ShaderRecompiler::RecompileResult& fragment, const ShaderRecompiler::SpirvTarget& target, const ShaderRecompiler::GeometryStageLimits& limits);

    const std::size_t maxEntries;
    mutable std::mutex mutex;
    std::unordered_map<Key, std::shared_ptr<const ShaderRecompiler::RecompileResult>, KeyHash> entries;
};

}

#endif
