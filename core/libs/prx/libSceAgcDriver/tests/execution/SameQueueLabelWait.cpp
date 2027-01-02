#include "VulkanTestDevice.hpp"
#include "prx/libSceAgcDriver/Execution/include/Driver.hpp"
#include "prx/libSceAgcDriver/Execution/include/GuestMemory.hpp"
#include "prx/libSceAgcDriver/Submit/include/Acb.hpp"
#include "prx/libSceAgcDriver/Submit/include/Dcb.hpp"
#include "prx/libc/include/GuestAllocations.hpp"
#include "prx/libc/include/GuestArena.hpp"
#include "prx/libc/include/GuestWriteWatch.hpp"
#include "prx/libkernel/Time/include/SleepWake.hpp"
#ifndef _WIN32
#include <sys/mman.h>
#endif
#ifdef _WIN32
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#endif
#include <algorithm>
#include <array>
#include <atomic>
#include <chrono>
#include <cstdint>
#include <cstdlib>
#include <cstring>
#include <initializer_list>
#include <iostream>
#include <stdexcept>
#include <string>
#include <string_view>
#include <thread>
#include <utility>
#include <vector>

namespace {

void Require(bool condition, const std::string& message) {
    if (!condition) throw std::runtime_error(message);
}

alignas(256) std::array<std::uint32_t, 15> SpinCode{0xf4080200u, 0xfa000000u, 0xbe840381u, 0x9304ff04u, 0x0019660du, 0x8004ff04u, 0x3c6ef35fu, 0x80828102u, 0xbf078002u, 0xbf85fff9u, 0xbf8cc07fu, 0x7e000204u, 0xe0700000u, 0x80020000u, 0xbf810000u};

constexpr std::uint32_t SpinIterations = 1u << 20u;
constexpr std::size_t BlockBytes = 65536;
constexpr std::size_t FlagBytes = 2 * BlockBytes;
constexpr std::uint32_t Waits = 16;
constexpr std::uint32_t MaxAttempts = 12;

struct Slot {
    alignas(256) std::array<std::uint32_t, 4> spinOutput{};
    alignas(256) std::array<std::uint32_t, 4> spinDescriptor{};
    alignas(256) volatile std::uint32_t label = 0;
    alignas(256) volatile std::uint32_t done = 0;
    alignas(256) volatile std::uint32_t gate = 0;
};

class GuestBlock {
public:
    GuestBlock() {
#ifdef _WIN32
        block = static_cast<std::uint8_t*>(VirtualAlloc(nullptr, BlockBytes, MEM_RESERVE | MEM_COMMIT, PAGE_READWRITE));
#else
        block = static_cast<std::uint8_t*>(std::aligned_alloc(BlockBytes, BlockBytes));
#endif
        Require(block != nullptr, "same-queue label wait: cannot allocate the guest block");
        std::memset(block, 0, BlockBytes);
        GuestAllocations::Mutation().Add(block, BlockBytes, true, true, true);
    }

    ~GuestBlock() {
        GuestAllocations::Mutation().Remove(block);
#ifdef _WIN32
        VirtualFree(block, 0, MEM_RELEASE);
#else
        std::free(block);
#endif
    }

    GuestBlock(const GuestBlock&) = delete;
    GuestBlock& operator=(const GuestBlock&) = delete;

