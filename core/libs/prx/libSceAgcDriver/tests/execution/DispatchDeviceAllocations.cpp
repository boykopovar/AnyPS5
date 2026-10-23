#include "prx/libSceAgcDriver/Execution/include/Driver.hpp"
#include "prx/libSceAgcDriver/Execution/include/Driver/Driver.hpp"
#include "prx/libSceAgcDriver/Execution/include/GuestMemory.hpp"
#include "prx/libSceAgcDriver/Execution/include/Driver/Shaders/ShaderRegistry.hpp"
#include "prx/libSceAgcDriver/Execution/include/VulkanDevice.hpp"
#include "prx/libSceAgcDriver/Graphics/include/GuestBufferMemory.hpp"
#include "prx/libSceAgcDriver/Graphics/include/ShaderResources.hpp"
#include "prx/libSceAgcDriver/Submit/include/Acb.hpp"
#include "prx/libc/include/GuestAllocations.hpp"
#include "prx/libc/include/GuestArena.hpp"
#include "prx/libc/include/Shutdown.hpp"
#include "VulkanTestDevice.hpp"
#ifdef _WIN32
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#endif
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
    static void Dispatch(QueueState& queue, std::span<const std::uint32_t> packet, const Submission& submission) { Driver::Get().dispatch(queue, packet, submission); }
    static std::shared_ptr<const ShaderRegistry> Shaders() { return Driver::Get().RegisteredShaders(); }
    static std::uint64_t LayoutLookups() {
        const auto device = Driver::Get().device.Load();
        return device->graphicsContext().descriptorCache->Counters().layoutHits;
    }
    static void Drain() {
        if (const auto device = Driver::Get().device.Load()) {
            GuestMemory::TagGpuLockSite(GuestMemory::GpuLockSite::Dispatch);
            std::lock_guard lock(GuestMemory::GpuMutex());
            device->SubmitRecorded(false);
        }
        Driver::Get().WaitIdle();
    }
};
}

namespace {

using namespace AgcDriver;
using namespace AgcDriver::DriverDetail;

constexpr std::uint32_t Lanes = 32;
constexpr std::uint32_t BufferBytes = Lanes * 4u;
constexpr std::uint32_t ComputeQueue = 0x20;
constexpr std::size_t BlockBytes = 65536;
constexpr int FewPending = 20;
constexpr int ManyPending = 300;

std::uint32_t* Constants = nullptr;
std::uint32_t* Input = nullptr;
std::uint32_t* Output = nullptr;

alignas(256) constexpr std::array<std::uint32_t, 13> AddressCode{0xf4000200u, 0xfa000000u, 0x34020082u, 0xdc308000u, 0x03020001u, 0xbf8cc07fu, 0x7e040208u, 0x4a040481u, 0xbf8c3f70u, 0x4a040503u, 0xe0701000u, 0x80010201u, 0xbf810000u};

std::uint32_t* NewBlock(bool arena) {
    const bool useArena = arena && GuestArena::GuestArenaAvailable_nid_postfix();
    std::uint32_t* block = nullptr;
    if (useArena) {
        block = static_cast<std::uint32_t*>(GuestArena::GuestArenaAllocate_nid_postfix(BlockBytes, BlockBytes));
        if (block != nullptr) GuestArena::GuestArenaCommit_nid_postfix(block, BlockBytes, 0x04, BlockBytes);
    } else {
#ifdef _WIN32
        block = static_cast<std::uint32_t*>(VirtualAlloc(nullptr, BlockBytes, MEM_RESERVE | MEM_COMMIT, PAGE_READWRITE));
#else
        block = static_cast<std::uint32_t*>(std::aligned_alloc(BlockBytes, BlockBytes));
#endif
    }
    if (block == nullptr) throw std::runtime_error("dispatch device allocations: cannot allocate a guest block");
    std::memset(block, 0, BlockBytes);
    GuestAllocations::Mutation().Add(block, BlockBytes, true, true, true);
    return block;
}

void check(bool condition, const std::string& what) {
    if (!condition) throw std::runtime_error("dispatch device allocations: " + what);
}

std::array<std::uint32_t, 4> BufferDescriptor(const void* data, std::uint32_t bytes) {
    const auto address = reinterpret_cast<std::uintptr_t>(data);
    return {static_cast<std::uint32_t>(address), static_cast<std::uint32_t>((address >> 32u) & 0xffffu), bytes, 0x31016facu};
}

void Prepare(QueueState& queue) {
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
    registers.insert_or_assign(0x213, static_cast<std::uint32_t>(user.size()) << 1u);
    for (std::uint32_t word = 0; word < user.size(); ++word) registers.insert_or_assign(0x240 + word, user[word]);
}

std::size_t AllocationsAfter(QueueState& queue, const std::array<std::uint32_t, 5>& packet, const Submission& submission, int pending) {
    for (int dispatched = 0; dispatched < pending; ++dispatched) DriverTestAccess::Dispatch(queue, packet, submission);
    allocations = 0;
    counting = true;
    DriverTestAccess::Dispatch(queue, packet, submission);
    counting = false;
    const auto counted = allocations;
    DriverTestAccess::Drain();
    return counted;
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

        Constants = NewBlock(true);
        Input = NewBlock(false);
        Output = NewBlock(false);

        const auto shaders = DriverTestAccess::Shaders();
        Submission submission{};
        submission.queue = ComputeQueue;
        submission.shaders = shaders;
        QueueState queue;
        Prepare(queue);
        const std::array<std::uint32_t, 5> packet{0xc0031500u, 1u, 1u, 1u, 0x8041u};
        for (int warm = 0; warm < 4; ++warm) DriverTestAccess::Dispatch(queue, packet, submission);
        DriverTestAccess::Drain();

        const auto few = AllocationsAfter(queue, packet, submission, FewPending - 1);
        const auto many = AllocationsAfter(queue, packet, submission, ManyPending - 1);
        std::printf("dispatch device allocations: %zu with %d dispatches pending, %zu with %d\n", few, FewPending, many, ManyPending);
        check(many <= few, "a dispatch allocates " + std::to_string(many - few) + " more times with " + std::to_string(ManyPending) + " dispatches pending than with " + std::to_string(FewPending));

        const auto lookupsBefore = DriverTestAccess::LayoutLookups();
        DriverTestAccess::Dispatch(queue, packet, submission);
        const auto lookups = DriverTestAccess::LayoutLookups() - lookupsBefore;
        DriverTestAccess::Drain();
        std::printf("dispatch device allocations: %llu descriptor set layout lookups in a dispatch\n", static_cast<unsigned long long>(lookups));
        check(lookups <= 1, "a dispatch of a resident pipeline looked its set layout up " + std::to_string(lookups) + " times");

        LibcRunShutdown_nid_postfix();
        std::puts("dispatch device allocations tests passed");
        return 0;
    } catch (const std::exception& error) {
        std::cerr << error.what() << '\n';
        try { LibcRunShutdown_nid_postfix(); } catch (...) {}
        return 1;
    }
}
