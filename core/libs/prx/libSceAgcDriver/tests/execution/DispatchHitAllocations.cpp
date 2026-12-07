#include "prx/libSceAgcDriver/Execution/include/Driver.hpp"
#include "prx/libSceAgcDriver/Execution/include/Driver/Driver.hpp"
#include "prx/libSceAgcDriver/Execution/include/GuestMemory.hpp"
#include "prx/libSceAgcDriver/Execution/include/Driver/Shaders/ShaderRegistry.hpp"
#include "prx/libSceAgcDriver/Graphics/include/GuestBufferMemory.hpp"
#include "prx/libSceAgcDriver/Submit/include/Acb.hpp"
#include "prx/libc/include/GuestAllocations.hpp"
#include "prx/libc/include/Shutdown.hpp"
#include "VulkanTestDevice.hpp"
#ifdef _WIN32
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#endif
#include <algorithm>
#include <array>
#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <iostream>
#include <new>
#include <stdexcept>
#include <string>
#include <vector>

namespace {

thread_local bool counting = false;
thread_local std::size_t allocations = 0;

}

void* operator new(std::size_t size) {
    if (counting) ++allocations;
    if (void* memory = std::malloc(size != 0 ? size : 1)) return memory;
    throw std::bad_alloc();
}

void* operator new[](std::size_t size) {
    if (counting) ++allocations;
    if (void* memory = std::malloc(size != 0 ? size : 1)) return memory;
    throw std::bad_alloc();
}

void operator delete(void* memory) noexcept { std::free(memory); }
void operator delete[](void* memory) noexcept { std::free(memory); }
void operator delete(void* memory, std::size_t) noexcept { std::free(memory); }
void operator delete[](void* memory, std::size_t) noexcept { std::free(memory); }

namespace AgcDriver::DriverDetail {
struct DriverTestAccess {
    static void Resolve(QueueState& queue, std::span<const std::uint32_t> packet, const Submission& submission) {
        Driver::resolvingAhead() = true;
        try { Driver::Get().dispatch(queue, packet, submission); } catch (...) { Driver::resolvingAhead() = false; throw; }
        Driver::resolvingAhead() = false;
        Driver::Get().clearResolvedAhead();
    }
    static std::shared_ptr<const ShaderRegistry> Shaders() { return Driver::Get().RegisteredShaders(); }
};
}