    Slot& Data() { return *reinterpret_cast<Slot*>(block); }

private:
    std::uint8_t* block = nullptr;
};

class WatchedFlag {
public:
    WatchedFlag() {
        if (!AgcDriver::GuestMemory::WriteWatched()) return;
#ifdef _WIN32
        block = static_cast<std::uint8_t*>(GuestArena::GuestArenaAllocate_nid_postfix(FlagBytes, BlockBytes));
        GuestArena::GuestArenaCommit_nid_postfix(block, FlagBytes, PAGE_READWRITE, FlagBytes);
#else
        void* raw = mmap(nullptr, FlagBytes + BlockBytes, PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANONYMOUS, -1, 0);
        Require(raw != MAP_FAILED, "same-queue label wait: cannot map the watched block");
        const auto begin = reinterpret_cast<std::uintptr_t>(raw);
        const auto aligned = (begin + BlockBytes - 1) & ~(static_cast<std::uintptr_t>(BlockBytes) - 1);
        if (aligned != begin) munmap(raw, aligned - begin);
        if (aligned + FlagBytes != begin + FlagBytes + BlockBytes) munmap(reinterpret_cast<void*>(aligned + FlagBytes), begin + BlockBytes - aligned);
        block = reinterpret_cast<std::uint8_t*>(aligned);
        GuestWriteWatch::GuestWriteWatchRegister_nid_postfix(block, FlagBytes);
#endif
        Require(AgcDriver::GuestMemory::Watched(reinterpret_cast<std::uint64_t>(block), FlagBytes), "same-queue label wait: the flag block is not write-watched");
        GuestAllocations::Mutation().Add(block, FlagBytes, true, true, true);
    }

    ~WatchedFlag() {
        if (block == nullptr) return;
        GuestAllocations::Mutation().Remove(block);
#ifdef _WIN32
        GuestArena::GuestArenaReset_nid_postfix(block, FlagBytes);
        GuestArena::GuestArenaRelease_nid_postfix(block, FlagBytes);
#else
        munmap(block, FlagBytes);
        GuestWriteWatch::GuestWriteWatchUnregister_nid_postfix(block, FlagBytes);
#endif
    }

    WatchedFlag(const WatchedFlag&) = delete;
    WatchedFlag& operator=(const WatchedFlag&) = delete;

