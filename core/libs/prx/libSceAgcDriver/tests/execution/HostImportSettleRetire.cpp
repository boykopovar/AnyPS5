#include "prx/libSceAgcDriver/Execution/include/GuestMemory.hpp"
#include "prx/libSceAgcDriver/Execution/include/VulkanDevice.hpp"
#include "prx/libSceAgcDriver/Graphics/include/GuestBufferMemory.hpp"
#include "prx/libSceAgcDriver/Graphics/include/Recorder.hpp"
#include "prx/libc/include/GuestAllocations.hpp"
#include "VulkanTestDevice.hpp"
#include "../WatchedBlock.hpp"
#ifdef APS5_AGC_ALLOCATION_COUNT
#include "../AllocationCounter.hpp"
#endif
#include <array>
#include <chrono>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <mutex>
#include <new>
#include <optional>
#include <set>
#include <string>
#include <thread>
#include <utility>

#ifndef _WIN32
int main() {
    std::printf("skipped, the settle read of a host import exists only on Windows\n");
    return VulkanTestSkipped;
}
#else
namespace AgcDriver {

struct VulkanDeviceTestAccess {
    static Graphics::Context ContextOf(const VulkanDevice& device) { return device.graphicsContext(); }
};

}

namespace {

using namespace AgcDriver::Graphics;

constexpr std::size_t Unit = 65536;
constexpr std::uint64_t DefaultWindow = std::uint64_t{64} << 20u;

int failures = 0;

void Expect(bool condition, const std::string& what) {
    if (condition) return;
    std::fprintf(stderr, "FAIL: %s\n", what.c_str());
    ++failures;
}

int Skip(const char* why) {
    std::printf("skipped, %s\n", why);
    return VulkanTestSkipped;
}

struct SettleHold {
    PFN_vkGetDeviceProcAddr resolve = nullptr;
    bool holding = true;
    std::set<VkCommandBuffer> settleReads;
    std::set<VkFence> held;
    unsigned heldWaits = 0;
    VkBuffer buffer = VK_NULL_HANDLE;
    VkDeviceMemory memory = VK_NULL_HANDLE;
    unsigned destroys = 0;
    unsigned frees = 0;

    template<typename T>
    T Real(VkDevice device, const char* name) const {
        return reinterpret_cast<T>(resolve(device, name));
    }

