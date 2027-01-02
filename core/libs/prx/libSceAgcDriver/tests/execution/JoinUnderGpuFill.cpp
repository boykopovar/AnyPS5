#include "prx/libSceAgcDriver/Execution/include/GuestMemory.hpp"
#include "prx/libSceAgcDriver/Execution/include/VulkanDevice.hpp"
#include "prx/libSceAgcDriver/Graphics/include/GuestBufferMemory.hpp"
#include "prx/libSceAgcDriver/Graphics/include/Recorder.hpp"
#include "prx/libc/include/GuestAllocations.hpp"
#include "prx/libc/include/GuestArena.hpp"
#include "prx/libc/include/GuestWriteWatch.hpp"
#include "VulkanTestDevice.hpp"
#ifdef _WIN32
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#else
#include <sys/mman.h>
#ifdef __linux__
#include <fcntl.h>
#include <unistd.h>
#endif
#endif
#include <array>
#include <chrono>
#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <iostream>
#include <mutex>
#include <string>
#include <string_view>

namespace {

using namespace AgcDriver::Graphics;
namespace Memory = AgcDriver::GuestMemory;

constexpr std::size_t Unit = 65536;
constexpr std::size_t FilledBytes = 16u << 20u;
constexpr unsigned JoinsPerRound = 4;
constexpr std::size_t MappedBytes = FilledBytes + JoinsPerRound * Unit;
constexpr std::size_t OverlapBytes = 16;
constexpr std::size_t PageBytes = 4096;
constexpr std::size_t ControlOffset = 64;
constexpr unsigned DefaultRounds = 200;
constexpr unsigned RefusedUppers = 3;
constexpr std::size_t RefusedBudget = FilledBytes + 2 * Unit;

std::string Text(const std::string& what) {
    return "join under gpu fill: " + what;
}

#ifdef __linux__
class SharedFixtureBacking {
public:
    SharedFixtureBacking() {
        descriptor = memfd_create("anyps5-join-under-gpu-fill", MFD_CLOEXEC | MFD_ALLOW_SEALING);
        Require(descriptor >= 0, Text("cannot allocate the shared backing"));
        if (ftruncate(descriptor, MappedBytes + Unit) != 0 || fcntl(descriptor, F_ADD_SEALS, F_SEAL_SHRINK) != 0) {
            close(descriptor);
            Require(false, Text("cannot size and seal the shared backing"));
        }
        void* mapped = mmap(nullptr, MappedBytes + Unit, PROT_READ | PROT_WRITE, MAP_SHARED, descriptor, 0);
        if (mapped == MAP_FAILED) {
            close(descriptor);
            Require(false, Text("cannot map the shared backing"));
        }
        const auto begin = reinterpret_cast<std::uintptr_t>(mapped);
        const auto aligned = (begin + Unit - 1) & ~std::uintptr_t{Unit - 1};
        offset = aligned - begin;
        if (offset != 0) munmap(mapped, offset);
        munmap(reinterpret_cast<void*>(aligned + MappedBytes), Unit - offset);
        block = reinterpret_cast<std::uint8_t*>(aligned);
        GuestWriteWatch::GuestWriteWatchRegister_nid_postfix(block, MappedBytes);
        current = this;
        GuestArena::GuestArenaSetSharedBacking_nid_postfix(resolve);
    }

    ~SharedFixtureBacking() {
        GuestArena::GuestArenaSetSharedBacking_nid_postfix(nullptr);
        GuestWriteWatch::GuestWriteWatchUnregister_nid_postfix(block, MappedBytes);
        munmap(block, MappedBytes);
        close(descriptor);
    }

    SharedFixtureBacking(const SharedFixtureBacking&) = delete;
    SharedFixtureBacking& operator=(const SharedFixtureBacking&) = delete;