    volatile std::uint32_t* Flag() { return block == nullptr ? nullptr : reinterpret_cast<volatile std::uint32_t*>(block); }
    volatile std::uint32_t* Done() { return reinterpret_cast<volatile std::uint32_t*>(block + BlockBytes); }

private:
    std::uint8_t* block = nullptr;
};

std::uint32_t Low(const volatile void* pointer) {
    return static_cast<std::uint32_t>(reinterpret_cast<std::uintptr_t>(pointer));
}

std::uint32_t High(const volatile void* pointer) {
    return static_cast<std::uint32_t>(static_cast<std::uint64_t>(reinterpret_cast<std::uintptr_t>(pointer)) >> 32u);
}

void SetShaderRegister(std::vector<std::uint32_t>& words, std::uint32_t offset, std::uint32_t value) {
    words.insert(words.end(), {0xc0017600u, offset, value});
}

void Dispatch(std::vector<std::uint32_t>& words, const void* code, std::initializer_list<std::uint32_t> userData) {
    const auto address = static_cast<std::uint64_t>(reinterpret_cast<std::uintptr_t>(code));
    SetShaderRegister(words, 0x20c, static_cast<std::uint32_t>(address >> 8u));
    SetShaderRegister(words, 0x20d, static_cast<std::uint32_t>(address >> 40u) & 0xffu);
    for (const std::uint32_t offset : {0x207u, 0x208u, 0x209u}) SetShaderRegister(words, offset, 1);
    SetShaderRegister(words, 0x212, 0);
    SetShaderRegister(words, 0x213, static_cast<std::uint32_t>(userData.size()) << 1u);
    std::uint32_t offset = 0x240;
    for (const auto value : userData) SetShaderRegister(words, offset++, value);
    words.insert(words.end(), {0xc0031500u, 1, 1, 1, 0x8041u});
}

void ReleaseLabel(std::vector<std::uint32_t>& words, volatile std::uint32_t* target, std::uint32_t value) {
    words.insert(words.end(), {0xc0064900u, 0x514u, (1u << 29u) | (2u << 24u), Low(target), High(target), value, 0u, 0u});
}

void WriteData(std::vector<std::uint32_t>& words, volatile std::uint32_t* target, std::uint32_t value) {
    words.insert(words.end(), {0xc0033700u, 0x00100200u, Low(target), High(target), value});
}

void LongWriteData(std::vector<std::uint32_t>& words, volatile std::uint32_t* target, std::uint32_t value) {
    constexpr std::uint32_t count = 16;
    words.insert(words.end(), {0xc0003700u | (count + 2u) << 16u, 0x00100200u, Low(target), High(target)});
    words.insert(words.end(), count, value);
}

void WaitEqual(std::vector<std::uint32_t>& words, volatile std::uint32_t* target, std::uint32_t value) {
    words.insert(words.end(), {0xc0053c00u, 0x13u, Low(target), High(target), value, 0xffffffffu, 0x19u});
}

std::uint64_t Run(Slot& slot, std::uint32_t value, bool wait) {
    slot.spinDescriptor = {Low(slot.spinOutput.data()), High(slot.spinOutput.data()) & 0xffffu, sizeof(slot.spinOutput), 0x31016facu};
    slot.done = 0;
    std::vector<std::uint32_t> words;
    Dispatch(words, SpinCode.data(), {Low(slot.spinDescriptor.data()), High(slot.spinDescriptor.data()), SpinIterations});
    for (std::uint32_t index = 0; index < Waits; ++index) {
        ReleaseLabel(words, &slot.label, value + index);
        if (wait) WaitEqual(words, &slot.label, value + index);
    }
    WriteData(words, &slot.done, 1);
    const auto before = AgcDriver::GuestMemory::CollectEpochBumps();
    Packet packet{words.data(), static_cast<std::uint32_t>(words.size()), 0, {}};
    Require(sceAgcDriverSubmitAcb(0x20, &packet) == 0, "compute submit failed");
    const auto start = std::chrono::steady_clock::now();
    while (slot.done == 0) {
        Require(std::chrono::steady_clock::now() - start < std::chrono::seconds(10), "the submission did not finish");
        std::this_thread::sleep_for(std::chrono::microseconds(100));
    }
    AgcDriverWaitIdle_nid_postfix();
    Require(slot.label == value + Waits - 1, "the last label did not reach memory");
    return AgcDriver::GuestMemory::CollectEpochBumps() - before;
}

std::uint64_t RunFlag(WatchedFlag& flag, std::uint32_t waits) {
    *flag.Done() = 0;
    std::vector<std::uint32_t> words;
    for (std::uint32_t index = 0; index < waits; ++index) WaitEqual(words, flag.Flag(), 1);
    WriteData(words, flag.Done(), 1);
    const auto before = AgcDriver::GuestMemory::CollectEpochBumps();
    Packet packet{words.data(), static_cast<std::uint32_t>(words.size()), 0, {}};
    Require(sceAgcDriverSubmitAcb(0x20, &packet) == 0, "flag wait submit failed");
    const auto start = std::chrono::steady_clock::now();
    while (*flag.Done() == 0) {
        Require(std::chrono::steady_clock::now() - start < std::chrono::seconds(10), "the flag wait submission did not finish");
        std::this_thread::sleep_for(std::chrono::microseconds(100));
    }
    AgcDriverWaitIdle_nid_postfix();
    return AgcDriver::GuestMemory::CollectEpochBumps() - before;
}

std::uint64_t RunLanded(Slot& slot, std::uint32_t value, bool wait) {
    slot.done = 0;
    slot.gate = 0;
    std::vector<std::uint32_t> words;
    for (std::uint32_t index = 0; index < Waits; ++index) {
        ReleaseLabel(words, &slot.label, value + index);
        WaitEqual(words, &slot.gate, index + 1);
        if (wait) WaitEqual(words, &slot.label, value + index);
    }
    WriteData(words, &slot.done, 1);
    const auto before = AgcDriver::GuestMemory::CollectEpochBumps();
    Packet packet{words.data(), static_cast<std::uint32_t>(words.size()), 0, {}};
    Require(sceAgcDriverSubmitAcb(0x20, &packet) == 0, "gated compute submit failed");
    const auto start = std::chrono::steady_clock::now();
    for (std::uint32_t index = 0; index < Waits; ++index) {
        while (slot.label != value + index) {
            Require(std::chrono::steady_clock::now() - start < std::chrono::seconds(10), "label " + std::to_string(index) + " of the gated submission did not reach memory");
            std::this_thread::sleep_for(std::chrono::microseconds(100));
        }
        slot.gate = index + 1;
    }
    while (slot.done == 0) {
        Require(std::chrono::steady_clock::now() - start < std::chrono::seconds(10), "the gated submission did not finish");
        std::this_thread::sleep_for(std::chrono::microseconds(100));
    }
    AgcDriverWaitIdle_nid_postfix();
    return AgcDriver::GuestMemory::CollectEpochBumps() - before;
}

class StoreHold {
public:
    explicit StoreHold(const volatile std::uint32_t* target) : before(AgcDriver::GuestMemory::CurrentFlushHook()) {
        address.store(reinterpret_cast<std::uintptr_t>(target));
        next.store(before);
        AgcDriver::GuestMemory::SetFlushHook(&Stop);
    }

