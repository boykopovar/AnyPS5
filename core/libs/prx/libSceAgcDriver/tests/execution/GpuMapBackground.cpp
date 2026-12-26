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
#include <optional>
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
constexpr auto WaitLimit = std::chrono::seconds(3);

alignas(256) constexpr std::array<std::uint32_t, 1> EndProgram{0xbf810000u};

class Memory {
public:
    explicit Memory(std::size_t bytes) {
        allocation = static_cast<std::uint8_t*>(VirtualAlloc(nullptr, 2 * bytes, MEM_RESERVE | MEM_COMMIT, PAGE_READWRITE));
        Require(allocation != nullptr, "GPU mapping: cannot allocate guest memory");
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

void Mapped(AgcDriver::VulkanDevice& device, const Memory& memory) {
    const auto handle = device.Device();
    const auto mapBefore = Made(ImportRequester::Map).made;
    Map(memory.At(0), MappingBytes);
    Require(Made(ImportRequester::Map).made == mapBefore + 1 && Imported(handle, memory.At(0), MappingBytes), "GPU mapping: the mapping was not imported when the mapping call returned");
    const auto access = Made(ImportRequester::Access).made;
    const auto join = Made(ImportRequester::Join).made;
    Require(Fill(device, memory.At(0), BlockBytes), "GPU mapping: the first use failed");
    Require(Made(ImportRequester::Access).made == access && Made(ImportRequester::Join).made == join, "GPU mapping: the first use made an import of its own instead of using the one made at the mapping");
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
    AgcDriver::Graphics::MapImportGate::Stripes Stripes() const { return AgcDriver::Graphics::MapImportGate::StripesOf(AddressOf(First()), AddressOf(First()) + 2 * MappingBytes); }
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
    const auto deadline = std::chrono::steady_clock::now() + WaitLimit;
    while (!condition()) {
        if (std::chrono::steady_clock::now() >= deadline) return false;
        std::this_thread::sleep_for(std::chrono::milliseconds(1));
    }
    return true;
}

bool PreparationHeld() {
    return WaitFor([] { return AgcDriver::Graphics::MapImportGate::WaitingImportsForTest() == 1; });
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
    std::optional<AgcDriver::Graphics::MapImportGate::ImportHold> hold(std::in_place, seam.Stripes());
    bool queuedUse = true;
    {
        std::lock_guard lock(AgcDriver::GuestMemory::GpuMutex());
        queuedUse = FillHeld(device, seam.Across(), 2 * BlockBytes);
    }
    const auto queued = PreparedJoinCounters();
    const bool held = PreparationHeld();
    AgcDriver::Graphics::SetHostImportBudget(pinned() + MappingBytes + MappingBytes / 2);
    hold.reset();
    Driver::DrainMapImports();
    const auto declined = PreparedJoinCounters();
    const auto triedDeclined = tried();
    const bool laterUse = Fill(device, seam.Across(), 2 * BlockBytes);
    const auto after = PreparedJoinCounters();
    const bool joined = seam.Joined();
    AgcDriver::Graphics::SetHostImportBudget(0);
    Require(held, "join over the import budget: the preparation did not wait for the held import gate");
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

void Shutdown(AgcDriver::VulkanDevice& device) {
    Seam seam(device, "shutdown during a prepared join");
    Dispatch();
    std::optional<AgcDriver::Graphics::MapImportGate::ImportHold> hold(std::in_place, seam.Stripes());
    bool firstUse = true;
    {
        std::lock_guard lock(AgcDriver::GuestMemory::GpuMutex());
        firstUse = FillHeld(device, seam.Across(), 2 * BlockBytes);
    }
    const bool held = PreparationHeld();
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
    hold.reset();
    const auto deadline = std::chrono::steady_clock::now() + std::chrono::seconds(10);
    while (!stopped && std::chrono::steady_clock::now() < deadline) std::this_thread::sleep_for(std::chrono::milliseconds(1));
    const bool done = stopped;
    stopping.join();
    Require(!firstUse && held, "shutdown during a prepared join: the join was not being prepared on the map import thread");
    Require(!early, "shutdown during a prepared join: the shutdown finished while the map import thread was still preparing");
    Require(done, "shutdown during a prepared join: the shutdown did not finish after the preparation was released");
    Driver::DrainMapImports();
}

void Released(std::shared_ptr<AgcDriver::VulkanDevice>& device) {
    Seam seam(*device, "window release during a prepared join");
    Dispatch();
    std::optional<AgcDriver::Graphics::MapImportGate::ImportHold> hold(std::in_place, seam.Stripes());
    bool firstUse = true;
    {
        std::lock_guard lock(AgcDriver::GuestMemory::GpuMutex());
        firstUse = FillHeld(*device, seam.Across(), 2 * BlockBytes);
    }
    const bool held = PreparationHeld();
    const std::weak_ptr<AgcDriver::VulkanDevice> released = device;
    device.reset();
    std::atomic<bool> done{false};
    bool alive = true;
    std::thread releasing([&] {
        AgcDriverReleaseWindow_nid_postfix(nullptr);
        alive = !released.expired();
        done = true;
    });
    std::this_thread::sleep_for(std::chrono::milliseconds(200));
    const bool early = done;
    hold.reset();
    releasing.join();
    Require(!firstUse && held, "window release during a prepared join: the join was not being prepared on the map import thread");
    Require(!early, "window release during a prepared join: the release returned while the map import thread still held the device");
    Require(!alive, "window release during a prepared join: the device outlived the release");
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
    Memory memory(MappingBytes);
    Mapped(device, memory);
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
                try {
                    AgcDriverShutdown_nid_postfix();
                } catch (...) {
                }
            }
        } shutdown;
        auto device = DriverTestAccess::Device();
        Require(device != nullptr, "GPU mapping: the driver has no device");
        Memory adopt(MappingBytes);
        Register(adopt.At(0), MappingBytes);
        if (!Fill(*device, adopt.At(0), BlockBytes)) {
            std::puts("skipped, the device does not import guest memory");
            return VulkanTestSkipped;
        }
        const std::string_view mode = argc > 1 ? argv[1] : "--mapped";
        if (mode == "--mapped") Mapped(*device, Memory(MappingBytes));
        else if (mode == "--synchronous") Synchronous(*device);
        else if (mode == "--switched") Switched(*device);
        else if (mode == "--prepared") Prepared(*device);
        else if (mode == "--prepared_unmap") PreparedDropped(*device, false);
        else if (mode == "--prepared_protect") PreparedDropped(*device, true);
        else if (mode == "--prepared_budget") PreparedBudget(*device);
        else if (mode == "--prepared_reserved") PreparedReserved(*device);
        else if (mode == "--shutdown") Shutdown(*device);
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
