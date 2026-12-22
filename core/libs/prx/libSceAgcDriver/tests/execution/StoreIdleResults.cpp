#include "prx/libSceAgcDriver/Execution/include/Driver.hpp"
#include "prx/libSceAgcDriver/Execution/include/Driver/Draw/DrawPipeline.hpp"
#include "prx/libSceAgcDriver/Execution/include/Driver/Synchronization/SynchronizationStatistics.hpp"
#include "prx/libSceAgcDriver/Execution/include/GuestMemory.hpp"
#include "prx/libSceAgcDriver/Execution/include/VulkanDevice.hpp"
#include "prx/libSceAgcDriver/Graphics/include/GuestTextureResource.hpp"
#include "prx/libSceAgcDriver/Graphics/include/TextureTiling.hpp"
#include "prx/libc/include/GuestAllocations.hpp"
#include "Recompiler.hpp"
#include "VulkanTestDevice.hpp"
#include <algorithm>
#include <array>
#include <chrono>
#include <cstdint>
#include <cstdio>
#include <iostream>
#include <mutex>
#include <span>
#include <string_view>
#include <thread>
#include <utility>
#include <vector>

namespace {

using AgcDriver::Graphics::Require;
constexpr std::uint32_t Threads = 8;
constexpr std::uint32_t Side = 256;
constexpr std::uint32_t Format32UInt = 20;
constexpr std::uint32_t TileR64KBX = 0x1b;
constexpr std::uint32_t Type2D = 9;
constexpr std::size_t BlockBytes = 0x60000;
constexpr std::uint32_t Untouched = 0xdeadbeefu;

alignas(256) constexpr std::array<std::uint32_t, 7> StoreCode{
    0x7e040300, 0x7e060280, 0x7e0202ff, 0x12345678u, 0xf0200108, 0x00020102, 0xbf810000,
};

std::uint64_t AddressOf(const void* data) {
    return static_cast<std::uint64_t>(reinterpret_cast<std::uintptr_t>(data));
}

std::array<std::uint32_t, 8> TextureDescriptor(const std::uint32_t* texels) {
    const auto address = AddressOf(texels);
    return {
        static_cast<std::uint32_t>(address >> 8u),
        static_cast<std::uint32_t>((address >> 40u) & 0xffu) | (Format32UInt << 20u) | (((Side - 1u) & 3u) << 30u),
        ((Side - 1u) >> 2u) | ((Side - 1u) << 14u),
        0xfacu | (TileR64KBX << 20u) | (Type2D << 28u),
        0u,
        0u,
        0u,
        0u,
    };
}

std::vector<std::uint32_t> Commands(const std::uint32_t* texels) {
    std::vector<std::uint32_t> userData(16, 0u);
    const auto texture = TextureDescriptor(texels);
    std::copy(texture.begin(), texture.end(), userData.begin() + 8);
    std::vector<std::uint32_t> words;
    const auto registers = [&](const std::uint32_t first, const std::span<const std::uint32_t> values) {
        words.push_back(0xc0007600u | (static_cast<std::uint32_t>(values.size()) << 16u));
        words.push_back(first);
        words.insert(words.end(), values.begin(), values.end());
    };
    const std::array<std::uint32_t, 3> shape{Threads, 1, 1};
    registers(0x207, shape);
    const auto address = reinterpret_cast<std::uintptr_t>(StoreCode.data());
    const std::array<std::uint32_t, 2> program{static_cast<std::uint32_t>(address >> 8u), static_cast<std::uint32_t>(address >> 40u)};
    registers(0x20c, program);
    const std::array<std::uint32_t, 1> resource{static_cast<std::uint32_t>(userData.size()) << 1u};
    registers(0x213, resource);
    registers(0x240, userData);
    words.insert(words.end(), {0xc0031500u, 1, 1, 1, 0x41u});
    return words;
}

void Store(const std::uint32_t* texels) {
    auto words = Commands(texels);
    Packet packet{words.data(), static_cast<std::uint32_t>(words.size()), 0, {}};
    AgcDriver::Submit(&packet, 0);
}

void StoreOnDevice(AgcDriver::VulkanDevice& device, const std::uint32_t* texels) {
    std::vector<std::uint32_t> userData(16, 0u);
    const auto texture = TextureDescriptor(texels);
    std::copy(texture.begin(), texture.end(), userData.begin() + 8);
    const std::span<const std::uint32_t> code(StoreCode);
    const std::array<ShaderRecompiler::MemoryRegion, 1> memory{{{reinterpret_cast<std::uintptr_t>(code.data()), std::as_bytes(code)}}};
    const ShaderRecompiler::ShaderComputeStageInfo compute{{Threads, 1, 1}, 0, {false, false, false}, false, 1};
    ShaderRecompiler::RecompileRequest request{
        {ShaderRecompiler::ShaderStage::Compute, reinterpret_cast<std::uintptr_t>(code.data()), code, 0, {}},
        {32, 0, userData, compute, std::nullopt, std::nullopt, memory},
        device.Target(),
        {0, 0, 0, 128}
    };
    request.useCache = false;
    const auto result = ShaderRecompiler::Recompile(request);
    device.Dispatch(result, 1, 1, 1, {}, reinterpret_cast<std::uintptr_t>(code.data()));
    device.WaitIdle();
}

}