    ~StoreHold() {
        End();
        AgcDriver::GuestMemory::SetFlushHook(before);
    }

    StoreHold(const StoreHold&) = delete;
    StoreHold& operator=(const StoreHold&) = delete;

    bool Held() const { return held.load(); }
    void Release() { held.store(false); }
    void End() { address.store(0); }

private:
    using Hook = void (*)(std::uint64_t, std::size_t);

    static void Stop(std::uint64_t begin, std::size_t bytes) {
        if (const auto hook = next.load()) hook(begin, bytes);
        const auto wanted = address.load();
        if (wanted < begin || wanted >= begin + bytes) return;
        held.store(true);
        while (held.load() && address.load() != 0) std::this_thread::yield();
    }

    inline static std::atomic<std::uint64_t> address{0};
    inline static std::atomic<bool> held{false};
    inline static std::atomic<Hook> next{nullptr};
    Hook before;
};

using LabelPacket = void (*)(std::vector<std::uint32_t>&, volatile std::uint32_t*, std::uint32_t);

void CpuLabelWake(Slot& slot, const std::string& queue, int (*submitPacket)(const Packet&), LabelPacket label) {
    const auto submit = [&](std::uint32_t value) {
        std::vector<std::uint32_t> words;
        label(words, &slot.done, value);
        return submitPacket(Packet{words.data(), static_cast<std::uint32_t>(words.size()), 0, {}});
    };
    Require(submit(1) == 0, queue + ": CPU label wake warmup submit failed");
    AgcDriverWaitIdle_nid_postfix();
    Require(slot.done == 1, queue + ": the first CPU label did not reach guest memory");
    constexpr std::uint64_t SleepNanos = 1000000;
    int result = -1;
    std::uint32_t slept = 0;
    std::jthread worker;
    StoreHold store(&slot.done);
    KernelNoteGpuSubmit_nid_no_patch();
    SleepWake::Request request{SleepNanos};
    const auto start = std::chrono::steady_clock::now();
    const auto inTime = [&] { return std::chrono::steady_clock::now() - start < std::chrono::seconds(10); };
    worker = std::jthread([&] { result = submit(2); });
    while (slot.done != 2) {
        Require(inTime(), queue + ": the CPU label did not reach guest memory");
        if (!store.Held()) {
            std::this_thread::yield();
            continue;
        }
        if (slot.done != 2) {
            Require(!SleepWake::Sleep(SleepNanos, request), queue + ": a CPU label ended the guest's short sleep before its bytes were in memory");
            ++slept;
        }
        store.Release();
    }
    Require(slept != 0, queue + ": no store of the CPU label was held back");
    store.End();
    while (!SleepWake::Sleep(SleepNanos, request)) Require(inTime(), queue + ": a completed CPU label did not end the guest's short sleep");
    worker.join();
    Require(result == 0, queue + ": the CPU label submit failed");
    std::cout << queue << ": a CPU label ends the guest's short sleep, and not before its bytes are in memory: " << slept << " sleeps ran on while its store was held back\n";
}

}