    std::uint8_t* Data() const { return block; }

private:
    static bool resolve(std::uintptr_t address, std::size_t bytes, int* file, std::uint64_t* fileOffset) {
        const auto begin = reinterpret_cast<std::uintptr_t>(current->block);
        if (address < begin || address - begin >= MappedBytes || bytes > MappedBytes - (address - begin)) return false;
        *file = fcntl(current->descriptor, F_DUPFD_CLOEXEC, 0);
        if (*file < 0) return false;
        *fileOffset = current->offset + (address - begin);
        return true;
    }

    inline static const SharedFixtureBacking* current = nullptr;
    std::uint8_t* block = nullptr;
    std::uint64_t offset = 0;
    int descriptor = -1;
};
#endif

class GuestBlock {
public:
    explicit GuestBlock(std::uint8_t value) {
#ifdef _WIN32
        block = static_cast<std::uint8_t*>(GuestArena::GuestArenaAllocate_nid_postfix(MappedBytes, Unit));
        if (block != nullptr) GuestArena::GuestArenaCommit_nid_postfix(block, MappedBytes, PAGE_READWRITE, MappedBytes);
#elif defined(__linux__)
        block = backing.Data();
#else
        void* mapped = mmap(nullptr, MappedBytes + Unit, PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANONYMOUS, -1, 0);
        if (mapped != MAP_FAILED) {
            const auto begin = reinterpret_cast<std::uintptr_t>(mapped);
            const auto aligned = (begin + Unit - 1) & ~std::uintptr_t{Unit - 1};
            if (aligned != begin) munmap(mapped, aligned - begin);
            if (aligned != begin + Unit) munmap(reinterpret_cast<void*>(aligned + MappedBytes), begin + Unit - aligned);
            block = reinterpret_cast<std::uint8_t*>(aligned);
            GuestWriteWatch::GuestWriteWatchRegister_nid_postfix(block, MappedBytes);
        }
#endif
        Require(block != nullptr, Text("cannot allocate the guest block"));
        std::memset(block, value, MappedBytes);
        GuestAllocations::Mutation().Add(block, FilledBytes, true, true, true);
    }

    ~GuestBlock() {
        GuestAllocations::Mutation().Remove(block);
        for (unsigned index = 0; index < uppers; ++index) GuestAllocations::Mutation().Remove(block + FilledBytes + index * Unit);
#ifdef _WIN32
        GuestArena::GuestArenaReset_nid_postfix(block, MappedBytes);
        GuestArena::GuestArenaRelease_nid_postfix(block, MappedBytes);
#elif !defined(__linux__)
        munmap(block, MappedBytes);
        GuestWriteWatch::GuestWriteWatchUnregister_nid_postfix(block, MappedBytes);
#endif
    }

    GuestBlock(const GuestBlock&) = delete;
    GuestBlock& operator=(const GuestBlock&) = delete;

    std::size_t AddUpper() {
        GuestAllocations::Mutation().Add(block + FilledBytes + uppers * Unit, Unit, true, true, true);
        ++uppers;
        return FilledBytes + uppers * Unit;
    }