namespace {

using namespace AgcDriver;
using namespace AgcDriver::DriverDetail;

constexpr std::uint32_t Lanes = 32;
constexpr std::uint32_t BufferBytes = Lanes * 4u;
constexpr std::uint32_t ComputeQueue = 0x20;
constexpr std::size_t BlockBytes = 65536;
constexpr std::uint32_t FewUserWords = 8;
constexpr std::uint32_t ManyUserWords = 31;

std::uint32_t* Constants = nullptr;
std::uint32_t* Input = nullptr;
std::uint32_t* Output = nullptr;

alignas(256) constexpr std::array<std::uint32_t, 13> AddressCode{0xf4000200u, 0xfa000000u, 0x34020082u, 0xdc308000u, 0x03020001u, 0xbf8cc07fu, 0x7e040208u, 0x4a040481u, 0xbf8c3f70u, 0x4a040503u, 0xe0701000u, 0x80010201u, 0xbf810000u};

std::uint32_t* NewBlock() {
#ifdef _WIN32
    auto* block = static_cast<std::uint32_t*>(VirtualAlloc(nullptr, BlockBytes, MEM_RESERVE | MEM_COMMIT, PAGE_READWRITE));
#else
    auto* block = static_cast<std::uint32_t*>(std::aligned_alloc(BlockBytes, BlockBytes));
#endif
    if (block == nullptr) throw std::runtime_error("dispatch hit allocations: cannot allocate a guest block");
    std::memset(block, 0, BlockBytes);
    GuestAllocations::Mutation().Add(block, BlockBytes, true, true, true);
    return block;
}

void check(bool condition, const std::string& what) {
    if (!condition) throw std::runtime_error("dispatch hit allocations: " + what);
}

std::array<std::uint32_t, 4> BufferDescriptor(const void* data, std::uint32_t bytes) {
    const auto address = reinterpret_cast<std::uintptr_t>(data);
    return {static_cast<std::uint32_t>(address), static_cast<std::uint32_t>((address >> 32u) & 0xffffu), bytes, 0x31016facu};
}

void Prepare(QueueState& queue, std::uint32_t userWords) {
    const auto codeAddress = reinterpret_cast<std::uintptr_t>(AddressCode.data());
    const auto constants = reinterpret_cast<std::uintptr_t>(Constants);
    const auto input = reinterpret_cast<std::uintptr_t>(Input);
    const auto output = BufferDescriptor(Output, BufferBytes);
    const std::array<std::uint32_t, 8> user{static_cast<std::uint32_t>(constants), static_cast<std::uint32_t>(constants >> 32u), static_cast<std::uint32_t>(input), static_cast<std::uint32_t>(input >> 32u), output[0], output[1], output[2], output[3]};
    auto& registers = queue.shader;
    registers.insert_or_assign(0x20c, static_cast<std::uint32_t>(codeAddress >> 8u));
    registers.insert_or_assign(0x20d, static_cast<std::uint32_t>(codeAddress >> 40u));
    registers.insert_or_assign(0x207, Lanes);
    registers.insert_or_assign(0x208, 1u);
    registers.insert_or_assign(0x209, 1u);
    registers.insert_or_assign(0x213, userWords << 1u);
    for (std::uint32_t word = 0; word < userWords; ++word) registers.insert_or_assign(0x240 + word, word < user.size() ? user[word] : 0u);
}

std::size_t HitAllocations(std::uint32_t userWords, std::uint32_t constant = 0u) {
    const auto shaders = DriverTestAccess::Shaders();
    Submission submission{};
    submission.queue = ComputeQueue;
    submission.shaders = shaders;
    QueueState queue;
    Prepare(queue, userWords);
    const std::array<std::uint32_t, 5> packet{0xc0031500u, 1u, 1u, 1u, 0x8041u};
    for (std::uint32_t lane = 0; lane < Lanes; ++lane) Constants[lane] = constant;
    AgcDriver::GuestMemory::FlushGpuWrites(reinterpret_cast<std::uintptr_t>(Constants), BufferBytes);
    for (int warm = 0; warm < 4; ++warm) DriverTestAccess::Resolve(queue, packet, submission);
    std::size_t fewest = ~std::size_t{0};
    for (int sample = 0; sample < 5; ++sample) {
        allocations = 0;
        counting = true;
        DriverTestAccess::Resolve(queue, packet, submission);
        counting = false;
        fewest = std::min(fewest, allocations);
    }
    return fewest;
}

}

int main() {
    try {
        {
            const auto probe = OpenVulkanTestDevice();
            if (!probe) return VulkanTestSkipped;
        }

        Shader shader{};
        shader.file_header = 0x34333231;
        shader.version = 0x18;
        shader.header_size = sizeof(Shader);
        shader.shader_size = sizeof(AddressCode);
        shader.code = AddressCode.data();
        AgcDriverRegisterShader_nid_postfix(&shader);

        Constants = NewBlock();
        Input = NewBlock();
        Output = NewBlock();

        const auto few = HitAllocations(FewUserWords);
        const auto many = HitAllocations(ManyUserWords);
        std::printf("dispatch hit allocations: %zu with %u user words, %zu with %u\n", few, FewUserWords, many, ManyUserWords);
        check(many <= few, "a dispatch cache hit allocates " + std::to_string(many - few) + " more times with " + std::to_string(ManyUserWords) + " user words than with " + std::to_string(FewUserWords));
        const auto data = HitAllocations(FewUserWords, 0x5a5a5a5au);
        std::printf("dispatch data hit allocations: %zu with %u user words\n", data, FewUserWords);
        check(data <= few + 3, "a dispatch data hit with the same live words as the previous one allocates " + std::to_string(data - few) + " more times than a plain hit, expected at most 3");

        LibcRunShutdown_nid_postfix();
        std::puts("dispatch hit allocations tests passed");
        return 0;
    } catch (const std::exception& error) {
        std::cerr << error.what() << '\n';
        try { LibcRunShutdown_nid_postfix(); } catch (...) {}
        return 1;
    }
}
