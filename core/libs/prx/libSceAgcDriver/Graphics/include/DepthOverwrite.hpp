#pragma once

#include "prx/libSceAgcDriver/Execution/include/Pm4.hpp"
#include "prx/libSceAgcDriver/Graphics/include/Shaders.hpp"
#include "prx/libSceAgcDriver/Graphics/include/State.hpp"
#include <array>
#include <cstdint>
#include <optional>
#include <span>

namespace AgcDriver::Graphics {

using ClipTriangle = std::array<std::array<float, 4>, 3>;

std::optional<ClipTriangle> ConstantClipTriangle(std::span<const std::uint32_t> vertexSpirv, std::uint32_t firstVertex, std::uint32_t firstInstance);
bool KeepsEveryFragment(std::span<const std::uint32_t> fragmentSpirv);
bool CoversViewport(const ClipTriangle& corners, bool rectangle);
bool OverwritesDepthPlane(const State& state, const Pm4::DrawParameters& draw, std::span<const CompiledShader> shaders);

}