    const std::uint8_t* Data() const { return block; }
    std::uint64_t Address() const { return static_cast<std::uint64_t>(reinterpret_cast<std::uintptr_t>(block)); }

private:
#ifdef __linux__
    SharedFixtureBacking backing;
#endif
    std::uint8_t* block = nullptr;
    unsigned uppers = 0;
};

struct Count {
    unsigned rounds = 0;
    std::uint64_t pages = 0;
    std::uint64_t firstLost = 0;
    std::uint64_t firstPrevious = 0;
    std::uint64_t controlLost = 0;
    unsigned roundsWithLoss = 0;
    unsigned runningAtJoin = 0;
    unsigned runningAfterJoin = 0;
    unsigned runningAcrossJoin = 0;
    double untilIdleMs = 0;
    double joinMs = 0;
    std::uint64_t firstLostDownward = 0;
};

struct RestoreBudget {
    RestoreBudget() = default;
    RestoreBudget(const RestoreBudget&) = delete;
    RestoreBudget& operator=(const RestoreBudget&) = delete;
    ~RestoreBudget() { SetHostImportBudget(0); }
};

bool RefusedJoin(AgcDriver::VulkanDevice& device, const Context& context) {
    GuestBlock block(0);
    const auto address = block.Address();
    std::size_t joinedBytes = 0;
    for (unsigned index = 0; index < RefusedUppers; ++index) joinedBytes = block.AddUpper();
    const RestoreBudget restore;
    SetHostImportBudget(RefusedBudget);
    const auto joins = static_cast<std::size_t>(ImportRequester::Join);
    std::lock_guard gpu(Memory::GpuMutex());
    bool firstWaited = false;
    for (unsigned request = 0; request < 2; ++request) {
        const auto word = 0x01010101u * (request + 1u);
        const std::array<std::uint32_t, 4> pattern{word, word, word, word};
        Require(device.FillBuffer(address, FilledBytes, pattern), Text("the lower range cannot be filled under the small import budget"));
        const auto* own = ExistingHostImportFor(context, address, FilledBytes);
        Require(own != nullptr && own->base + own->bytes <= address + FilledBytes, Text("the lower range is not imported on its own under the small import budget"));
        auto* recorder = Recorder::Active();
        Require(recorder != nullptr && recorder->PendingWriteOverlaps(address, FilledBytes), Text("the fill of the lower range is not pending before the join"));
        const auto before = HostImportCounters().requesters[joins];
        const auto* joined = HostImportJoinedFor(context, address, joinedBytes);
        const auto after = HostImportCounters().requesters[joins];
        Require(joined == nullptr, Text("a join larger than the import budget was made"));
        Require(after.refused == before.refused + 1, Text("the join larger than the import budget was not refused once"));
        if (request == 0) {
            firstWaited = !recorder->PendingWriteOverlaps(address, FilledBytes);
            continue;
        }
        Require(after.remembered == before.remembered + 1, Text("the second request in the same frame was not refused from the remembered refusal"));
        Require(recorder->PendingWriteOverlaps(address, FilledBytes), Text("the second request in the same frame waited for the GPU work that writes into its pages although the join was already refused"));
    }
    device.SubmitRecorded();
    device.WaitIdle();
    std::puts("join under gpu fill: a second request in the same frame for a join refused for the import budget was refused from the remembered refusal while the GPU work that writes into its pages stayed pending");
    return firstWaited;
}

void Round(AgcDriver::VulkanDevice& device, const Context& context, std::uint8_t previous, std::uint8_t value, bool downward, bool waitFirst, Count& count) {
    GuestBlock block(previous);
    const auto address = block.Address();
    const auto word = 0x01010101u * value;
    const std::array<std::uint32_t, 4> pattern{word, word, word, word};
    constexpr std::size_t Pages = FilledBytes / PageBytes;
    {
        std::lock_guard gpu(Memory::GpuMutex());
        for (std::size_t index = 0; index < Pages; ++index) {
            const auto page = downward ? Pages - 1 - index : index;
            auto begin = address + page * PageBytes;
            auto bytes = PageBytes;
            if (page != 0) {
                begin -= OverlapBytes;
                bytes += OverlapBytes;
            }
            Require(device.FillBuffer(begin, bytes, pattern), Text("a page of the lower range cannot be filled"));
        }
        const auto* own = ExistingHostImportFor(context, address, FilledBytes);
        Require(own != nullptr && own->base + own->bytes <= address + FilledBytes, Text("the lower range is not imported on its own before the joins"));
        const auto submitted = std::chrono::steady_clock::now();
        device.SubmitRecorded();
        if (waitFirst) device.WaitIdle();
        for (unsigned join = 0; join < JoinsPerRound; ++join) {
            const auto joinedBytes = block.AddUpper();
            const bool before = device.SubmittedWorkRunning();
            const auto started = std::chrono::steady_clock::now();
            const auto* joined = HostImportJoinedFor(context, address, joinedBytes);
            count.joinMs += std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - started).count();
            Require(joined != nullptr && joined->base <= address && joined->base + joined->bytes >= address + joinedBytes, Text("no join was made over the lower range and the ranges after it"));
            const bool after = device.SubmittedWorkRunning();
            if (before) ++count.runningAtJoin;
            if (after) ++count.runningAfterJoin;
            if (before && after) ++count.runningAcrossJoin;
        }
        device.WaitIdle();
        count.untilIdleMs += std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - submitted).count();
    }
    const auto* data = block.Data();
    std::uint64_t lost = 0;
    for (std::size_t page = 0; page < FilledBytes; page += PageBytes) {
        if (data[page] != value) {
            ++lost;
            if (data[page] == previous) ++count.firstPrevious;
        }
        if (data[page + ControlOffset] != value) ++count.controlLost;
    }
    count.firstLost += lost;
    if (downward) count.firstLostDownward += lost;
    count.pages += FilledBytes / PageBytes;
    if (lost != 0) ++count.roundsWithLoss;
    ++count.rounds;
}

}

