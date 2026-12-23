#include "prx/libSceAgcDriver/Execution/include/Driver.hpp"
#include "prx/libSceAgcDriver/Execution/include/Driver/Driver.hpp"
#include "prx/libSceAgcDriver/Execution/include/GuestMemory.hpp"
#include "prx/libSceAgcDriver/Execution/include/Presentation.hpp"
#include "prx/libSceAgcDriver/Execution/include/VulkanDevice.hpp"
#include "prx/libSceAgcDriver/Graphics/include/GuestBufferMemory.hpp"
#include "prx/libSceAgcDriver/Graphics/include/MapImportGate.hpp"
#include "prx/libSceAgcDriver/Graphics/include/RuntimeSwitches.hpp"
#include "prx/libc/include/GuestAllocations.hpp"
#include "VulkanTestDevice.hpp"
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#include <array>
#include <atomic>
#include <chrono>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <exception>
#include <iostream>
#include <memory>
#include <stdexcept>
#include <mutex>
#include <string>
#include <string_view>
#include <span>
#include <thread>
#include <vector>

namespace AgcDriver::DriverDetail {

struct DriverTestAccess {
    static std::shared_ptr<VulkanDevice> Device() {
        Driver::Get().WaitForPipelineJournal();
        return Driver::Get().device.Load();
    }
};

}

