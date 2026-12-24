#ifndef CORE_LIBS_PRX_LIBSCEAGCDRIVER_TESTS_GRAPHICSTESTS_HPP
#define CORE_LIBS_PRX_LIBSCEAGCDRIVER_TESTS_GRAPHICSTESTS_HPP

#include "prx/libSceAgcDriver/Graphics/include/Context.hpp"
#include <array>
#include <cstddef>
#include <cstdint>
#include <functional>
#include <string_view>
#include <vector>

struct DetilerCapture {
    std::uint32_t groupsX;
    std::uint32_t groupsY;
    std::uint32_t groupsZ;
    std::vector<std::byte> pushConstants;
    VkBuffer sourceBuffer;
    VkDeviceSize sourceOffset;
    VkDeviceSize sourceRange;
    VkBuffer destinationBuffer;
    VkDeviceSize destinationOffset;
    VkDeviceSize destinationRange;
};

struct TextureDetilerTestAccess {
    std::function<VkBuffer(std::uint64_t)> makeBuffer;
    std::function<std::vector<std::byte>&(VkBuffer)> bytes;
    std::function<DetilerCapture()> lastDispatch;
    std::function<std::uint32_t()> pipelineCount;
    std::function<std::array<std::uint32_t, 3>()> lastSpecialization;
    std::function<std::size_t()> descriptorPoolCount;
    std::function<std::uint32_t()> descriptorPoolResets;
};

void RunTextureFormatTests();
void RunSampledFormatMessageTests();
void RunTextureTilingTests();
void RunTextureTilingMessageTests();
void RunGuestTextureResourceTests();
void RunGuestTextureResourceMessageTests();
void RunDepthSurfaceReuseTests(std::string_view mode = {});
void RunTextureMipChainTests();
void RunGuestSamplerResourceTests();
#ifdef APS5_AGC_ALLOCATION_COUNT
void RunSamplerBorderColorMessageTests();
#endif
void RunLastRecordIndicesTests();
void RunTextureDetilerTests(const AgcDriver::Graphics::Context& context, const TextureDetilerTestAccess& access);
bool CountsTestAllocations();
void BeginTestAllocationCount();
std::size_t EndTestAllocationCount();

#endif
