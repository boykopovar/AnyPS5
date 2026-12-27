#include "prx/libSceAgcDriver/Execution/include/Driver/Driver.hpp"
#include "prx/libSceAgcDriver/Execution/include/GuestMemory.hpp"
#include "prx/libSceAgcDriver/Execution/include/VulkanDevice.hpp"
#include "prx/libSceAgcDriver/Graphics/include/LabelDemand.hpp"
#include "prx/libSceAgcDriver/Graphics/include/Recorder.hpp"
#include "prx/libSceAgcDriver/Graphics/include/Resources.hpp"
#include "prx/libc/include/GuestAllocations.hpp"
#include "prx/libc/include/GuestArena.hpp"
#include "VulkanTestDevice.hpp"
#ifdef _WIN32
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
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

namespace AgcDriver::DriverDetail {

struct DriverTestAccess {
    static bool Due(std::chrono::steady_clock::time_point now, std::chrono::microseconds deadline) { return Driver::pendingLabelDue(now, deadline); }
};

}

namespace {

using namespace AgcDriver::Graphics;
using AgcDriver::DriverDetail::DriverTestAccess;
namespace Memory = AgcDriver::GuestMemory;

#ifdef _WIN32
constexpr std::size_t Unit = 65536;
constexpr std::size_t PageBytes = 4096;
constexpr std::size_t BlockBytes = 2 * Unit;
constexpr std::size_t MappedBytes = 4 * Unit;
constexpr std::uint8_t Untouched = 0x55;
constexpr int IdleBatchLimit = 64;

std::string Text(const char* what) {
    return std::string("label demand idle: ") + what;
}

class GuestBlock {
public:
    GuestBlock() {
        block = static_cast<std::uint8_t*>(GuestArena::GuestArenaAllocate_nid_postfix(MappedBytes, Unit));
        if (block != nullptr) GuestArena::GuestArenaCommit_nid_postfix(block, MappedBytes, PAGE_READWRITE, MappedBytes);
        Require(block != nullptr, Text("cannot allocate the guest block"));
        std::memset(block, Untouched, MappedBytes);
        GuestAllocations::Mutation().Add(block, BlockBytes, true, true, true);
    }

    ~GuestBlock() {
        GuestAllocations::Mutation().Remove(block);
        GuestArena::GuestArenaReset_nid_postfix(block, MappedBytes);
        GuestArena::GuestArenaRelease_nid_postfix(block, MappedBytes);
    }

    GuestBlock(const GuestBlock&) = delete;
    GuestBlock& operator=(const GuestBlock&) = delete;

    std::uint8_t* Data() const { return block; }
    std::uint64_t Address() const { return static_cast<std::uint64_t>(reinterpret_cast<std::uintptr_t>(block)); }

private:
    std::uint8_t* block = nullptr;
};

bool Run(AgcDriver::VulkanDevice& device) {
    const auto context = device.graphicsContext();
    if (context.hostImportAlignment == 0) {
        std::puts("skipped, host imports are unavailable");
        return false;
    }
    GuestBlock block;
    const auto address = block.Address();
    if (HostImportFor(context, address, BlockBytes) == nullptr || !ReadTrappableHostImportCovers(context, address, BlockBytes, PageBytes)) {
        std::puts("skipped, read traps over host imports are unavailable");
        return false;
    }
    Recorder recorder(context);
    recorder.Activate();
    struct Cleanup {
        Recorder& recorder;
        ~Cleanup() {
            LabelDemand::ReleaseAll();
            std::lock_guard gpu(Memory::GpuMutex());
            recorder.Sync();
        }
    } cleanup{recorder};
    std::lock_guard gpu(Memory::GpuMutex());
    const auto label = address + 16;
    const std::array<std::byte, 4> value{std::byte{1}, std::byte{0}, std::byte{0}, std::byte{0}};
    std::uint64_t stamp = 0;
    const auto idleBatches = [&](int count) {
        for (int batch = 0; batch < count; ++batch) {
            Require(LabelDemand::Arm(context, label, value.size()), Text("the label page was not armed before the idle limit"));
            recorder.NoteLabel(label, value, ++stamp, 0, true);
            recorder.Submit();
        }
    };
    const auto deadline = std::chrono::microseconds(100);
    const auto reachDeadline = [&] {
        recorder.NoteLabel(label, value, ++stamp, 0, false);
        const auto since = Recorder::PendingLabelSince();
        Require(since.has_value() && DriverTestAccess::Due(*since + deadline, deadline), Text("an uncovered label at its deadline was not due"));
        recorder.Submit();
    };

    idleBatches(IdleBatchLimit - 1);
    reachDeadline();
    idleBatches(IdleBatchLimit);
    Require(!LabelDemand::Arm(context, label, value.size()), Text("pages were still armed after the idle limit of batches with no label at its deadline"));

    recorder.NoteLabel(label, value, ++stamp, 0, false);
    const auto young = Recorder::PendingLabelSince();
    Require(young.has_value() && !DriverTestAccess::Due(*young, deadline), Text("a label short of its deadline was due"));
    Require(!LabelDemand::Arm(context, label, value.size()), Text("a label short of its deadline resumed arming"));
    recorder.Submit();

    reachDeadline();
    Require(LabelDemand::Arm(context, label, value.size()), Text("a label at its deadline did not resume arming"));
    return true;
}
#endif

}

int main() {
#ifdef _WIN32
    try {
        if (std::getenv("APS5_NO_LABEL_READ_TRAP") != nullptr) {
            std::puts("skipped, read traps are unavailable: APS5_NO_LABEL_READ_TRAP is set");
            return VulkanTestSkipped;
        }
        _putenv_s("APS5_LABEL_DEMAND_TRAP", "1");
        const auto device = OpenVulkanTestDevice();
        if (!device) return VulkanTestSkipped;
        if (!Run(*device)) return VulkanTestSkipped;
        std::puts("label demand idle tests passed");
        return 0;
    } catch (const std::exception& error) {
        std::cerr << error.what() << '\n';
        return 1;
    }
#else
    std::puts("skipped, label demand traps are Windows only");
    return VulkanTestSkipped;
#endif
}