    bool Holds(std::uint32_t count, const VkFence* fences) const {
        for (std::uint32_t i = 0; i < count; ++i) {
            if (held.contains(fences[i])) return true;
        }
        return false;
    }
};

SettleHold hold;

PFN_vkCmdCopyBuffer realCmdCopyBuffer = nullptr;

VKAPI_ATTR void VKAPI_CALL holdCmdCopyBuffer(VkCommandBuffer commands, VkBuffer source, VkBuffer destination, std::uint32_t count, const VkBufferCopy* regions) {
    if (count == 1 && regions[0].size == 4) hold.settleReads.insert(commands);
    realCmdCopyBuffer(commands, source, destination, count, regions);
}

PFN_vkQueueSubmit realQueueSubmit = nullptr;

VKAPI_ATTR VkResult VKAPI_CALL holdQueueSubmit(VkQueue queue, std::uint32_t count, const VkSubmitInfo* submits, VkFence fence) {
    bool settleRead = false;
    for (std::uint32_t i = 0; i < count; ++i) {
        for (std::uint32_t k = 0; k < submits[i].commandBufferCount; ++k) settleRead = hold.settleReads.erase(submits[i].pCommandBuffers[k]) != 0 || settleRead;
    }
    const auto result = realQueueSubmit(queue, count, submits, fence);
    if (result == VK_SUCCESS && settleRead && hold.holding && fence != VK_NULL_HANDLE) hold.held.insert(fence);
    return result;
}

VKAPI_ATTR VkResult VKAPI_CALL holdGetFenceStatus(VkDevice device, VkFence fence) {
    const auto result = hold.Real<PFN_vkGetFenceStatus>(device, "vkGetFenceStatus")(device, fence);
    return hold.held.contains(fence) && result != VK_ERROR_DEVICE_LOST ? VK_NOT_READY : result;
}

VKAPI_ATTR VkResult VKAPI_CALL holdWaitForFences(VkDevice device, std::uint32_t count, const VkFence* fences, VkBool32 all, std::uint64_t timeout) {
    if (hold.Holds(count, fences)) {
        if (timeout == 0) return VK_TIMEOUT;
        ++hold.heldWaits;
        for (std::uint32_t i = 0; i < count; ++i) hold.held.erase(fences[i]);
    }
    return hold.Real<PFN_vkWaitForFences>(device, "vkWaitForFences")(device, count, fences, all, timeout);
}

VKAPI_ATTR void VKAPI_CALL holdDestroyBuffer(VkDevice device, VkBuffer buffer, const VkAllocationCallbacks* allocator) {
    if (buffer == hold.buffer) ++hold.destroys;
    hold.Real<PFN_vkDestroyBuffer>(device, "vkDestroyBuffer")(device, buffer, allocator);
}

VKAPI_ATTR void VKAPI_CALL holdFreeMemory(VkDevice device, VkDeviceMemory memory, const VkAllocationCallbacks* allocator) {
    if (memory == hold.memory) ++hold.frees;
    hold.Real<PFN_vkFreeMemory>(device, "vkFreeMemory")(device, memory, allocator);
}

PFN_vkVoidFunction VKAPI_CALL holdDeviceProc(VkDevice device, const char* name) {
    if (std::strcmp(name, "vkCmdCopyBuffer") == 0) {
        realCmdCopyBuffer = reinterpret_cast<PFN_vkCmdCopyBuffer>(hold.resolve(device, name));
        return reinterpret_cast<PFN_vkVoidFunction>(holdCmdCopyBuffer);
    }
    if (std::strcmp(name, "vkQueueSubmit") == 0) {
        realQueueSubmit = reinterpret_cast<PFN_vkQueueSubmit>(hold.resolve(device, name));
        return reinterpret_cast<PFN_vkVoidFunction>(holdQueueSubmit);
    }
    if (std::strcmp(name, "vkGetFenceStatus") == 0) return reinterpret_cast<PFN_vkVoidFunction>(holdGetFenceStatus);
    if (std::strcmp(name, "vkWaitForFences") == 0) return reinterpret_cast<PFN_vkVoidFunction>(holdWaitForFences);
    if (std::strcmp(name, "vkDestroyBuffer") == 0) return reinterpret_cast<PFN_vkVoidFunction>(holdDestroyBuffer);
    if (std::strcmp(name, "vkFreeMemory") == 0) return reinterpret_cast<PFN_vkVoidFunction>(holdFreeMemory);
    return hold.resolve(device, name);
}

template<typename Done>
bool PollImports(const Context& context, std::uint64_t address, std::size_t bytes, Done done) {
    const auto deadline = std::chrono::steady_clock::now() + std::chrono::seconds(5);
    while (!done()) {
        if (std::chrono::steady_clock::now() >= deadline) return false;
        std::this_thread::sleep_for(std::chrono::microseconds(200));
        static_cast<void>(HostImportFor(context, address, bytes));
    }
    return true;
}

int PartialRewatchSweep() {
#ifndef APS5_AGC_ALLOCATION_COUNT
    return Skip("this build cannot fail the driver's allocations");
#else
    std::lock_guard gpu(AgcDriver::GuestMemory::GpuMutex());
    void* pair = AllocateWatched(2 * Unit, Unit);
    if (pair == nullptr) return Skip("guest memory is not write-watched: nothing to rewatch");
    struct Release {
        void* pair;
        ~Release() { ReleaseWatched(pair, 2 * Unit); }
    } release{pair};
    const auto address = reinterpret_cast<std::uint64_t>(pair);
    const std::array<std::pair<std::uint64_t, std::uint64_t>, 2> ranges{{{address, address + Unit}, {address + Unit, address + 2 * Unit}}};
    std::size_t partial = 0;
    for (std::size_t failAfter = 0;; ++failAfter) {
        if (failAfter == 4096) {
            Expect(false, "the allocation sweep over a rewatch of two ranges did not end");
            break;
        }
        const auto at = "failing allocation " + std::to_string(failAfter) + " of a rewatch of two ranges";
        AgcDriver::GuestMemory::Unwatch(address, 2 * Unit);
        if (AgcDriver::GuestMemory::Watched(address, Unit) || AgcDriver::GuestMemory::Watched(address + Unit, Unit)) {
            Expect(false, at + ": the ranges stayed watched after they were unwatched");
            break;
        }
        const auto serial = AgcDriver::GuestMemory::UnwatchSerial();
        bool threw = false;
        FailAllocationsAfter_nid_no_patch(failAfter);
        try {
            static_cast<void>(AgcDriver::GuestMemory::Rewatch(ranges));
        } catch (const std::bad_alloc&) {
            threw = true;
        }
        const bool reached = !AllocationFailurePending_nid_no_patch();
        StopAllocationFailures_nid_no_patch();
        const bool first = AgcDriver::GuestMemory::Watched(address, Unit);
        const bool second = AgcDriver::GuestMemory::Watched(address + Unit, Unit);
        Expect(!(first || second) || AgcDriver::GuestMemory::UnwatchSerial() != serial, at + ": the rewatch restored a range without publishing the change");
        if (threw && first && !second) ++partial;
        if (failures != 0 || !reached) break;
    }
    Expect(partial != 0, "no failed allocation of a rewatch of two ranges fell after the first range was restored");
    if (failures != 0) {
        std::fprintf(stderr, "%d partial rewatch checks failed\n", failures);
        return 1;
    }
    std::printf("a rewatch of two ranges: %zu failed allocations after the first range was restored each published it\n", partial);
    return 0;
#endif
}

#ifdef APS5_AGC_ALLOCATION_COUNT
constexpr int NotReached = 65;

int RunColdRewatch(std::size_t failAfter) {
    std::wstring executable(32768, L'\0');
    executable.resize(GetModuleFileNameW(nullptr, executable.data(), static_cast<DWORD>(executable.size())));
    std::wstring command = L"\"" + executable + L"\" rewatch-cold " + std::to_wstring(failAfter);
    STARTUPINFOW startup{};
    startup.cb = sizeof(startup);
    PROCESS_INFORMATION process{};
    if (!CreateProcessW(executable.c_str(), command.data(), nullptr, nullptr, TRUE, 0, nullptr, nullptr, &startup, &process)) return -1;
    WaitForSingleObject(process.hProcess, INFINITE);
    DWORD status = 1;
    if (!GetExitCodeProcess(process.hProcess, &status)) status = 1;
    CloseHandle(process.hThread);
    CloseHandle(process.hProcess);
    return static_cast<int>(status);
}

int FirstPollRewatchSweep() {
    std::size_t failed = 0;
    for (std::size_t failAfter = 0;; ++failAfter) {
        if (failAfter == 4096) {
            Expect(false, "the fresh-process allocation sweep over the first poll that rewatches a settled import did not end");
            break;
        }
        const int status = RunColdRewatch(failAfter);
        if (status == NotReached) break;
        if (status == VulkanTestSkipped && failAfter == 0) return Skip("the first poll in a fresh process has no settled import to rewatch here");
        if (status != 0) {
            Expect(false, "failing allocation " + std::to_string(failAfter) + " of the first poll that rewatches a settled import, in a fresh process: exit status " + std::to_string(status));
            break;
        }
        ++failed;
    }
    Expect(failures != 0 || failed != 0, "no allocation of the first poll that rewatches a settled import failed");
    if (failures != 0) {
        std::fprintf(stderr, "%d first-poll rewatch checks failed\n", failures);
        return 1;
    }
    std::printf("a settled import's first rewatch: %zu failed allocations, each in a fresh process, left it to be rewatched by a later poll\n", failed);
    return 0;
}

int SettledRewatchSweep(const Context& context, void* pair, std::optional<std::size_t> cold) {
    const auto address = reinterpret_cast<std::uint64_t>(pair);
    std::size_t failed = 0;
    bool warm = false;
    for (std::size_t failAfter = cold.value_or(0); failures == 0;) {
        if (failAfter == 4096) {
            Expect(false, "the allocation sweep over the poll that rewatches a settled import did not end");
            break;
        }
        const auto at = "failing allocation " + std::to_string(failAfter) + " of the " + (warm ? "poll" : "first poll") + " that rewatches a settled import";
        {
            GuestAllocations::Mutation mutation;
            mutation.Add(pair, 2 * Unit, true, true, true);
        }
        hold.holding = true;
        hold.held.clear();
        const auto* window = HostImportFor(context, address, 16);
        if (window == nullptr || window->base != address || window->bytes != Unit) {
            Expect(false, at + ": the first window of the range was not imported alone");
            break;
        }
        if (!window->unwatched) return Skip("host imports of write-watched memory stay watched here: no settled import to rewatch");
        if (!PollImports(context, address, 16, [] { return !hold.held.empty(); })) {
            if (!warm) return Skip("this device compares every Windows import: no settle read was submitted");
            Expect(false, at + ": no settle read of the window was submitted");
            break;
        }
        for (const auto fence : hold.held) Expect(hold.Real<PFN_vkWaitForFences>(context.device, "vkWaitForFences")(context.device, 1, &fence, VK_TRUE, 5'000'000'000ull) == VK_SUCCESS, at + ": the settle read did not finish on the GPU");
        hold.holding = false;
        hold.held.clear();
        std::this_thread::sleep_for(std::chrono::milliseconds(1));
        const bool injecting = warm || cold;
        if (injecting) FailAllocationsAfter_nid_no_patch(failAfter);
        try {
            static_cast<void>(HostImportFor(context, address, 16));
        } catch (const std::exception&) {
        }
        const bool reached = injecting && !AllocationFailurePending_nid_no_patch();
        StopAllocationFailures_nid_no_patch();
        if (reached) ++failed;
        const bool rewatched = PollImports(context, address, 16, [&] {
            const auto* import = HostImportFor(context, address, 16);
            return import != nullptr && !import->unwatched && AgcDriver::GuestMemory::Watched(address, Unit);
        });
        Expect(rewatched, at + ": the settled import did not return to the write watch");
        Expect(!rewatched || AgcDriver::GuestMemory::Rewatched(address, Unit), at + ": the rewatched import's block was not stamped as rewatched");
        ClearHostImports(context.device);
        {
            GuestAllocations::Mutation mutation;
            mutation.Remove(pair);
        }
        if (failures != 0) break;
        if (cold) return reached ? 0 : NotReached;
        if (!std::exchange(warm, true)) continue;
        if (!reached) break;
        ++failAfter;
    }
    Expect(failures != 0 || failed != 0, "no allocation of a warm poll that rewatches a settled import failed");
    if (failures != 0) {
        std::fprintf(stderr, "%d settled rewatch checks failed\n", failures);
        return 1;
    }
    std::printf("a settled import's rewatch: %zu failed allocations of a warm poll each left it to be rewatched by a later poll\n", failed);
    return 0;
}
#endif

}

int main(int argc, char** argv) {
    try {
        const std::string part = argc > 1 ? argv[1] : "retire";
        auto device = OpenVulkanTestDevice();
        if (!device) return VulkanTestSkipped;
        if (part == "partial") return PartialRewatchSweep();
#ifdef APS5_AGC_ALLOCATION_COUNT
        if (part == "rewatch_first") return FirstPollRewatchSweep();
#endif
        auto context = AgcDriver::VulkanDeviceTestAccess::ContextOf(*device);
        if (context.hostImportAlignment == 0 || context.hostImportAlignment > Unit) return Skip("host imports within 64 KiB are unavailable: no settle read to retire an import under");
        if (context.settleQueue == VK_NULL_HANDLE || context.settleQueueMutex == nullptr) return Skip("the device has no second queue: host imports are compared, never settled");
        if (!AgcDriver::GuestMemory::WriteWatched()) return Skip("guest memory is not write-watched: host imports are never settled");
#ifndef APS5_AGC_ALLOCATION_COUNT
        return Skip("this build cannot fail the driver's allocations");
#else
        std::unique_lock gpu(AgcDriver::GuestMemory::GpuMutex());
        PrepareImportWatch(context);
        ClearHostImports(context.device);
        hold.resolve = context.deviceProc;
        context.deviceProc = holdDeviceProc;
        context.functions = nullptr;
        void* pair = AllocateWatched(2 * Unit, Unit);
        if (pair == nullptr) return Skip("no write-watched guest block");
        struct Release {
            const Context& context;
            void* pair;
            ~Release() {
                hold.holding = false;
                hold.held.clear();
                ClearHostImports(context.device);
                SetHostImportRangeWindow(DefaultWindow);
                ReleaseWatched(pair, 2 * Unit);
            }
        } release{context, pair};
        const auto address = reinterpret_cast<std::uint64_t>(pair);
        std::memset(pair, 0x11, 2 * Unit);
        SetHostImportRangeWindow(Unit);
        if (part == "rewatch") return SettledRewatchSweep(context, pair, std::nullopt);
        if (part == "rewatch-cold" && argc > 2) return SettledRewatchSweep(context, pair, std::stoull(argv[2]));
        std::size_t failed = 0;
        for (std::size_t failAfter = 0;; ++failAfter) {
            if (failAfter == 4096) {
                Expect(false, "the allocation sweep over a retirement during a settle read did not end");
                break;
            }
            const auto at = "failing allocation " + std::to_string(failAfter) + " of a retirement during the import's settle read";
            {
                GuestAllocations::Mutation mutation;
                mutation.Add(pair, 2 * Unit, true, true, true);
            }
            hold.holding = true;
            hold.held.clear();
            hold.heldWaits = 0;
            hold.destroys = 0;
            hold.frees = 0;
            const auto* window = HostImportFor(context, address, 16);
            if (window == nullptr || window->base != address || window->bytes != Unit) {
                Expect(false, at + ": the first window of the range was not imported alone");
                break;
            }
            if (!window->unwatched) return Skip("host imports of write-watched memory stay watched here: no settle read to retire an import under");
            hold.buffer = window->buffer;
            hold.memory = window->memory;
            if (!PollImports(context, address, 16, [] { return !hold.held.empty(); })) {
                if (failAfter == 0) return Skip("this device compares every Windows import: no settle read was submitted");
                Expect(false, at + ": no settle read of the window was submitted");
                break;
            }
            for (const auto fence : hold.held) Expect(hold.Real<PFN_vkWaitForFences>(context.device, "vkWaitForFences")(context.device, 1, &fence, VK_TRUE, 5'000'000'000ull) == VK_SUCCESS, at + ": the settle read did not finish on the GPU");
            const auto parked = HostImportSettles().parked;
            FailAllocationsAfter_nid_no_patch(failAfter);
            try {
                static_cast<void>(HostImportFor(context, address + Unit - 16, 32));
            } catch (const std::bad_alloc&) {
            }
            const bool reached = !AllocationFailurePending_nid_no_patch();
            StopAllocationFailures_nid_no_patch();
            if (reached) ++failed;
            Expect(hold.destroys == 0 && hold.frees == 0, at + ": the window import was destroyed while its settle read is still running");
            const auto* grown = HostImportFor(context, address + Unit - 16, 32);
            Expect(grown != nullptr && grown->base == address && grown->bytes == 2 * Unit, at + ": the retried access across the windows did not replace the first window's import");
            Expect(HostImportSettles().parked == parked + 1, at + ": the window import was not handed to its settle read exactly once");
            gpu.unlock();
            gpu.lock();
            if (auto* recorder = Recorder::Active()) {
                recorder->Sync();
                recorder->FlushDeferredReleases();
            }
            Expect(hold.destroys == 0 && hold.frees == 0, at + ": the window import was destroyed with the recorder idle, while its settle read is still running");
            Expect(hold.heldWaits == 0, at + ": the retirement waited for the settle read instead of handing the import to it");
            hold.holding = false;
            hold.held.clear();
            const bool released = PollImports(context, address + Unit - 16, 32, [] { return hold.destroys != 0; });
            Expect(released && hold.destroys == 1 && hold.frees == 1, at + ": the window import was not destroyed exactly once when its settle read completed (" + std::to_string(hold.destroys) + " buffer destroys, " + std::to_string(hold.frees) + " memory frees)");
            ClearHostImports(context.device);
            {
                GuestAllocations::Mutation mutation;
                mutation.Remove(pair);
            }
            if (failures != 0 || !reached) break;
        }
        Expect(failed != 0, "no allocation of a retirement during a settle read failed");
        if (failures != 0) {
            std::fprintf(stderr, "%d settle retirement checks failed\n", failures);
            return 1;
        }
        std::printf("a retirement during a settle read: %zu failed allocations kept the import until the read completed\n", failed);
        return 0;
#endif
    } catch (const std::exception& error) {
        std::fprintf(stderr, "%s\n", error.what());
        return 1;
    }
}
#endif
