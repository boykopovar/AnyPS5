#ifndef CORE_LIBS_PRX_LIBSCEAGCDRIVER_TESTS_VULKANTESTDEVICE_HPP
#define CORE_LIBS_PRX_LIBSCEAGCDRIVER_TESTS_VULKANTESTDEVICE_HPP

#include "prx/libSceAgcDriver/Execution/include/VulkanDevice.hpp"
#include "Recompiler.hpp"
#include <spirv/unified1/spirv.hpp>
#include <algorithm>
#include <array>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <exception>
#include <memory>
#include <optional>
#include <span>
#include <vector>
#ifndef _WIN32
#include <fcntl.h>
#include <unistd.h>
#endif

constexpr int VulkanTestSkipped = 77;

inline bool TargetHasCapability(const ShaderRecompiler::SpirvTarget& target, spv::Capability capability) {
    const auto& capabilities = target.supportedCapabilities;
    return std::find(capabilities.begin(), capabilities.end(), static_cast<std::uint32_t>(capability)) != capabilities.end();
}

struct F64DenormalFlush {
    bool readsAsZero = false;
    bool flushesResults = false;
};

inline bool IsF64Denormal(std::uint64_t bits) {
    return (bits & 0x7ff0000000000000ull) == 0u && (bits & 0x000fffffffffffffull) != 0u;
}

inline bool IsF64Nan(std::uint64_t bits) {
    return (bits & 0x7ff0000000000000ull) == 0x7ff0000000000000ull && (bits & 0x000fffffffffffffull) != 0u;
}

inline F64DenormalFlush MeasureF64DenormalFlush(AgcDriver::VulkanDevice& device) {
    constexpr std::uint32_t threads = 2;
    constexpr std::uint32_t words = 4;
    alignas(256) static constexpr std::array<std::uint32_t, 10> code{
        0x34020084u, 0x34040084u, 0xe0381000u, 0x80000401u, 0xbf8c3f70u, 0xd565000au, 0x00020d04u, 0xe0781000u,
        0x80010a02u, 0xbf810000u,
    };
    alignas(256) static std::array<std::uint32_t, threads * words> input{};
    alignas(256) static std::array<std::uint32_t, threads * words> output{};
    if (!TargetHasCapability(device.Target(), spv::CapabilityFloat64)) return {};
    constexpr std::array<std::array<std::uint64_t, 2>, threads> operands{{
        {0x0000000000000001ull, 0x7e70000000000000ull},
        {0x0010000000000000ull, 0x3fe0000000000000ull},
    }};
    for (std::uint32_t lane = 0; lane < threads; ++lane) {
        input[lane * words] = static_cast<std::uint32_t>(operands[lane][0]);
        input[lane * words + 1u] = static_cast<std::uint32_t>(operands[lane][0] >> 32u);
        input[lane * words + 2u] = static_cast<std::uint32_t>(operands[lane][1]);
        input[lane * words + 3u] = static_cast<std::uint32_t>(operands[lane][1] >> 32u);
    }
    output.fill(0xdeadbeefu);
    const auto descriptor = [](const void* data, std::uint32_t bytes) {
        const auto address = reinterpret_cast<std::uintptr_t>(data);
        return std::array<std::uint32_t, 4>{static_cast<std::uint32_t>(address), static_cast<std::uint32_t>((address >> 32u) & 0xffffu), bytes, 0x31016facu};
    };
    std::vector<std::uint32_t> userData(8, 0u);
    const auto inputDescriptor = descriptor(input.data(), static_cast<std::uint32_t>(input.size() * 4u));
    const auto outputDescriptor = descriptor(output.data(), static_cast<std::uint32_t>(output.size() * 4u));
    std::copy(inputDescriptor.begin(), inputDescriptor.end(), userData.begin());
    std::copy(outputDescriptor.begin(), outputDescriptor.end(), userData.begin() + 4);
    const std::span<const std::uint32_t> program(code);
    const std::array<ShaderRecompiler::MemoryRegion, 1> memory{{{reinterpret_cast<std::uintptr_t>(program.data()), std::as_bytes(program)}}};
    const ShaderRecompiler::ShaderComputeStageInfo compute{{threads, 1, 1}, 0u, {false, false, false}, false, 1};
    ShaderRecompiler::RecompileRequest request{
        {ShaderRecompiler::ShaderStage::Compute, reinterpret_cast<std::uintptr_t>(program.data()), program, 0, {}},
        {32, 0, userData, compute, std::nullopt, std::nullopt, memory},
        device.Target(),
        {0, 0, 0, 128}
    };
    request.useCache = false;
    const auto result = ShaderRecompiler::Recompile(request);
    device.Dispatch(result, 1, 1, 1, {}, reinterpret_cast<std::uintptr_t>(program.data()));
    device.WaitIdle();
    const auto product = [&](std::uint32_t lane) { return output[lane * words] | (static_cast<std::uint64_t>(output[lane * words + 1u]) << 32u); };
    return {product(0) == 0u, product(1) == 0u};
}

inline bool F64DenormalsFlushed(AgcDriver::VulkanDevice& device) {
    if (device.Target().float64DenormPreserve) return false;
    const auto flush = MeasureF64DenormalFlush(device);
    return flush.readsAsZero || flush.flushesResults;
}

inline std::unique_ptr<AgcDriver::VulkanDevice> OpenVulkanTestDevice() {
    try {
        return std::make_unique<AgcDriver::VulkanDevice>();
    } catch (const AgcDriver::VulkanUnavailable& error) {
        if (std::getenv("ANYPS5_REQUIRE_VULKAN") != nullptr) throw;
        std::printf("skipped, no usable Vulkan device: %s\n", error.what());
        return nullptr;
    }
}

inline bool SharedMemoryReachableByGpuStores() {
#ifdef _WIN32
    return true;
#else
    const int fd = open("/dev/udmabuf", O_RDWR | O_CLOEXEC);
    if (fd < 0) return false;
    close(fd);
    return true;
#endif
}

inline bool SkipWithoutSharedMemoryStores() {
    if (SharedMemoryReachableByGpuStores()) return false;
    std::puts("skipped, host imports are unavailable: /dev/udmabuf cannot be opened");
    return true;
}

inline bool SkipOnLlvmpipe(const AgcDriver::VulkanDevice& device, const char* what) {
    if (device.DriverId() != VK_DRIVER_ID_MESA_LLVMPIPE) return false;
    std::printf("skipped, unproven on CPU Vulkan (llvmpipe): %s\n", what);
    return true;
}

inline std::uint32_t PixelPushOffset(std::uint32_t vertexPush, const ShaderRecompiler::SpirvTarget& target) {
    return AgcDriver::Graphics::StagePushOffset(vertexPush, ShaderRecompiler::ShaderStage::Fragment, target.fixedPushSlots);
}

inline ShaderRecompiler::BindingLayout PixelPushLayout(std::uint32_t vertexPush, const ShaderRecompiler::SpirvTarget& target) {
    const auto offset = PixelPushOffset(vertexPush, target);
    return {0, 0, offset, AgcDriver::Graphics::PipelinePushSlotBytes - offset % AgcDriver::Graphics::PipelinePushSlotBytes};
}

#endif
