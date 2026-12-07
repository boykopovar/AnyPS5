#include "prx/libSceAgcDriver/Graphics/include/GuestBufferMemory.hpp"
#include "prx/libSceAgcDriver/Execution/include/GuestMemory.hpp"
#include "prx/libc/include/GuestAllocations.hpp"
#include "prx/libc/include/GuestArena.hpp"
#include "prx/libc/include/GuestWriteWatch.hpp"
#include "VulkanTestDevice.hpp"
#include <algorithm>
#include <atomic>
#include <chrono>
#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <thread>
#include <vector>

namespace {

using namespace AgcDriver::Graphics;
namespace Memory = AgcDriver::GuestMemory;
constexpr std::size_t BlockBytes = std::size_t{32} << 20u;
constexpr std::size_t Granule = 65536;
constexpr std::size_t Page = 4096;
constexpr std::size_t Pages = BlockBytes / Page;
constexpr std::size_t Middle = 2048;
constexpr std::size_t StoreBytes = 65536;
constexpr std::size_t ImportsWanted = 64;
constexpr auto Deadline = std::chrono::seconds(45);

struct Counter {
    std::uint8_t* base = nullptr;
    std::vector<std::uint8_t> last = std::vector<std::uint8_t>(Pages, 0);
    std::uint64_t passes = 0;
    std::uint64_t lost = 0;
    std::uint64_t lostMiddle = 0;
    std::uint64_t lostToPrevious = 0;
    std::vector<std::uint8_t> previous = std::vector<std::uint8_t>(Pages, 0);

    void Pass() {
        for (std::size_t first = 0; first < Pages; first += StoreBytes / Page) {
            GuestArena::HostWrite write(base + first * Page, StoreBytes);
            Require(write.Open(), "the host store over the private block was refused");
            for (std::size_t page = first; page < first + StoreBytes / Page; ++page) {
                volatile std::uint8_t* bytes = base + page * Page;
                const std::uint8_t seen = bytes[0];
                if (seen != last[page]) {
                    ++lost;
                    if (seen == previous[page]) ++lostToPrevious;
                }
                if (bytes[Middle] != last[page]) ++lostMiddle;
                const auto next = static_cast<std::uint8_t>(last[page] % 255u + 1u);
                bytes[0] = next;
                bytes[Middle] = next;
                previous[page] = last[page];
                last[page] = next;
            }
        }
        ++passes;
    }
};

std::uint64_t Deferred() {
    std::uint64_t total = 0;
    for (const auto& requested : HostImportCounters().requesters) total += requested.deferredByHostStores;
    return total;
}

int Run() {
    setbuf(stdout, nullptr);
    setbuf(stderr, nullptr);
    const auto device = OpenVulkanTestDevice();
    if (!device) return VulkanTestSkipped;
    auto context = device->graphicsContext();
    if (context.hostImportAlignment == 0 || !context.hostPointerImport) {
        std::puts("host-pointer imports are unavailable on this device");
        return VulkanTestSkipped;
    }
    std::atomic<bool> finished{false};
    std::thread watchdog([&] {
        const auto until = std::chrono::steady_clock::now() + Deadline + std::chrono::seconds(30);
        while (!finished.load(std::memory_order_acquire)) {
            if (std::chrono::steady_clock::now() > until) {
                std::fputs("a host store and a host-pointer import of the same block did not finish: lock-order deadlock\n", stderr);
                std::_Exit(1);
            }
            std::this_thread::sleep_for(std::chrono::milliseconds(50));
        }
    });
    struct Join {
        std::atomic<bool>& finished;
        std::thread& thread;
        ~Join() {
            finished.store(true, std::memory_order_release);
            thread.join();
        }
    } join{finished, watchdog};
    auto* raw = GuestArena::GuestArenaAllocate_nid_postfix(BlockBytes, Granule);
    Require(raw != nullptr, "guest arena allocation failed");
    GuestArena::GuestArenaCommit_nid_postfix(raw, BlockBytes, 0x04, Granule);
    std::memset(raw, 0, BlockBytes);
    GuestWriteWatch::GuestWriteWatchRegister_nid_postfix(raw, BlockBytes);
    GuestAllocations::Mutation().Add(raw, BlockBytes, true, true, true);
    const auto base = reinterpret_cast<std::uint64_t>(raw);
    Counter counter;
    counter.base = static_cast<std::uint8_t*>(raw);
    counter.Pass();
    const auto* warm = HostImportFor(context, base, 16);
    Require(warm != nullptr, "the block could not be imported before the race");
    Require(warm->base <= base && warm->base + warm->bytes >= base + BlockBytes, "the import does not cover the whole 32 MiB block");
    ClearHostImports(context.device);
    const auto deferredBefore = Deferred();
    const auto settledBefore = HostImportsSettled();
    std::atomic<bool> stop{false};
    std::thread writer([&] {
        while (!stop.load(std::memory_order_acquire)) counter.Pass();
    });
    std::size_t made = 0;
    std::size_t refused = 0;
    const auto start = std::chrono::steady_clock::now();
    while (made < ImportsWanted && std::chrono::steady_clock::now() - start < Deadline) {
        if (HostImportFor(context, base, 16) == nullptr) {
            ++refused;
            std::this_thread::yield();
            continue;
        }
        ++made;
        ClearHostImports(context.device);
    }
    stop.store(true, std::memory_order_release);
    writer.join();
    counter.Pass();
    const auto deferred = Deferred() - deferredBefore;
    const auto settled = HostImportsSettled() - settledBefore;
    std::printf("%zu imports of the 32 MiB block made and %zu refused while %llu store passes ran; %llu deferred by open host stores, %llu settled; byte 0 lost %llu times (%llu back to the value before), byte %zu lost %llu times\n", made, refused, static_cast<unsigned long long>(counter.passes), static_cast<unsigned long long>(deferred), static_cast<unsigned long long>(settled), static_cast<unsigned long long>(counter.lost), static_cast<unsigned long long>(counter.lostToPrevious), Middle, static_cast<unsigned long long>(counter.lostMiddle));
    Require(counter.lostMiddle == 0, "a host store away from byte 0 of its page was lost");
    Require(counter.lost == 0, "a host store to byte 0 of a page was lost to a host-pointer import of the same block");
    Require(made == ImportsWanted, "the block was imported too rarely while the host stores ran");
#ifdef _WIN32
    Require(deferred != 0, "no import was deferred while a host store was open over the block");
#endif
    std::puts("host stores raced against host-pointer imports of the same block lost nothing");
    return 0;
}

}

int main() {
    try {
        return Run();
    } catch (const std::exception& error) {
        std::fprintf(stderr, "%s\n", error.what());
        return 1;
    }
}