int main(int argc, char** argv) {
    try {
        const bool wake = argc == 2 && std::string_view(argv[1]) == "--idle-epoch-wake";
        const bool disabled = argc == 2 && std::string_view(argv[1]) == "--disabled-idle-store";
        const bool wakeDuringStore = argc == 2 && std::string_view(argv[1]) == "--wake-during-idle-store";
        std::unique_ptr<AgcDriver::VulkanDevice> otherDevice;
        {
            auto device = OpenVulkanTestDevice();
            if (!device) return VulkanTestSkipped;
            if (wakeDuringStore) otherDevice = std::move(device);
        }
        std::vector<std::uint32_t> storage((BlockBytes + 0x10000u) / 4u);
        std::vector<std::uint32_t> nextStorage(wake || disabled || wakeDuringStore ? (BlockBytes + 0x10000u) / 4u : 0u);
        auto* nextTexels = wake || disabled || wakeDuringStore ? reinterpret_cast<std::uint32_t*>((reinterpret_cast<std::uintptr_t>(nextStorage.data()) + 0xffffu) & ~std::uintptr_t{0xffffu}) : nullptr;
        struct ShutdownGuard {
            ~ShutdownGuard() { try { AgcDriverShutdown_nid_postfix(); } catch (...) {} }
        } shutdown;
        auto* texels = reinterpret_cast<std::uint32_t*>((reinterpret_cast<std::uintptr_t>(storage.data()) + 0xffffu) & ~std::uintptr_t{0xffffu});
        std::fill(texels, texels + BlockBytes / 4u, Untouched);
        {
            GuestAllocations::Mutation mutation;
            mutation.Add(texels, BlockBytes, true, true, true);
            if (nextTexels != nullptr) {
                std::fill(nextTexels, nextTexels + BlockBytes / 4u, Untouched);
                mutation.Add(nextTexels, BlockBytes, true, true, true);
            }
        }
        const auto bytes = AgcDriver::Graphics::DescribeSurface(AgcDriver::Graphics::DecodeTextureResource(TextureDescriptor(texels))).guestBytes;
        const volatile std::uint32_t* cpu = texels;
        const auto stored = [&] {
            for (std::size_t index = 0; index < bytes / 4u; ++index) {
                if (cpu[index] == 0x12345678u) return true;
            }
            return false;
        };

        if (wakeDuringStore) {
            const auto within = [](const auto& done, std::chrono::milliseconds limit) {
                const auto deadline = std::chrono::steady_clock::now() + limit;
                while (!done() && std::chrono::steady_clock::now() < deadline) std::this_thread::sleep_for(std::chrono::milliseconds(1));
                return done();
            };
            const auto dormant = [] { return AgcDriver::DriverDetail::queue0Dormant.load(std::memory_order_relaxed); };
            auto& gpuMutex = AgcDriver::GuestMemory::GpuMutex();
            struct OtherCleanup {
                AgcDriver::VulkanDevice& device;
                ~OtherCleanup() {
                    try {
                        {
                            std::lock_guard gpuLock(AgcDriver::GuestMemory::GpuMutex());
                            AgcDriver::Graphics::StorageTexture::FlushAllPending("wake during idle store cleanup");
                        }
                        device.WaitIdle();
                    } catch (...) {}
                }
            } otherCleanup{*otherDevice};
            StoreOnDevice(*otherDevice, nextTexels);
            Require(AgcDriver::Graphics::StorageTexture::AnyPending(), "wake during idle store fixture did not leave pending storage results on the secondary device");
            const std::array<std::pair<std::uint64_t, std::uint64_t>, 1> primaryRange{{{AddressOf(texels), AddressOf(texels) + bytes}}};
            auto& pipeline = AgcDriver::DriverDetail::DrawPipeline::Queue0();
            const auto primaryPending = [&] { return AgcDriver::Graphics::StorageTexture::AnyPendingOverlaps(primaryRange); };
            bool blockedInStore = false;
            for (int round = 0; round < 20 && !blockedInStore; ++round) {
                if (!primaryPending()) {
                    std::fill(texels, texels + BlockBytes / 4u, Untouched);
                    Store(texels);
                }
                if (!within([&] { return primaryPending() && dormant() && pipeline.Outstanding() == 0; }, std::chrono::seconds(2))) continue;
                gpuMutex.lock();
                blockedInStore = primaryPending() && within([&] { return gpuMutex.Waiters() == 1; }, std::chrono::seconds(2));
                if (!blockedInStore) gpuMutex.unlock();
            }
            Require(blockedInStore, "queue 0 never entered StoreIdleResults over pending storage results after the quiet period");
            pipeline.Enqueue(AgcDriver::DriverDetail::DrawPipeline::CommitKind::Draw, [] {}, {}, 0, {}, {}, true);
            const bool pipelineDrained = within([&] { return pipeline.Outstanding() == 0; }, std::chrono::seconds(2));
            gpuMutex.unlock();
            Require(pipelineDrained, "DrawPipeline::Queue0 did not drain while queue 0 was in StoreIdleResults");
            Require(within(stored, std::chrono::seconds(10)), "StoreIdleResults did not bring the first texture to guest memory");
            Require(within(dormant, std::chrono::seconds(2)), "queue 0 did not return to idle wait after StoreIdleResults");
            gpuMutex.lock();
            const bool reentered = within([&] { return gpuMutex.Waiters() == 1; }, std::chrono::milliseconds(500));
            gpuMutex.unlock();
            Require(reentered, "queue 0 did not re-check idle results when DrawPipeline::Queue0 emptied during StoreIdleResults");
        } else {
            Store(texels);
            if (wake) {
                const auto pendingDeadline = std::chrono::steady_clock::now() + std::chrono::seconds(10);
                while (!AgcDriver::Graphics::StorageTexture::AnyPending() && std::chrono::steady_clock::now() < pendingDeadline) std::this_thread::sleep_for(std::chrono::milliseconds(1));
                Require(AgcDriver::Graphics::StorageTexture::AnyPending(), "idle wake fixture did not observe pending storage results");
                std::this_thread::sleep_for(std::chrono::milliseconds(5));
                {
                    std::lock_guard gpuLock(AgcDriver::GuestMemory::GpuMutex());
                    AgcDriver::Graphics::StorageTexture::FlushAllPending("idle wake fixture");
                }
                std::array<std::uint32_t, 2> nop{0xc0001000u, 0u};
                Packet packet{nop.data(), static_cast<std::uint32_t>(nop.size()), 0, {}};
                AgcDriver::Submit(&packet, 0x30u);
                std::this_thread::sleep_for(std::chrono::milliseconds(10));
                cpu = nextTexels;
                Store(nextTexels);
            }
            if (disabled) {
                const auto pendingDeadline = std::chrono::steady_clock::now() + std::chrono::seconds(10);
                while (!AgcDriver::Graphics::StorageTexture::AnyPending() && std::chrono::steady_clock::now() < pendingDeadline) std::this_thread::sleep_for(std::chrono::milliseconds(1));
                Require(AgcDriver::Graphics::StorageTexture::AnyPending(), "disabled idle store fixture did not observe pending storage results");
                const auto dormant = [] { return AgcDriver::DriverDetail::queue0Dormant.load(std::memory_order_relaxed); };
                const auto dormantDeadline = std::chrono::steady_clock::now() + std::chrono::seconds(2);
                while (!dormant() && std::chrono::steady_clock::now() < dormantDeadline) std::this_thread::sleep_for(std::chrono::milliseconds(1));
                Require(dormant(), "with APS5_NO_IDLE_STORE queue 0 kept polling over pending storage results with every queue idle instead of waiting");
                std::this_thread::sleep_for(std::chrono::milliseconds(200));
                Require(AgcDriver::Graphics::StorageTexture::AnyPending() && !stored(), "with APS5_NO_IDLE_STORE the idle store still brought the result to guest memory");
                const std::array<std::pair<std::uint64_t, std::uint64_t>, 1> nextRange{{{AddressOf(nextTexels), AddressOf(nextTexels) + bytes}}};
                Require(!AgcDriver::Graphics::StorageTexture::AnyPendingOverlaps(nextRange), "disabled idle store fixture found a result pending over the second texture before its dispatch");
                Store(nextTexels);
                const auto wakeDeadline = std::chrono::steady_clock::now() + std::chrono::seconds(10);
                while (!AgcDriver::Graphics::StorageTexture::AnyPendingOverlaps(nextRange) && std::chrono::steady_clock::now() < wakeDeadline) std::this_thread::sleep_for(std::chrono::milliseconds(1));
                Require(AgcDriver::Graphics::StorageTexture::AnyPendingOverlaps(nextRange), "queue 0 did not run a submission made after it waited with APS5_NO_IDLE_STORE");
                const auto parkedAgainDeadline = std::chrono::steady_clock::now() + std::chrono::seconds(2);
                while (!dormant() && std::chrono::steady_clock::now() < parkedAgainDeadline) std::this_thread::sleep_for(std::chrono::milliseconds(1));
                Require(dormant(), "with APS5_NO_IDLE_STORE queue 0 kept polling after running the second dispatch instead of waiting again");
            } else {
                const auto deadline = std::chrono::steady_clock::now() + std::chrono::seconds(10);
                while (!stored() && std::chrono::steady_clock::now() < deadline) std::this_thread::sleep_for(std::chrono::milliseconds(1));
                Require(stored(), "the queue-idle store did not bring the result to guest memory without a direct flush or further submission");
            }
        }

        AgcDriverShutdown_nid_postfix();
        otherDevice.reset();
        {
            GuestAllocations::Mutation mutation;
            mutation.Remove(texels);
            if (nextTexels != nullptr) mutation.Remove(nextTexels);
        }
        std::puts("store idle results tests passed");
        return 0;
    } catch (const std::exception& error) {
        std::cerr << error.what() << '\n';
        return 1;
    }
}
