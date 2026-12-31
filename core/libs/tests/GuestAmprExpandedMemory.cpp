#include "prx/libSceAmpr/include/Api.hpp"
#include "prx/libkernel/include/Api.hpp"
#include "prx/libc/include/GuestAllocations.hpp"
#include <array>
#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <exception>
#include <set>
#include <stdexcept>
#include <string>
#include <vector>

namespace {

constexpr std::size_t CommandBytes = sizeof(Apr::WriteAddressCommand);
constexpr std::size_t SpareBlocks = 64;

void Require(bool condition, const char* message) {
    if (!condition) throw std::runtime_error(message);
}

struct Commands {
    alignas(8) std::array<std::uint8_t, CommandBytes> memory{};
    alignas(8) std::array<std::uint64_t, 4> done{};
    Apr::CommandBufferObject buffer{};

    void Begin() {
        Require(sceAmprCommandBufferConstructor(&buffer) == 0, "a command buffer was not constructed");
        Require(sceAmprCommandBufferSetBuffer(&buffer, memory.data(), static_cast<std::uint32_t>(memory.size())) == 0, "a command buffer did not take its memory");
    }

    void Write(std::size_t count, std::uint64_t value) {
        for (std::size_t index = 0; index < count; ++index) {
            Require(sceAmprCommandBufferWriteAddressOnCompletion(&buffer, &done[index % done.size()], value + index % done.size()) == 0, "a completion write was not recorded");
        }
    }

    void Expand(std::uint64_t value) {
        Begin();
        Write(done.size(), value);
        Require(buffer.base != nullptr && buffer.base != memory.data(), "the recorded commands did not outgrow the command buffer's memory");
    }

    void RequireExecuted(std::uint64_t value) {
        done.fill(0);
        Require(sceKernelAprSubmitCommandBuffer(&buffer, 0) == 0, "the recorded commands were not submitted");
        for (std::size_t index = 0; index < done.size(); ++index) Require(done[index] == value + index, "a completion write stored another command's value");
    }

    void End() { Require(sceAmprCommandBufferDestructor(&buffer) == 0, "a command buffer was not destroyed"); }
};

bool registered(const void* memory) {
    return GuestAllocations::Mutation().Lookup(reinterpret_cast<std::uintptr_t>(memory)) != nullptr;
}

void leasedMemoryIsNotWaitedFor() {
    Commands commands;
    commands.Expand(1);
    const auto lease = GuestAllocations::GuestAllocationsAcquire_nid_postfix();
    for (std::uint64_t round = 1; round < 8; ++round) {
        commands.Expand(round * 16);
        commands.RequireExecuted(round * 16);
    }
    commands.End();
}

void liveBuffersKeepTheirOwnMemory() {
    std::vector<Commands> live(SpareBlocks + 16);
    std::set<const void*> memory;
    for (int round = 0; round < 2; ++round) {
        memory.clear();
        for (std::size_t index = 0; index < live.size(); ++index) {
            live[index].Expand(index * 16 + 1);
            memory.insert(live[index].buffer.base);
        }
        Require(memory.size() == live.size(), "two live command buffers share their expanded memory");
        for (std::size_t index = 0; index < live.size(); ++index) live[index].RequireExecuted(index * 16 + 1);
        for (auto& commands : live) commands.End();
    }
    std::size_t kept = 0;
    for (const auto* block : memory) kept += registered(block) ? 1u : 0u;
    Require(kept == SpareBlocks, "the released command buffers do not leave 64 blocks for later ones");
}

void grownBufferKeepsItsCommands() {
    Commands commands;
    commands.Expand(5);
    const void* first = commands.buffer.base;
    commands.Write(256, 5);
    Require(commands.buffer.base != first, "the recorded commands did not outgrow the expanded memory");
    Require(commands.buffer.numCommands == 260 && commands.buffer.offset == 260 * CommandBytes, "a grown command buffer lost commands");
    commands.RequireExecuted(5);
    commands.End();
}

void largeMemoryIsFreed() {
    Commands commands;
    commands.Begin();
    commands.Write(128 * 1024 / CommandBytes, 9);
    const void* large = commands.buffer.base;
    Require(registered(large), "the expanded memory of a live command buffer is not registered");
    commands.End();
    Require(!registered(large), "a released command buffer kept more than 64 KiB for later ones");
}

}

int main() {
#ifdef _WIN32
    _putenv_s("APS5_PIN_WAIT_MS", "100");
#else
    setenv("APS5_PIN_WAIT_MS", "100", 1);
#endif
    int failures = 0;
    const auto run = [&](const char* name, void (*test)()) {
        try {
            test();
            std::printf("%s: passed\n", name);
        } catch (const std::exception& error) {
            std::fprintf(stderr, "%s: %s\n", name, error.what());
            ++failures;
        }
    };
    run("a command buffer built again under a lease", leasedMemoryIsNotWaitedFor);
    run("a large command buffer", largeMemoryIsFreed);
    run("live command buffers", liveBuffersKeepTheirOwnMemory);
    run("a command buffer that grows again", grownBufferKeepsItsCommands);
    return failures == 0 ? 0 : 1;
}