int main(int argc, char** argv) {
    try {
        unsigned rounds = DefaultRounds;
        bool waitFirst = false;
        for (int index = 1; index < argc; ++index) {
            const std::string_view argument(argv[index]);
            if (argument == "--wait-first") waitFirst = true;
            else if (argument == "--rounds" && index + 1 < argc) rounds = static_cast<unsigned>(std::strtoul(argv[++index], nullptr, 10));
            else Require(false, Text("unknown argument " + std::string(argument)));
        }
        Require(rounds != 0, Text("the number of rounds is not a positive number"));
        auto device = OpenVulkanTestDevice();
        if (!device) return VulkanTestSkipped;
        const auto context = device->graphicsContext();
        if (context.hostImportAlignment == 0) {
            std::puts("skipped, the device does not import guest memory");
            return VulkanTestSkipped;
        }
        [[maybe_unused]] const bool refusedJoinWaited = RefusedJoin(*device, context);
        Count count;
        std::uint8_t previous = 0;
        for (unsigned round = 0; round < rounds; ++round) {
            const auto value = static_cast<std::uint8_t>(previous == 0xffu ? 1u : previous + 1u);
            Round(*device, context, previous, value, round % 2 == 0, waitFirst, count);
            previous = value;
        }
        std::printf("join under gpu fill: %u rounds of %zu KiB filled on the GPU page by page, from the top in every other round, %u joins per round %s; the fill was running before %u joins, after %u, before and after %u; from the submit to idle %.2f ms per round, a join %.2f ms; %llu pages checked: byte 0 differs from the last fill in %llu pages (%llu hold the fill before, %llu of them in rounds filled from the top, %u rounds with a loss), byte %zu in %llu pages\n", count.rounds, FilledBytes >> 10u, JoinsPerRound, waitFirst ? "made after waiting for the fill" : "made while the fill was submitted", count.runningAtJoin, count.runningAfterJoin, count.runningAcrossJoin, count.untilIdleMs / count.rounds, count.joinMs / (count.rounds * JoinsPerRound), static_cast<unsigned long long>(count.pages), static_cast<unsigned long long>(count.firstLost), static_cast<unsigned long long>(count.firstPrevious), static_cast<unsigned long long>(count.firstLostDownward), count.roundsWithLoss, ControlOffset, static_cast<unsigned long long>(count.controlLost));
        Require(count.firstLost == 0 && count.controlLost == 0, Text("GPU stores into the joined pages were lost"));
        Require(waitFirst || count.runningAtJoin != 0, Text("the fill had ended before every join, so no join was made while GPU work wrote into its pages"));
#ifdef _WIN32
        Require(refusedJoinWaited, Text("the first request for the join refused for the import budget did not wait for the GPU work that writes into its pages"));
#endif
        std::puts("join under gpu fill tests passed");
        return 0;
    } catch (const std::exception& error) {
        std::cerr << error.what() << '\n';
        return 1;
    }
}
