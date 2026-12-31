#include "prx/libSceAgcDriver/Execution/include/Driver.hpp"
#include "prx/libSceAgcDriver/Execution/include/GuestMemory.hpp"
#include "prx/libSceAgcDriver/Submit/include/Acb.hpp"
#include "prx/libc/include/GuestHeap.hpp"
#include "VulkanTestDevice.hpp"
#include <algorithm>
#include <array>
#include <cstddef>
#include <cstdint>
#include <iostream>
#include <span>
#include <stdexcept>
#include <string>
#include <vector>

namespace {

using AgcDriver::Graphics::Require;

constexpr std::uint32_t ComputeQueue = 0x20;
constexpr std::uint32_t Width = 256;
constexpr std::uint32_t Height = 64;
constexpr std::uint32_t Threads = 64;
constexpr std::size_t Texels = Width * Height;
constexpr std::size_t ImageBytes = Texels * sizeof(std::uint32_t);
constexpr std::uint32_t Before = 0x37373737u;
constexpr std::uint32_t Pattern = 0x3f000000u;

alignas(256) constexpr std::array<std::uint32_t, 7> ImageStoreCode{
    0x34020084u, 0xe0381000u, 0x80001401u, 0xbf8c3f70u, 0xf0201110u, 0x00011714u, 0xbf810000u,
};
alignas(256) constexpr std::array<std::uint32_t, 6> BufferStoreCode{
    0x8f048604u, 0x4a040004u, 0x34020482u, 0xe0701000u, 0x80000201u, 0xbf810000u,
};
alignas(256) std::array<std::uint32_t, Threads * 4> Input{};

std::uint64_t Address(const void* pointer) {
    return static_cast<std::uint64_t>(reinterpret_cast<std::uintptr_t>(pointer));
}

void SetRegister(std::vector<std::uint32_t>& words, std::uint32_t offset, std::uint32_t value) {
    words.insert(words.end(), {0xc0017600u, offset, value});
}

void Dispatch(std::vector<std::uint32_t>& words, const void* program, std::span<const std::uint32_t> userData, std::uint32_t groups) {
    constexpr std::uint32_t groupIdX = 1u << 7u;
    const auto code = Address(program);
    SetRegister(words, 0x20c, static_cast<std::uint32_t>(code >> 8u));
    SetRegister(words, 0x20d, static_cast<std::uint32_t>(code >> 40u) & 0xffu);
    SetRegister(words, 0x207, Threads);
    SetRegister(words, 0x208, 1u);
    SetRegister(words, 0x209, 1u);
    SetRegister(words, 0x212, 0u);
    SetRegister(words, 0x213, static_cast<std::uint32_t>(userData.size()) << 1u | groupIdX);
    for (std::uint32_t i = 0; i < userData.size(); ++i) SetRegister(words, 0x240 + i, userData[i]);
    words.insert(words.end(), {0xc0031500u, groups, 1u, 1u, 0x8041u});
}

std::array<std::uint32_t, 4> Buffer(std::uint64_t address, std::size_t bytes) {
    return {static_cast<std::uint32_t>(address), static_cast<std::uint32_t>(address >> 32u) & 0xffffu, static_cast<std::uint32_t>(bytes), 0x31016facu};
}

void StoreImage(std::vector<std::uint32_t>& words, std::uint64_t image) {
    constexpr std::uint32_t format32Float = 22;
    constexpr std::uint32_t linear2D = 0xfacu | 9u << 28u;
    const auto input = Buffer(Address(Input.data()), sizeof(Input));
    std::vector<std::uint32_t> userData(input.begin(), input.end());
    userData.insert(userData.end(), {
        static_cast<std::uint32_t>(image >> 8u),
        (static_cast<std::uint32_t>(image >> 40u) & 0xffu) | format32Float << 20u | ((Width - 1u) & 3u) << 30u,
        (Width - 1u) >> 2u | (Height - 1u) << 14u,
        linear2D, 0u, 0u, 0u, 0u,
    });
    Dispatch(words, ImageStoreCode.data(), userData, 1);
}

void Fill(std::vector<std::uint32_t>& words, std::uint64_t address) {
    words.insert(words.end(), {0xc0055000u, 0x40000000u, Pattern, 0u, static_cast<std::uint32_t>(address), static_cast<std::uint32_t>(address >> 32u), static_cast<std::uint32_t>(ImageBytes)});
}

void Label(std::vector<std::uint32_t>& words, std::uint64_t address) {
    words.insert(words.end(), {0xc0064900u, 0x528u, 1u << 29u, static_cast<std::uint32_t>(address), static_cast<std::uint32_t>(address >> 32u), 1u, 0u, 0u});
}

void Check(const char* name, std::size_t firstDword, std::uint32_t groups) {
    auto* memory = static_cast<std::uint32_t*>(GuestHeap::GuestHeapAlignForGpu_nid_postfix(ImageBytes, ImageBytes));
    std::fill_n(memory, Texels, Before);
    for (std::uint32_t thread = 0; thread < Threads; ++thread) {
        const std::array<std::uint32_t, 4> texel{thread, 0u, 0u, 0x40000000u + thread};
        std::ranges::copy(texel, Input.begin() + thread * 4u);
    }
    std::vector<std::uint32_t> words;
    StoreImage(words, Address(memory));
    Dispatch(words, BufferStoreCode.data(), Buffer(Address(memory + firstDword), std::size_t{groups} * Threads * sizeof(std::uint32_t)), groups);
    Fill(words, Address(memory));
    auto* label = static_cast<std::uint32_t*>(GuestHeap::GuestHeapAlignForGpu_nid_postfix(256, 256));
    *label = 0;
    Label(words, Address(label));
    Packet packet{words.data(), static_cast<std::uint32_t>(words.size()), 0, {}};
    Require(sceAgcDriverSubmitAcb(ComputeQueue, &packet) == 0, "the compute submission failed");
    AgcDriverWaitIdle_nid_postfix();
    std::vector<std::uint32_t> stored(Texels);
    AgcDriver::GuestMemory::Read(Address(memory), std::as_writable_bytes(std::span(stored)));
    const auto filled = std::ranges::count(stored, Pattern);
    const auto reached = *label;
    GuestHeap::GuestHeapFree_nid_postfix(label);
    GuestHeap::GuestHeapFree_nid_postfix(memory);
    Require(reached == 1u, std::string(name) + ": the label behind the fill was not written");
    Require(filled == static_cast<std::ptrdiff_t>(Texels), std::string(name) + ": " + std::to_string(filled) + " of " + std::to_string(Texels) + " dwords hold the DMA fill");
    std::cout << name << ": passed\n";
}

}

int main() {
    int result = 0;
    try {
        {
            const auto device = OpenVulkanTestDevice();
            if (!device) return VulkanTestSkipped;
        }
        Check("a DMA fill over an image behind a buffer store over all of it", 0, 256);
        Check("a DMA fill over an image behind a buffer store over a part of it", 4096, 16);
    } catch (const std::exception& error) {
        std::cerr << error.what() << '\n';
        result = 1;
    }
    AgcDriverShutdown_nid_postfix();
    return result;
}
