#include "prx/libSceAgcDriver/Execution/include/GuestMemory.hpp"
#include "prx/libSceAgcDriver/Execution/include/Pm4.hpp"
#include "prx/libSceAgcDriver/Execution/include/VulkanDevice.hpp"
#include "prx/libSceAgcDriver/Graphics/include/Recorder.hpp"
#include "prx/libSceAgcDriver/Graphics/include/ShaderResources.hpp"
#include "prx/libc/include/GuestAllocations.hpp"
#include "VulkanTestDevice.hpp"
#include <array>
#include <chrono>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <exception>
#include <functional>
#include <iostream>
#include <limits>
#include <mutex>
#include <span>
#include <string>
#include <thread>
#include <vector>

namespace {

using AgcDriver::Graphics::Recorder;
using AgcDriver::Graphics::Require;

constexpr std::size_t BlockBytes = 0x10000;
constexpr std::size_t PayloadWords = 16;
constexpr std::size_t LabelOffset = 0x200;
constexpr std::uint32_t Rounds = 8;
constexpr std::uint64_t QwordHighDword = std::uint64_t{0xa5c30000u} << 32u;

std::uint64_t AddressOf(const void* data) {
    return static_cast<std::uint64_t>(reinterpret_cast<std::uintptr_t>(data));
}

void Publish(std::uint8_t* block, std::uint64_t polled, std::size_t width, std::uint64_t value, std::uint32_t round, const std::string& what, const std::function<void()>& store) {
    auto* const payload = reinterpret_cast<std::uint32_t*>(block);
    std::exception_ptr failure;
    std::thread writer([&] {
        try {
            for (std::size_t word = 0; word < PayloadWords; ++word) payload[word] = static_cast<std::uint32_t>(word + round);
            std::lock_guard lock(AgcDriver::GuestMemory::GpuMutex());
            store();
        } catch (...) {
            failure = std::current_exception();
        }
    });
    const auto deadline = std::chrono::steady_clock::now() + std::chrono::seconds(10);
    while (AgcDriver::Pm4::LoadLabel(polled, width) != value && std::chrono::steady_clock::now() < deadline) std::this_thread::yield();
    const bool landed = AgcDriver::Pm4::LoadLabel(polled, width) == value;
    std::array<std::uint32_t, PayloadWords> seen{};
    if (landed) {
        for (std::size_t word = 0; word < PayloadWords; ++word) seen[word] = payload[word];
    }
    writer.join();
    if (failure) std::rethrow_exception(failure);
    Require(landed, "the " + what + " never landed");
    for (std::size_t word = 0; word < PayloadWords; ++word) Require(seen[word] == word + round, "the " + what + " was seen before the data written ahead of it");
}

void PublishByCopy(AgcDriver::VulkanDevice& device, std::uint8_t* block, std::size_t width) {
    auto* const source = block + 0x100;
    auto* const label = block + LabelOffset;
    for (std::uint32_t round = 1; round <= Rounds; ++round) {
        const std::uint64_t value = width == sizeof(std::uint64_t) ? QwordHighDword | round : round;
        std::memcpy(source, &value, sizeof(value));
        std::memset(label, 0, sizeof(std::uint64_t));
        Publish(block, AddressOf(label), width, value, round, std::to_string(width) + "-byte label copied on the CPU", [&] {
            const auto outcome = device.CopyBuffer(AddressOf(label), AddressOf(source), width, std::numeric_limits<std::size_t>::max(), 0, 0, 0, 0, [](std::span<const std::byte>, std::uint64_t) {});
            Require(outcome.path == 0, "the label copy took path " + std::to_string(outcome.path) + " instead of the CPU copy");
        });
    }
}

void PublishByCompletion(AgcDriver::VulkanDevice& device, std::uint8_t* block) {
    const std::array<std::uint32_t, 4> zero{};
    {
        std::lock_guard lock(AgcDriver::GuestMemory::GpuMutex());
        Require(device.FillBuffer(AddressOf(block), BlockBytes, zero), "the device must import the label test block");
        device.WaitIdle();
    }
    const auto label = AddressOf(block + LabelOffset);
    for (std::uint32_t round = 1; round <= Rounds; ++round) {
        std::memset(block + LabelOffset, 0, 3 * sizeof(std::uint32_t));
        Publish(block, label + 2 * sizeof(std::uint32_t), sizeof(std::uint32_t), round, round, "last dword of a three-dword completion label", [&] {
            Require(device.FillBuffer(AddressOf(block) + BlockBytes - 16, 16, zero), "the preceding GPU work was not recorded");
            auto* const recorder = Recorder::Active();
            Require(recorder != nullptr, "the Vulkan recorder is not active");
            const std::array<std::uint32_t, 3> words{round, round, round};
            recorder->AfterCompletions(label, std::as_bytes(std::span(words)), sizeof(std::uint32_t), 10 + round, 0, false);
            Require(recorder->CompletionLabelIn(label, sizeof(words)), "the completion label is not pending");
            device.WaitIdle();
        });
    }
}

}

int main() {
    try {
        const auto device = OpenVulkanTestDevice();
        if (!device) return VulkanTestSkipped;
        std::vector<std::uint8_t> storage(2 * BlockBytes);
        auto* const block = reinterpret_cast<std::uint8_t*>((reinterpret_cast<std::uintptr_t>(storage.data()) + BlockBytes - 1) & ~std::uintptr_t{BlockBytes - 1});
        {
            GuestAllocations::Mutation mutation;
            mutation.Add(block, BlockBytes, true, true, true);
        }
        PublishByCopy(*device, block, sizeof(std::uint32_t));
        PublishByCopy(*device, block, sizeof(std::uint64_t));
        PublishByCompletion(*device, block);
        {
            std::lock_guard lock(AgcDriver::GuestMemory::GpuMutex());
            AgcDriver::Graphics::FlushCachedTextures(device->Device());
        }
        device->WaitIdle();
        {
            GuestAllocations::Mutation mutation;
            mutation.Remove(block);
        }
        std::puts("CPU label publish tests passed");
        return 0;
    } catch (const std::exception& error) {
        std::cerr << error.what() << '\n';
        return 1;
    }
}