int main(int argc, char** argv) {
    try {
        auto device = OpenVulkanTestDevice();
        if (!device) return VulkanTestSkipped;
        device.reset();
        GuestBlock block;
        auto& slot = block.Data();
        if (argc == 2 && std::string_view(argv[1]) == "--cpu-label-wake-only") {
            const std::initializer_list<std::pair<const char*, LabelPacket>> labels{{"WRITE_DATA", WriteData}, {"WRITE_DATA of 64 bytes", LongWriteData}, {"RELEASE_MEM with an interrupt", ReleaseLabel}};
            for (const auto& [name, label] : labels) {
                CpuLabelWake(slot, std::string("compute queue, ") + name, [](const Packet& packet) { return sceAgcDriverSubmitAcb(0x20, &packet); }, label);
                CpuLabelWake(slot, std::string("graphics queue, ") + name, [](const Packet& packet) { return sceAgcDriverSubmitDcb(&packet); }, label);
            }
            AgcDriverShutdown_nid_postfix();
            return 0;
        }
        Run(slot, 1, false);
        std::uint64_t extra = ~std::uint64_t{0};
        for (std::uint32_t attempt = 0; attempt < MaxAttempts && extra >= Waits / 2; ++attempt) {
            const auto without = Run(slot, 100 + attempt * 2 * Waits, false);
            const auto with = Run(slot, 100 + (attempt * 2 + 1) * Waits, true);
            std::cout << "attempt " << attempt << ": " << with << " bumps with " << Waits << " waits, " << without << " without\n";
            extra = std::min(extra, with > without ? with - without : 0);
        }
        Require(extra < Waits / 2, "WAIT_REG_MEMs satisfied by labels their own queue released earlier in the submission started new collect epochs: " + std::to_string(extra) + " extra bumps for " + std::to_string(Waits) + " waits");
        std::uint64_t landedExtra = ~std::uint64_t{0};
        for (std::uint32_t attempt = 0; attempt < 3; ++attempt) {
            const auto without = RunLanded(slot, 1000 + attempt * 2 * Waits, false);
            const auto with = RunLanded(slot, 1000 + (attempt * 2 + 1) * Waits, true);
            std::cout << "landed attempt " << attempt << ": " << with << " bumps with " << Waits << " waits, " << without << " without\n";
            landedExtra = std::min(landedExtra, with > without ? with - without : 0);
        }
        Require(landedExtra < Waits / 2, "WAIT_REG_MEMs that found the labels their own queue released earlier in the submission already in memory started new collect epochs: " + std::to_string(landedExtra) + " extra bumps for " + std::to_string(Waits) + " waits");
        WatchedFlag flag;
        if (flag.Flag() == nullptr) {
            std::cout << "write watching unavailable: waits on a CPU flag not tested\n";
        } else {
            *flag.Flag() = 1;
            RunFlag(flag, 1);
            std::uint64_t repeatedExtra = ~std::uint64_t{0};
            for (std::uint32_t attempt = 0; attempt < 3; ++attempt) {
                const auto without = RunFlag(flag, 0);
                const auto with = RunFlag(flag, Waits);
                std::cout << "flag attempt " << attempt << ": " << with << " bumps with " << Waits << " waits, " << without << " without\n";
                repeatedExtra = std::min(repeatedExtra, with > without ? with - without : 0);
            }
            Require(repeatedExtra < Waits / 2, "WAIT_REG_MEMs on a CPU flag an earlier wait already saw with the same value, unwritten since, started new collect epochs: " + std::to_string(repeatedExtra) + " extra bumps for " + std::to_string(Waits) + " waits");
            std::uint64_t rewrittenExtra = ~std::uint64_t{0};
            for (std::uint32_t attempt = 0; attempt < 3; ++attempt) {
                const auto without = RunFlag(flag, 0);
                *flag.Flag() = 1;
                const auto with = RunFlag(flag, 1);
                std::cout << "rewritten flag attempt " << attempt << ": " << with << " bumps with one wait, " << without << " without\n";
                rewrittenExtra = std::min(rewrittenExtra, with > without ? with - without : 0);
            }
            Require(rewrittenExtra >= 1, "a WAIT_REG_MEM on a CPU flag rewritten with the same value did not start a new collect epoch");
        }
        std::cout << "same-queue label wait test passed\n";
        AgcDriverShutdown_nid_postfix();
        return 0;
    } catch (const std::exception& error) {
        std::cerr << error.what() << '\n';
        try {
            AgcDriverShutdown_nid_postfix();
        } catch (const std::exception& shutdownError) {
            std::cerr << shutdownError.what() << '\n';
        }
        return 1;
    }
}
