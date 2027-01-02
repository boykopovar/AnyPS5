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
#ifdef _WIN32
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#else
#include <sys/mman.h>
#endif

namespace {

constexpr std::size_t CommandBytes = sizeof(Apr::WriteAddressCommand);
constexpr std::size_t SpareBlocks = 64;
constexpr int CopyFailed = static_cast<int>(0x8002000eu);

void Require(bool condition, const char* message) {
    if (!condition) throw std::runtime_error(message);
}

struct Commands {
    alignas(8) std::array<std::uint8_t, CommandBytes> memory{};
    alignas(8) std::array<std::uint64_t, 4> done{};
    Apr::CommandBufferObject buffer{};

    void Begin(void* base) {
        Require(sceAmprCommandBufferConstructor(&buffer) == 0, "a command buffer was not constructed");
        Require(sceAmprCommandBufferSetBuffer(&buffer, base, static_cast<std::uint32_t>(memory.size())) == 0, "a command buffer did not take its memory");
    }

    void Begin() { Begin(memory.data()); }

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

class OwnPage {
public:
    OwnPage() {
#ifdef _WIN32
        base = VirtualAlloc(nullptr, Bytes, MEM_RESERVE | MEM_COMMIT, PAGE_READWRITE);
#else
        base = mmap(nullptr, Bytes, PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANONYMOUS, -1, 0);
        if (base == MAP_FAILED) base = nullptr;
#endif
        Require(base != nullptr, "the test has no page of its own");
    }

    ~OwnPage() {
#ifdef _WIN32
        VirtualFree(base, 0, MEM_RELEASE);
#else
        munmap(base, Bytes);
#endif
    }

    OwnPage(const OwnPage&) = delete;
    OwnPage& operator=(const OwnPage&) = delete;

    void* Data() const { return base; }

    void Readable(bool readable) const {
#ifdef _WIN32
        DWORD previous = 0;
        Require(VirtualProtect(base, Bytes, readable ? PAGE_READWRITE : PAGE_NOACCESS, &previous) != 0, "the test cannot protect its page");
#else
        Require(mprotect(base, Bytes, readable ? PROT_READ | PROT_WRITE : PROT_NONE) == 0, "the test cannot protect its page");
#endif
    }

private:
    static constexpr std::size_t Bytes = 64 * 1024;
    void* base = nullptr;
};

void failedCopyKeepsLeasedMemory() {
    Commands earlier;
    earlier.Expand(1);
    const void* spare = earlier.buffer.base;
    earlier.End();
    const auto lease = GuestAllocations::GuestAllocationsAcquire_nid_postfix();
    const OwnPage page;
    Commands commands;
    commands.Begin(page.Data());
    commands.Write(1, 3);
    page.Readable(false);
    const int result = sceAmprCommandBufferWriteAddressOnCompletion(&commands.buffer, &commands.done[1], 4);
    page.Readable(true);
    Require(result == CopyFailed, "a command buffer grew although its commands could not be read");
    Require(registered(spare), "a failed copy freed memory that a lease covers");
    Require(commands.buffer.base == page.Data() && commands.buffer.numCommands == 1, "a failed copy changed the command buffer");
    commands.Write(1, 4);
    Require(commands.buffer.base == spare, "a failed copy lost the memory it took");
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
    run("a copy that fails under a lease", failedCopyKeepsLeasedMemory);
    run("a command buffer built again under a lease", leasedMemoryIsNotWaitedFor);
    run("a large command buffer", largeMemoryIsFreed);
    run("live command buffers", liveBuffersKeepTheirOwnMemory);
    run("a command buffer that grows again", grownBufferKeepsItsCommands);
    return failures == 0 ? 0 : 1;
}
