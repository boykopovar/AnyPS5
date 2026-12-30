#include "prx/libSceAgcDriver/Graphics/include/BarycentricGeometryCache.hpp"
#include <array>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <optional>
#include <spirv/unified1/spirv.hpp>
#include <stdexcept>
#include <vector>
#include <vulkan/vulkan_core.h>

using namespace ShaderRecompiler;
using AgcDriver::Graphics::BarycentricGeometryCache;

namespace {

void Check(bool condition, const char* message) {
    if (condition) return;
    std::fprintf(stderr, "FAIL: %s\n", message);
    std::exit(1);
}

RecompileResult Vertex(std::uint32_t bound) {
    RecompileResult vertex;
    vertex.spirv = std::vector<std::uint32_t>{spv::MagicNumber, 0x00010300u, 0u, bound, 0u};
    vertex.parameterExports = {0u, 1u};
    return vertex;
}

RecompileResult Fragment(std::uint32_t source) {
    RecompileResult fragment;
    fragment.barycentricEmulation = {.active = true, .smooth = true};
    fragment.fragmentParameters = {{.location = 0u, .sourceLocation = source, .flat = false, .perVertex = false}};
    return fragment;
}

}

int main() {
    const std::array<std::uint32_t, 2> capabilities{spv::CapabilityShader, spv::CapabilityGeometry};
    SpirvTarget target{};
    target.vulkanVersion = VK_API_VERSION_1_1;
    target.spirvVersion = 0x00010300u;
    target.supportedCapabilities = capabilities;
    const GeometryStageLimits limits{64u, 128u, 256u, 1024u, 128u};
    const auto vertex = Vertex(8u);
    const auto fragment = Fragment(0u);
    BarycentricGeometryCache cache;

    Check(cache.Find(vertex, fragment, target, limits) == nullptr, "an empty cache returned a stage");
    const auto built = cache.Build(vertex, fragment, target, limits);
    Check(built != nullptr && built->spirv == BuildBarycentricGeometryShader(vertex, fragment, target, limits).spirv, "the cached stage differs from the generated one");
    Check(cache.Find(vertex, fragment, target, limits) == built, "a repeated draw did not find its stage");
    Check(cache.Find(Vertex(8u), Fragment(0u), target, limits) == built, "equal programs in other objects did not find the stage");
    Check(cache.Build(vertex, fragment, target, limits) == built && cache.Size() == 1u, "building a stage twice replaced it");

    Check(cache.Find(Vertex(9u), fragment, target, limits) == nullptr, "another vertex module found the stage");
    Check(cache.Find(vertex, Fragment(1u), target, limits) == nullptr, "another parameter source found the stage");
    auto linear = fragment;
    linear.barycentricEmulation.linear = true;
    Check(cache.Find(vertex, linear, target, limits) == nullptr, "another barycentric interface found the stage");
    auto fewer = vertex;
    fewer.parameterExports = {1u};
    Check(cache.Find(fewer, fragment, target, limits) == nullptr, "a vertex program that lacks the parameter found the stage");
    auto smaller = limits;
    smaller.maxGeometryOutputComponents = 4u;
    Check(cache.Find(vertex, fragment, target, smaller) == nullptr, "smaller device limits found the stage");
    auto newer = target;
    newer.spirvVersion = 0x00010500u;
    Check(cache.Find(vertex, fragment, newer, limits) == nullptr, "another SPIR-V version found the stage");
    auto without = target;
    without.supportedCapabilities = std::span(capabilities).first(1u);
    Check(cache.Find(vertex, fragment, without, limits) == nullptr, "a target without geometry shaders found the stage");

    Check(cache.Build(vertex, fragment, target, smaller) == nullptr && cache.Size() == 1u, "a stage beyond the device limits was built or stored");
    bool threw = false;
    try { static_cast<void>(cache.Build(vertex, fragment, target, std::nullopt)); } catch (const std::runtime_error&) { threw = true; }
    Check(threw && cache.Size() == 1u, "a stage without geometry shader limits was accepted or stored");

    BarycentricGeometryCache small(2u);
    const auto held = small.Build(vertex, fragment, target, limits);
    static_cast<void>(small.Build(Vertex(9u), fragment, target, limits));
    Check(small.Size() == 2u, "the small cache did not fill");
    const auto last = small.Build(Vertex(10u), fragment, target, limits);
    Check(small.Size() == 1u && small.Find(Vertex(10u), fragment, target, limits) == last && small.Find(vertex, fragment, target, limits) == nullptr, "a full cache was not emptied before the next stage");
    Check(held->spirv == built->spirv, "a held stage changed when the cache was emptied");
    std::puts("barycentric geometry cache tests passed");
    return 0;
}
