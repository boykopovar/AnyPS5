#include "prx/libSceAgcDriver/Execution/include/GuestMemory.hpp"
#include "prx/libSceAmpr/include/Api.hpp"
#include "prx/libkernel/Apr/include/AmmPool.hpp"
#include "prx/libkernel/include/Api.hpp"
#include <algorithm>
#include <array>
#include <atomic>
#include <chrono>
#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <exception>
#include <iostream>
#include <random>
#include <span>
#include <stdexcept>
#include <string>
#include <thread>
#include <utility>
#include <vector>

namespace {

namespace GuestMemory = AgcDriver::GuestMemory;
using Clock = std::chrono::steady_clock;

constexpr std::uint64_t Page = AmmPool::PageBytes;
constexpr std::uint64_t PoolPages = 64;
constexpr std::uint64_t BlockPages = 4;
constexpr int QueryRounds = 300;
constexpr int ReadRounds = 20;

void Require(bool condition, const std::string& message) {
    if (!condition) throw std::runtime_error("split mapping reads: " + message);
}

class Commands {
public:
    Commands() {
        Require(sceAmprCommandBufferConstructor(&buffer) == 0 && sceAmprAprCommandBufferConstructor(&buffer, &gatherState, &scatterState) == 0, "a command buffer was not constructed");
        Require(sceAmprCommandBufferSetBuffer(&buffer, memory.data(), static_cast<std::uint32_t>(memory.size())) == 0, "a command buffer took no memory");
    }

    void Reserve(std::uint64_t address, std::uint64_t pages) { Recorded(sceAmprAmmCommandBufferMapAsPrt(&buffer, address, pages * Page)); }
    void Allocate(std::uint64_t address, std::uint64_t pages) { Recorded(sceAmprAmmCommandBufferAllocatePaForPrt(&buffer, address, pages * Page, 0, 0x33)); }
    void Release(std::uint64_t address, std::uint64_t pages) { Recorded(sceAmprAmmCommandBufferUnmapToPrt(&buffer, address, pages * Page)); }

    void Run() {
        std::uint32_t id = 0;
        Require(sceAmprAmmSubmitCommandBuffer3(memory.data(), sceAmprCommandBufferGetCurrentOffset(&buffer), 0, &id) == 0 && sceAmprAmmWaitCommandBufferCompletion(id) == 0, "a command buffer did not run");
    }

private:
    static void Recorded(int result) { Require(result == 0, "a command was not recorded"); }