namespace {

using AgcDriver::DriverDetail::Driver;
using AgcDriver::DriverDetail::DriverTestAccess;
using AgcDriver::Graphics::ImportRequester;
using AgcDriver::Graphics::Require;

constexpr std::size_t BlockBytes = 65536;
constexpr std::size_t MappingBytes = 4 * BlockBytes;
constexpr auto HookLimit = std::chrono::seconds(3);

alignas(256) constexpr std::array<std::uint32_t, 1> EndProgram{0xbf810000u};

std::atomic<bool> hookArmed{false};
std::atomic<bool> hookEntered{false};
std::atomic<bool> hookRelease{false};
std::atomic<bool> hookTimedOut{false};
std::atomic<DWORD> hookThread{0};

void HoldImport() {
    if (!hookArmed.exchange(false)) return;
    hookThread = GetCurrentThreadId();
    hookEntered = true;
    const auto deadline = std::chrono::steady_clock::now() + HookLimit;
    while (!hookRelease) {
        if (std::chrono::steady_clock::now() >= deadline) {
            hookTimedOut = true;
            return;
        }
        std::this_thread::sleep_for(std::chrono::milliseconds(1));
    }
}

void ArmHook() {
    hookEntered = false;
    hookRelease = false;
    hookTimedOut = false;
    hookThread = 0;
    hookArmed = true;
}

bool WaitForHook() {
    const auto deadline = std::chrono::steady_clock::now() + HookLimit;
    while (!hookEntered && std::chrono::steady_clock::now() < deadline) std::this_thread::sleep_for(std::chrono::milliseconds(1));
    return hookEntered;
}

class Memory {
public:
    explicit Memory(std::size_t bytes) {
        allocation = static_cast<std::uint8_t*>(VirtualAlloc(nullptr, 2 * bytes, MEM_RESERVE | MEM_COMMIT, PAGE_READWRITE));
        Require(allocation != nullptr, "GPU mapping on the map import thread: cannot allocate guest memory");
        const auto address = reinterpret_cast<std::uintptr_t>(allocation);
        base = allocation + ((address + bytes - 1) / bytes * bytes - address);
        std::memset(base, 0, bytes);
    }
    ~Memory() { VirtualFree(allocation, 0, MEM_RELEASE); }
    Memory(const Memory&) = delete;
    Memory& operator=(const Memory&) = delete;
    std::uint8_t* At(std::size_t offset) const { return base + offset; }

private:
    std::uint8_t* allocation = nullptr;
    std::uint8_t* base = nullptr;
};

struct Slot {
    std::uint8_t* base;
    std::uint8_t* At(std::size_t offset) const { return base + offset; }
};

std::uint64_t AddressOf(const void* pointer) {
    return static_cast<std::uint64_t>(reinterpret_cast<std::uintptr_t>(pointer));
}

void Register(void* pointer, std::size_t bytes) {
    GuestAllocations::Mutation().Add(pointer, bytes, true, true, true);
}

void Map(void* pointer, std::size_t bytes) {
    GuestAllocations::Mutation mutation;
    mutation.Add(pointer, bytes, true, true, true);
    mutation.NoteGpuMapping(pointer, bytes);
}

void Unmap(void* pointer) {
    GuestAllocations::Mutation().Remove(pointer);
}

bool Imported(VkDevice device, const void* pointer, std::size_t bytes) {
    AgcDriver::Graphics::Context probe{};
    probe.device = device;
    probe.hostImportAlignment = 1;
    return AgcDriver::Graphics::HostImportCovers(probe, AddressOf(pointer), bytes);
}

AgcDriver::Graphics::HostImportRequesterCounts Made(ImportRequester requester) {
    return AgcDriver::Graphics::HostImportCounters().requesters[static_cast<std::size_t>(requester)];
}

void Dispatch() {
    std::vector<std::uint32_t> words;
    const auto registers = [&](std::uint32_t first, std::span<const std::uint32_t> values) {
        words.push_back(0xc0007600u | (static_cast<std::uint32_t>(values.size()) << 16u));
        words.push_back(first);
        words.insert(words.end(), values.begin(), values.end());
    };
    const std::array<std::uint32_t, 3> shape{1, 1, 1};
    registers(0x207, shape);
    const auto address = AddressOf(EndProgram.data());
    const std::array<std::uint32_t, 2> program{static_cast<std::uint32_t>(address >> 8u), static_cast<std::uint32_t>(address >> 40u)};
    registers(0x20c, program);
    const std::array<std::uint32_t, 1> layout{0};
    registers(0x213, layout);
    words.insert(words.end(), {0xc0031500u, 1, 1, 1, 0x41u});
    Packet packet{words.data(), static_cast<std::uint32_t>(words.size()), 0, {}};
    AgcDriver::Submit(&packet, 0);
    AgcDriverWaitIdle_nid_postfix();
}

bool Fill(AgcDriver::VulkanDevice& device, const void* pointer, std::size_t bytes) {
    std::lock_guard lock(AgcDriver::GuestMemory::GpuMutex());
    const std::array<std::uint32_t, 4> pattern{1u, 2u, 3u, 4u};
    const bool filled = device.FillBuffer(AddressOf(pointer), bytes, pattern);
    device.WaitIdle();
    return filled;
}

void Queued(AgcDriver::VulkanDevice& device) {
    Memory memory(MappingBytes);
    const auto handle = device.Device();
    const auto mapBefore = Made(ImportRequester::Map).made;
    const auto countsBefore = Driver::MapImportCounters();
    ArmHook();
    Map(memory.At(0), MappingBytes);
    const bool entered = WaitForHook();
    const bool madeBeforeRelease = Made(ImportRequester::Map).made != mapBefore || Imported(handle, memory.At(0), MappingBytes);
    hookRelease = true;
    Driver::DrainMapImports();
    Require(entered, "GPU mapping on the map import thread: the import never started");
    Require(!hookTimedOut, "GPU mapping on the map import thread: the mapping call waited for the import instead of returning before it");
    Require(!madeBeforeRelease, "GPU mapping on the map import thread: the import was made before the mapping call returned");
    Require(hookThread != GetCurrentThreadId(), "GPU mapping on the map import thread: the import ran on the mapping thread");
    const auto counts = Driver::MapImportCounters();
    Require(counts.queued == countsBefore.queued + 1 && counts.imported == countsBefore.imported + 1, "GPU mapping on the map import thread: the worker did not count one queued and one imported mapping");
    Require(Made(ImportRequester::Map).made == mapBefore + 1, "GPU mapping on the map import thread: the worker made no map import");
    Require(Imported(handle, memory.At(0), MappingBytes), "GPU mapping on the map import thread: the mapping is not imported after the drain");
    const auto access = Made(ImportRequester::Access).made;
    const auto join = Made(ImportRequester::Join).made;
    Require(Fill(device, memory.At(0), BlockBytes), "GPU mapping on the map import thread: the first use failed");
    Require(Made(ImportRequester::Access).made == access && Made(ImportRequester::Join).made == join, "GPU mapping on the map import thread: the first use made an import of its own instead of using the one made at the mapping");
    Unmap(memory.At(0));
}

void Retire(AgcDriver::VulkanDevice& device) {
    const auto handle = device.Device();
    Memory pool(16 * MappingBytes);
    const auto slot = [&](std::size_t index) { return pool.At(2 * index * MappingBytes); };
    {
        const Slot memory{slot(0)};
        ArmHook();
        Map(memory.At(0), MappingBytes);
        Require(WaitForHook(), "unmap during the background import: the import never started");
        std::atomic<bool> unmapped{false};
        std::thread unmapping([&] {
            Unmap(memory.At(0));
            unmapped = true;
        });
        std::this_thread::sleep_for(std::chrono::milliseconds(100));
        const bool early = unmapped;
        hookRelease = true;
        unmapping.join();
        Driver::DrainMapImports();
        Require(!hookTimedOut, "unmap during the background import: the import was held past its limit");
        Require(!early, "unmap during the background import: the unmap finished while the import still held the range");
        Require(!Imported(handle, memory.At(0), MappingBytes), "unmap during the background import: the import outlived the unmap");
    }
    {
        const Slot memory{slot(1)};
        Map(memory.At(0), MappingBytes);
        Driver::DrainMapImports();
        Require(Imported(handle, memory.At(0), MappingBytes), "protect after the background import: the mapping was not imported");
        GuestAllocations::Mutation().Protect(memory.At(0), MappingBytes, true, false, true, [] {});
        Require(!Imported(handle, memory.At(0), MappingBytes), "protect after the background import: the import outlived the protect");
        Unmap(memory.At(0));
    }
    {
        const Slot memory{slot(2)};
        Map(memory.At(0), MappingBytes);
        Driver::DrainMapImports();
        Require(Imported(handle, memory.At(0), MappingBytes), "unmap after the background import: the mapping was not imported");
        Unmap(memory.At(0));
        Require(!Imported(handle, memory.At(0), MappingBytes), "unmap after the background import: the import outlived the unmap");
    }
    {
        const Slot held{slot(3)};
        const Slot gone{slot(4)};
        const auto heldStripes = AgcDriver::Graphics::MapImportGate::StripesOf(AddressOf(held.At(0)), AddressOf(held.At(MappingBytes)));
        Require((heldStripes & AgcDriver::Graphics::MapImportGate::StripesOf(AddressOf(gone.At(0)), AddressOf(gone.At(MappingBytes)))).none(), "queued mapping unmapped before its import: the two mappings share an import stripe");
        const auto importedBefore = Driver::MapImportCounters().imported;
        const auto mapBefore = Made(ImportRequester::Map).made;
        const auto skippedBefore = Driver::MapImportCounters().skipped;
        ArmHook();
        Map(held.At(0), MappingBytes);
        Require(WaitForHook(), "queued mapping unmapped before its import: the first import never started");
        Map(gone.At(0), MappingBytes);
        Unmap(gone.At(0));
        hookRelease = true;
        Driver::DrainMapImports();
        Require(!hookTimedOut, "queued mapping unmapped before its import: the first import was held past its limit");
        Require(!Imported(handle, gone.At(0), MappingBytes), "queued mapping unmapped before its import: the unmapped range was imported");
        Require(Made(ImportRequester::Map).made == mapBefore + 1, "queued mapping unmapped before its import: the worker made " + std::to_string(Made(ImportRequester::Map).made - mapBefore) + " map imports instead of one");
        const auto counts = Driver::MapImportCounters();
        Require(counts.skipped == skippedBefore + 1 && counts.imported == importedBefore + 1, "queued mapping unmapped before its import: the worker did not import the held entry and skip the unmapped one");
        Unmap(held.At(0));
    }
}

void Joined(AgcDriver::VulkanDevice& device) {
    const auto handle = device.Device();
    Memory memory(2 * MappingBytes);
    auto* first = memory.At(0);
    auto* second = memory.At(MappingBytes);
    Map(first, MappingBytes);
    Driver::DrainMapImports();
    Require(Imported(handle, first, MappingBytes), "adjacent GPU mappings: the first mapping was not imported");
    Dispatch();
    const auto lockedBefore = Driver::MapImportCounters().underLock;
    std::atomic<bool> held{false};
    std::atomic<bool> release{false};
    std::thread holder([&] {
        std::lock_guard lock(AgcDriver::GuestMemory::GpuMutex());
        held = true;
        while (!release) std::this_thread::sleep_for(std::chrono::milliseconds(1));
    });
    while (!held) std::this_thread::yield();
    const auto start = std::chrono::steady_clock::now();
    Map(second, MappingBytes);
    const auto waited = std::chrono::steady_clock::now() - start;
    std::this_thread::sleep_for(std::chrono::milliseconds(50));
    const bool importedUnderHolder = Imported(handle, first, 2 * MappingBytes);
    release = true;
    holder.join();
    Driver::DrainMapImports();
    Require(waited < std::chrono::seconds(2), "adjacent GPU mappings: the second mapping waited for the GPU lock");
    Require(!importedUnderHolder, "adjacent GPU mappings: the joined import was made while another thread held the GPU lock");
    Require(Imported(handle, first, 2 * MappingBytes), "adjacent GPU mappings: the two mappings are not covered by one import after the drain");
    Require(Driver::MapImportCounters().underLock == lockedBefore + 1, "adjacent GPU mappings: the joined import was not made under the GPU lock on the map import thread");
    const auto access = Made(ImportRequester::Access).made;
    const auto join = Made(ImportRequester::Join).made;
    Require(Fill(device, memory.At(MappingBytes - BlockBytes), 2 * BlockBytes), "adjacent GPU mappings: the use across the seam failed");
    Require(Made(ImportRequester::Join).made == join && Made(ImportRequester::Access).made == access, "adjacent GPU mappings: the use across the seam made an import instead of using the joined one");
    Unmap(second);
    Unmap(first);
}

void Superseded(AgcDriver::VulkanDevice& device) {
    const auto handle = device.Device();
    Memory pool(8 * MappingBytes);
    auto* held = pool.At(0);
    auto* waiting = pool.At(4 * MappingBytes);
    Memory used(MappingBytes);
    const auto mapBefore = Made(ImportRequester::Map).made;
    const auto countsBefore = Driver::MapImportCounters();
    ArmHook();
    Map(held, MappingBytes);
    Require(WaitForHook(), "mapping passed by a refresh: the first import never started");
    Map(waiting, MappingBytes);
    Register(used.At(0), MappingBytes);
    const bool filled = Fill(device, used.At(0), BlockBytes);
    hookRelease = true;
    Driver::DrainMapImports();
    Require(!hookTimedOut, "mapping passed by a refresh: the first import was held past its limit");
    Require(filled, "mapping passed by a refresh: the use that refreshes the imports failed");
    Require(Imported(handle, held, MappingBytes), "mapping passed by a refresh: the mapping whose import a refresh passed was not imported");
    Require(Imported(handle, waiting, MappingBytes), "mapping passed by a refresh: the queued mapping a refresh passed was not imported");
    Require(Made(ImportRequester::Map).made == mapBefore + 2, "mapping passed by a refresh: the worker made " + std::to_string(Made(ImportRequester::Map).made - mapBefore) + " map imports instead of two");
    const auto counts = Driver::MapImportCounters();
    Require(counts.imported == countsBefore.imported + 2 && counts.skipped == countsBefore.skipped, "mapping passed by a refresh: the worker did not import both entries");
    Unmap(used.At(0));
    Unmap(waiting);
    Unmap(held);
}

void Budget(AgcDriver::VulkanDevice& device) {
    const auto handle = device.Device();
    Memory memory(MappingBytes);
    const auto before = Made(ImportRequester::Map);
    const auto queuedBefore = Driver::MapImportCounters().queued;
    AgcDriver::Graphics::SetHostImportBudget(BlockBytes);
    Map(memory.At(0), MappingBytes);
    Driver::DrainMapImports();
    const auto after = Made(ImportRequester::Map);
    const bool imported = Imported(handle, memory.At(0), MappingBytes);
    AgcDriver::Graphics::SetHostImportBudget(0);
    Require(Driver::MapImportCounters().queued == queuedBefore + 1, "GPU mapping over the import budget: the mapping was not queued to the map import thread");
    Require(after.made == before.made && !imported, "GPU mapping over the import budget: the map import thread made the import");
    Require(after.refused == before.refused + 1, "GPU mapping over the import budget: the map import was not refused");
    const auto access = Made(ImportRequester::Access).made;
    Require(Fill(device, memory.At(0), BlockBytes), "GPU mapping over the import budget: the first use failed");
    Require(Made(ImportRequester::Access).made == access + 1, "GPU mapping over the import budget: the first use did not import the range");
    Unmap(memory.At(0));
}

void Shutdown() {
    Memory memory(4 * MappingBytes);
    auto* held = memory.At(0);
    auto* queued = memory.At(2 * MappingBytes);
    const auto before = Driver::MapImportCounters();
    ArmHook();
    Map(held, MappingBytes);
    Require(WaitForHook(), "shutdown with queued map imports: the first import never started");
    Map(queued, MappingBytes);
    std::atomic<bool> stopped{false};
    std::thread stopping([&] {
        try {
            AgcDriverShutdown_nid_postfix();
        } catch (...) {
        }
        stopped = true;
    });
    std::this_thread::sleep_for(std::chrono::milliseconds(50));
    const bool early = stopped;
    hookRelease = true;
    const auto deadline = std::chrono::steady_clock::now() + std::chrono::seconds(10);
    while (!stopped && std::chrono::steady_clock::now() < deadline) std::this_thread::sleep_for(std::chrono::milliseconds(1));
    const bool done = stopped;
    stopping.join();
    Require(done, "shutdown with queued map imports: the shutdown did not finish after the held import was released");
    Require(!hookTimedOut, "shutdown with queued map imports: the held import was held past its limit");
    Require(!early, "shutdown with queued map imports: the shutdown finished while the map import thread was still importing");
    const auto stoppedCounts = Driver::MapImportCounters();
    Require(stoppedCounts.queued == before.queued + 2 && stoppedCounts.skipped >= before.skipped + 1, "shutdown with queued map imports: the queued entry was not dropped at the shutdown");
    auto* late = memory.At(MappingBytes);
    const auto start = std::chrono::steady_clock::now();
    Map(late, MappingBytes);
    Driver::DrainMapImports();
    Require(std::chrono::steady_clock::now() - start < std::chrono::seconds(2), "shutdown with queued map imports: a mapping after the shutdown waited");
    Require(Driver::MapImportCounters().queued == stoppedCounts.queued, "shutdown with queued map imports: a mapping after the shutdown was queued");
    Unmap(late);
    Unmap(queued);
    Unmap(held);
}


void Released(std::shared_ptr<AgcDriver::VulkanDevice>& device) {
    Memory memory(MappingBytes);
    const std::weak_ptr<AgcDriver::VulkanDevice> released = device;
    device.reset();
    ArmHook();
    Map(memory.At(0), MappingBytes);
    Require(WaitForHook(), "window release during a map import: the import never started");
    std::atomic<bool> done{false};
    bool alive = true;
    std::thread releasing([&] {
        AgcDriverReleaseWindow_nid_postfix(nullptr);
        alive = !released.expired();
        done = true;
    });
    std::this_thread::sleep_for(std::chrono::milliseconds(200));
    const bool early = done;
    hookRelease = true;
    releasing.join();
    Driver::DrainMapImports();
    Require(!hookTimedOut, "window release during a map import: the import was held past its limit");
    Require(!early, "window release during a map import: the release returned while the map import thread still held the device");
    Require(!alive, "window release during a map import: the device outlived the release");
    Unmap(memory.At(0));
}

using AgcDriver::Graphics::PreparedJoinCounters;

constexpr std::uint64_t DefaultImportWindow = 8ull << 20u;

class Seam {
public:
    Seam(AgcDriver::VulkanDevice& device, const char* what) : memory(4 * MappingBytes), handle(device.Device()), name(what) {
        AgcDriver::Graphics::SetHostImportWindow(BlockBytes);
        Map(First(), MappingBytes);
        Map(Second(), MappingBytes);
        Driver::DrainMapImports();
        Require(Imported(handle, First(), MappingBytes) && Imported(handle, Second(), MappingBytes), std::string(name) + ": the two mappings were not imported at their mapping");
        Require(!Imported(handle, First(), 2 * MappingBytes), std::string(name) + ": the two mappings were joined at their mapping");
    }
    ~Seam() {
        if (!secondGone) Unmap(Second());
        Unmap(First());
        AgcDriver::Graphics::SetHostImportWindow(DefaultImportWindow);
    }
    Seam(const Seam&) = delete;
    Seam& operator=(const Seam&) = delete;
    std::uint8_t* First() const { return memory.At(0); }
    std::uint8_t* Second() const { return memory.At(MappingBytes); }
    std::uint8_t* Across() const { return memory.At(MappingBytes - BlockBytes); }
    bool Joined() const { return Imported(handle, First(), 2 * MappingBytes); }
    void SecondGone() { secondGone = true; }

private:
    Memory memory;
    VkDevice handle;
    const char* name;
    bool secondGone = false;
};

bool FillHeld(AgcDriver::VulkanDevice& device, const void* pointer, std::size_t bytes) {
    const std::array<std::uint32_t, 4> pattern{1u, 2u, 3u, 4u};
    return device.FillBuffer(AddressOf(pointer), bytes, pattern);
}

template<typename Condition>
bool WaitFor(Condition condition) {
    const auto deadline = std::chrono::steady_clock::now() + HookLimit;
    while (!condition()) {
        if (std::chrono::steady_clock::now() >= deadline) return false;
        std::this_thread::sleep_for(std::chrono::milliseconds(1));
    }
    return true;
}

void Prepared(AgcDriver::VulkanDevice& device) {
    Seam seam(device, "join prepared on the map import thread");
    Dispatch();
    const auto before = PreparedJoinCounters();
    const auto joinBefore = Made(ImportRequester::Join).made;
    const auto liveBefore = AgcDriver::Graphics::HostImportCounters().live;
    bool firstUse = true;
    bool preparedUnderLock = false;
    std::uint64_t publishedUnderLock = 0;
    {
        std::lock_guard lock(AgcDriver::GuestMemory::GpuMutex());
        firstUse = FillHeld(device, seam.Across(), 2 * BlockBytes);
        preparedUnderLock = WaitFor([&] { return PreparedJoinCounters().prepared == before.prepared + 1; });
        publishedUnderLock = PreparedJoinCounters().published;
    }
    Driver::DrainMapImports();
    const auto after = PreparedJoinCounters();
    Require(!firstUse, "join prepared on the map import thread: the first use across the seam joined the imports under the GPU lock");
    Require(after.requested == before.requested + 1 && after.inPlace == before.inPlace, "join prepared on the map import thread: the first use did not hand the join to the map import thread");
    Require(preparedUnderLock, "join prepared on the map import thread: the join was not prepared while another thread held the GPU lock");
    Require(publishedUnderLock == before.published, "join prepared on the map import thread: the join was published while another thread held the GPU lock");
    Require(after.published == before.published + 1 && after.dropped == before.dropped && after.declined == before.declined, "join prepared on the map import thread: the prepared join was not published");
    Require(seam.Joined(), "join prepared on the map import thread: one import does not cover both mappings after the publish");
    Require(AgcDriver::Graphics::HostImportCounters().live == liveBefore - 1, "join prepared on the map import thread: the publish did not retire the two imports it replaced");
    Require(Made(ImportRequester::Join).made == joinBefore + 1, "join prepared on the map import thread: the publish did not count one join");
    Require(Fill(device, seam.Across(), 2 * BlockBytes), "join prepared on the map import thread: the use after the publish failed");
    const auto used = PreparedJoinCounters();
    Require(Made(ImportRequester::Join).made == joinBefore + 1 && used.inPlace == before.inPlace && used.requested == after.requested, "join prepared on the map import thread: the use after the publish made a join on the GPU lock");
}

void PreparedDropped(AgcDriver::VulkanDevice& device, bool protect) {
    const char* name = protect ? "protect during a prepared join" : "unmap during a prepared join";
    Seam seam(device, name);
    Dispatch();
    const auto before = PreparedJoinCounters();
    std::atomic<bool> changed{false};
    std::thread changing;
    bool firstUse = true;
    bool prepared = false;
    bool droppedUnderLock = false;
    {
        std::lock_guard lock(AgcDriver::GuestMemory::GpuMutex());
        firstUse = FillHeld(device, seam.Across(), 2 * BlockBytes);
        prepared = WaitFor([&] { return PreparedJoinCounters().prepared == before.prepared + 1; });
        changing = std::thread([&] {
            if (protect) GuestAllocations::Mutation().Protect(seam.Second(), MappingBytes, true, false, true, [] {});
            else Unmap(seam.Second());
            changed = true;
        });
        droppedUnderLock = WaitFor([&] { return PreparedJoinCounters().dropped == before.dropped + 1; });
    }
    changing.join();
    if (!protect) seam.SecondGone();
    Driver::DrainMapImports();
    const auto after = PreparedJoinCounters();
    Require(!firstUse, std::string(name) + ": the first use across the seam joined the imports under the GPU lock");
    Require(prepared, std::string(name) + ": the join was not prepared");
    Require(droppedUnderLock, std::string(name) + ": the prepared join was not dropped before the change took the GPU lock");
    Require(changed, std::string(name) + ": the change did not finish");
    Require(after.dropped == before.dropped + 1 && after.published == before.published, std::string(name) + ": the prepared join was published after the change");
    Require(!seam.Joined(), std::string(name) + ": a joined import covers the changed mapping");
}

void PreparedBudget(AgcDriver::VulkanDevice& device) {
    Seam seam(device, "join over the import budget");
    Memory other(MappingBytes);
    Dispatch();
    AgcDriver::Graphics::Context probe{};
    probe.device = device.Device();
    probe.hostImportAlignment = 1;
    constexpr std::uint64_t Large = 1ull << 40u;
    const auto pinned = [&] {
        AgcDriver::Graphics::SetHostImportBudget(Large);
        return Large - AgcDriver::Graphics::HostImportBudgetRemaining(probe);
    };
    const auto tried = [] {
        const auto join = Made(ImportRequester::Join);
        return join.made + join.refused;
    };
    AgcDriver::Graphics::SetHostImportBudget(pinned() + MappingBytes);
    const auto before = PreparedJoinCounters();
    const auto triedBefore = tried();
    bool firstUse = false;
    {
        std::lock_guard lock(AgcDriver::GuestMemory::GpuMutex());
        firstUse = FillHeld(device, seam.Across(), 2 * BlockBytes);
    }
    const auto full = PreparedJoinCounters();
    const bool joinedFull = seam.Joined();
    Require(full.requested == before.requested, "join over the import budget: a first use with no budget room handed the join to the map import thread");
    Require(tried() == triedBefore + 1, "join over the import budget: a first use with no budget room did not try the join on the GPU lock");
    Require(joinedFull == firstUse && full.inPlace == before.inPlace + (joinedFull ? 1 : 0), "join over the import budget: the join tried on the GPU lock does not serve the first use");
    if (joinedFull) {
        AgcDriver::Graphics::SetHostImportBudget(0);
        return;
    }
    AgcDriver::Graphics::SetHostImportBudget(Large);
    ArmHook();
    Map(other.At(0), MappingBytes);
    Require(WaitForHook(), "join over the import budget: the held map import never started");
    bool queuedUse = true;
    {
        std::lock_guard lock(AgcDriver::GuestMemory::GpuMutex());
        queuedUse = FillHeld(device, seam.Across(), 2 * BlockBytes);
    }
    const auto queued = PreparedJoinCounters();
    AgcDriver::Graphics::SetHostImportBudget(pinned() + MappingBytes + MappingBytes / 2);
    hookRelease = true;
    Driver::DrainMapImports();
    const auto declined = PreparedJoinCounters();
    const auto triedDeclined = tried();
    const bool laterUse = Fill(device, seam.Across(), 2 * BlockBytes);
    const auto after = PreparedJoinCounters();
    const bool joined = seam.Joined();
    AgcDriver::Graphics::SetHostImportBudget(0);
    Unmap(other.At(0));
    Require(!hookTimedOut, "join over the import budget: the held map import was held past its limit");
    Require(!queuedUse && queued.requested == full.requested + 1, "join over the import budget: a first use with budget room did not hand the join to the map import thread");
    Require(declined.declined == queued.declined + 1 && declined.prepared == queued.prepared, "join over the import budget: the map import thread prepared a join the budget lost room for");
    Require(after.requested == declined.requested, "join over the import budget: the use after the decline handed the join to the map import thread again");
    Require(tried() == triedDeclined + 1, "join over the import budget: the use after the decline did not try the join on the GPU lock");
    Require(joined == laterUse && after.inPlace == declined.inPlace + (joined ? 1 : 0), "join over the import budget: the join tried after the decline does not serve the use");
}

void PreparedReserved(AgcDriver::VulkanDevice& device) {
    Seam seam(device, "import beside a prepared join");
    Memory other(MappingBytes);
    Register(other.At(0), MappingBytes);
    Dispatch();
    AgcDriver::Graphics::Context probe{};
    probe.device = device.Device();
    probe.hostImportAlignment = 1;
    constexpr std::uint64_t Large = 1ull << 40u;
    AgcDriver::Graphics::SetHostImportBudget(Large);
    const auto pinned = Large - AgcDriver::Graphics::HostImportBudgetRemaining(probe);
    AgcDriver::Graphics::SetHostImportBudget(pinned + 2 * MappingBytes);
    const auto before = PreparedJoinCounters();
    bool firstUse = true;
    bool prepared = false;
    std::uint64_t room = 0;
    {
        std::lock_guard lock(AgcDriver::GuestMemory::GpuMutex());
        firstUse = FillHeld(device, seam.Across(), 2 * BlockBytes);
        prepared = WaitFor([&] { return PreparedJoinCounters().prepared == before.prepared + 1; });
        static_cast<void>(FillHeld(device, other.At(0), BlockBytes));
        room = AgcDriver::Graphics::HostImportBudgetRemaining(probe);
    }
    Driver::DrainMapImports();
    AgcDriver::Graphics::SetHostImportBudget(0);
    Unmap(other.At(0));
    Require(!firstUse && prepared, "import beside a prepared join: the join was not prepared on the map import thread");
    Require(room >= 2 * MappingBytes, "import beside a prepared join: an import made while the join waited for the GPU lock used the budget the prepared join holds");
}

void JoinedInPlace(AgcDriver::VulkanDevice& device, const std::string& name) {
    Seam seam(device, name.c_str());
    const auto before = PreparedJoinCounters();
    const auto joinBefore = Made(ImportRequester::Join).made;
    Require(Fill(device, seam.Across(), 2 * BlockBytes), name + ": the first use across the seam failed");
    const auto after = PreparedJoinCounters();
    Require(after.requested == before.requested && after.prepared == before.prepared, name + ": the first use handed the join to the map import thread");
    Require(after.inPlace == before.inPlace + 1 && Made(ImportRequester::Join).made == joinBefore + 1 && seam.Joined(), name + ": the first use did not join the imports on the GPU lock");
}

void Synchronous(AgcDriver::VulkanDevice& device) {
    const auto handle = device.Device();
    Memory memory(MappingBytes);
    const auto mapBefore = Made(ImportRequester::Map).made;
    const auto queuedBefore = Driver::MapImportCounters().queued;
    Map(memory.At(0), MappingBytes);
    Require(Made(ImportRequester::Map).made == mapBefore + 1 && Imported(handle, memory.At(0), MappingBytes), "GPU mapping with APS5_NO_MAP_IMPORT_THREAD: the mapping was not imported when the mapping call returned");
    Require(Driver::MapImportCounters().queued == queuedBefore, "GPU mapping with APS5_NO_MAP_IMPORT_THREAD: the mapping was queued to the map import thread");
    Unmap(memory.At(0));
    JoinedInPlace(device, "join with APS5_NO_MAP_IMPORT_THREAD");
}

void Switched(AgcDriver::VulkanDevice& device) {
    using AgcDriver::Graphics::RuntimeSwitch;
    namespace RuntimeSwitches = AgcDriver::Graphics::RuntimeSwitches;
    const bool synchronous = !RuntimeSwitches::Set(RuntimeSwitch::NoMapImportThread);
    RuntimeSwitches::Assign(RuntimeSwitch::NoMapImportThread, synchronous);
    if (synchronous) JoinedInPlace(device, "join after APS5_AB set APS5_NO_MAP_IMPORT_THREAD");
    else Prepared(device);
}

}