    alignas(8) std::array<std::uint8_t, 4096> memory{};
    Apr::CommandBufferObject buffer{};
    std::uint64_t gatherState = 0;
    std::uint64_t scatterState = 0;
};

std::uint64_t ReservedRegion(std::uint64_t pages) {
    std::uint64_t start = 0;
    std::uint64_t end = 0;
    std::uint64_t multimapStart = 0;
    std::uint64_t multimapEnd = 0;
    Require(sceAmprAmmGetVirtualAddressRanges(&start, &end, &multimapStart, &multimapEnd) == 0, "the address range is unknown");
    std::int64_t direct = -1;
    Require(sceAmprAmmGiveDirectMemory(0, static_cast<std::int64_t>(sceKernelGetDirectMemorySize()), PoolPages * Page, Page, 1, &direct) == 0 && direct >= 0, "the pool got no memory");
    const auto address = start + 0x400000;
    Commands commands;
    commands.Reserve(address, pages);
    commands.Run();
    return address;
}

template <typename TRecord>
void Run(const TRecord& record) {
    Commands commands;
    record(commands);
    commands.Run();
}

template <typename TChange, typename TLook>
Clock::duration Beside(const TChange& change, const TLook& look) {
    std::atomic<int> ready{0};
    std::atomic<bool> changing{true};
    std::exception_ptr failure;
    Clock::duration time{};
    std::thread changes([&] {
        ++ready;
        while (ready != 2) std::this_thread::yield();
        const auto start = Clock::now();
        try {
            change();
        } catch (...) {
            failure = std::current_exception();
        }
        time = Clock::now() - start;
        changing = false;
    });
    ++ready;
    while (ready != 2) std::this_thread::yield();
    look(changing);
    changes.join();
    if (failure) std::rethrow_exception(failure);
    return time;
}

bool Whole(std::uint64_t address, std::uint64_t pages) {
    const auto ranges = GuestMemory::CommittedRanges(address, pages * Page);
    return ranges.size() == 1 && ranges.front() == std::pair{address, address + pages * Page};
}

void NeighboursStayKnown(std::uint64_t region) {
    const auto last = region + (PoolPages - BlockPages) * Page;
    std::minstd_rand random(1);
    Clock::duration change{1};
    int missing = 0;
    int kept = 0;
    for (int round = 0; round < QueryRounds; ++round) {
        Run([&](Commands& commands) { commands.Allocate(region, PoolPages); });
        const auto at = Clock::duration(static_cast<Clock::rep>(random()) % change.count());
        change = Beside([&] { Run([&](Commands& commands) { commands.Release(region, BlockPages); }); }, [&](const std::atomic<bool>&) {
            for (const auto end = Clock::now() + at; Clock::now() < end;) {}
            if (!Whole(last, BlockPages)) ++missing;
        });
        if (!Whole(last, BlockPages)) ++kept;
        Run([&](Commands& commands) { commands.Release(region + BlockPages * Page, PoolPages - BlockPages); });
    }
    Require(missing == 0 && kept == 0, "pages beside a released block were missing " + std::to_string(missing) + " times during and " + std::to_string(kept) + " times after " + std::to_string(QueryRounds) + " changes");
}

void NeighboursKeepTheirBytes(std::uint64_t region) {
    const auto last = region + (PoolPages - BlockPages) * Page;
    std::vector<std::uint64_t> expected(BlockPages * Page / sizeof(std::uint64_t));
    std::vector<std::uint64_t> other(expected.size());
    std::vector<std::uint64_t> read(expected.size());
    std::uint64_t reads = 0;
    std::uint64_t wrong = 0;
    std::uint64_t wrongChecked = 0;
    std::uint64_t passed = 0;
    for (int round = 0; round < ReadRounds; ++round) {
        Run([&](Commands& commands) { commands.Allocate(region, PoolPages); });
        for (std::size_t index = 0; index < expected.size(); ++index) expected[index] = (static_cast<std::uint64_t>(round) + 1) << 32u | index;
        other = expected;
        other[Page / sizeof(std::uint64_t) - 1] = 0;
        std::copy(expected.begin(), expected.end(), reinterpret_cast<std::uint64_t*>(last));
        Beside([&] {
            for (auto block = region; block < last; block += BlockPages * Page) Run([&](Commands& commands) { commands.Release(block, BlockPages); });
        }, [&](const std::atomic<bool>& changing) {
            do {
                GuestMemory::ReadCommitted(last, std::as_writable_bytes(std::span(read)));
                if (read != expected) ++wrong;
                GuestMemory::ReadCommittedCheckedUnsynced(last, std::as_writable_bytes(std::span(read)));
                if (read != expected) ++wrongChecked;
                if (GuestMemory::EqualsCommitted(last, std::as_bytes(std::span(other)))) ++passed;
                ++reads;
            } while (changing);
        });
        Run([&](Commands& commands) { commands.Release(last, BlockPages); });
    }
    std::printf("%llu reads beside %llu changes\n", static_cast<unsigned long long>(reads), static_cast<unsigned long long>(ReadRounds * (PoolPages / BlockPages - 1)));
    Require(reads >= ReadRounds, "only " + std::to_string(reads) + " reads in " + std::to_string(ReadRounds) + " rounds");
    Require(wrong == 0 && wrongChecked == 0 && passed == 0, std::to_string(wrong) + " of " + std::to_string(reads) + " reads and " + std::to_string(wrongChecked) + " checked reads beside a change got other bytes, " + std::to_string(passed) + " compares passed other bytes as equal");
}

}

int main() {
    try {
        const auto region = ReservedRegion(PoolPages);
        NeighboursStayKnown(region);
        NeighboursKeepTheirBytes(region);
        std::puts("split mapping read tests passed");
        return 0;
    } catch (const std::exception& error) {
        std::cerr << error.what() << '\n';
        return 1;
    }
}