int main(int argc, char** argv) {
    try {
        {
            const auto probe = OpenVulkanTestDevice();
            if (!probe) return VulkanTestSkipped;
        }
        struct ShutdownGuard {
            ~ShutdownGuard() {
                AgcDriver::Graphics::MapImportGate::SetUnlockedHookForTest(nullptr);
                try {
                    AgcDriverShutdown_nid_postfix();
                } catch (...) {
                }
            }
        } shutdown;
        auto device = DriverTestAccess::Device();
        Require(device != nullptr, "GPU mapping on the map import thread: the driver has no device");
        Memory adopt(MappingBytes);
        Register(adopt.At(0), MappingBytes);
        if (!Fill(*device, adopt.At(0), BlockBytes)) {
            std::puts("skipped, the device does not import guest memory");
            return VulkanTestSkipped;
        }
        AgcDriver::Graphics::MapImportGate::SetUnlockedHookForTest(&HoldImport);
        const std::string_view mode = argc > 1 ? argv[1] : "--queued";
        if (mode == "--queued") Queued(*device);
        else if (mode == "--retire") Retire(*device);
        else if (mode == "--joined") Joined(*device);
        else if (mode == "--superseded") Superseded(*device);
        else if (mode == "--budget") Budget(*device);
        else if (mode == "--synchronous") Synchronous(*device);
        else if (mode == "--switched") Switched(*device);
        else if (mode == "--prepared") Prepared(*device);
        else if (mode == "--prepared_unmap") PreparedDropped(*device, false);
        else if (mode == "--prepared_protect") PreparedDropped(*device, true);
        else if (mode == "--prepared_budget") PreparedBudget(*device);
        else if (mode == "--prepared_reserved") PreparedReserved(*device);
        else if (mode == "--shutdown") Shutdown();
        else if (mode == "--released") Released(device);
        else throw std::invalid_argument("unknown mode " + std::string(mode));
        Unmap(adopt.At(0));
        std::cout << "GPU mapping " << mode << " test passed\n";
        return 0;
    } catch (const std::exception& error) {
        std::cerr << error.what() << '\n';
        return 1;
    }
}
