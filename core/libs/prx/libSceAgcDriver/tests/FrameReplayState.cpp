#include "prx/libSceAgcDriver/Graphics/include/Recorder.hpp"
#define main frameReplayToolMain
#include "../tools/FrameReplay.cpp"
#undef main
#include "prx/libSceAgcDriver/Execution/include/GuestMemory.hpp"
#include "prx/libc/include/GuestArena.hpp"
#include "prx/libSceAgcDriver/Execution/include/PerformanceOverlay.hpp"
#include "prx/libSceAgcDriver/Execution/include/PerformanceTrace.hpp"
#include "prx/libSceAgcDriver/Execution/include/FrameRecorder.hpp"
#include "prx/libSceAgcDriver/Execution/include/GuestMemory.hpp"
#include "prx/libSceAgcDriver/Execution/include/Presentation.hpp"
#include "prx/libSceAgcDriver/Execution/include/VulkanDevice.hpp"
#include "prx/libSceAgcDriver/Graphics/include/DepthSurface.hpp"
#include "prx/libSceAgcDriver/Graphics/include/ColorTargetLayout.hpp"
#include "prx/libSceAgcDriver/Graphics/include/MultisampleTarget.hpp"
#include "prx/libSceAgcDriver/Graphics/include/Resources.hpp"
#include "prx/libc/include/GuestWriteWatch.hpp"
#ifdef __APPLE__
#include <sys/mman.h>
#endif
#include "GuestMemoryLifetimeSupport.hpp"
#include <iterator>
#include <limits>
#include <string_view>
#include <span>
#include <barrier>
#include "prx/libSceAgcDriver/Execution/include/Driver/Driver.hpp"
#include <new>

namespace AgcDriver {

struct VulkanDeviceTestAccess {
    static Graphics::Context ContextOf(const VulkanDevice& device) { return device.graphicsContext(); }
};

}

namespace AgcDriver::DriverDetail {

struct DriverTestAccess {
    static std::uint64_t Accept() {
        auto& driver = Driver::Get();
        std::lock_guard lock(driver.mutex);
        return ++driver.accepted;
    }
    static void Complete(std::uint64_t serial) {
        auto& driver = Driver::Get();
        std::lock_guard lock(driver.mutex);
        driver.markCompleted(serial);
    }
};

}

namespace {

using AgcDriver::FrameCaptureWriter;

constexpr std::uint32_t ReadWrite = 0x04;

void check(bool condition, const char* reason) {
    if (!condition) throw std::runtime_error(reason);
}

std::uint64_t address(const void* pointer) {
    return reinterpret_cast<std::uintptr_t>(pointer);
}

std::byte* allocate(std::size_t size, bool gpu = true) {
    auto* bytes = static_cast<std::byte*>(GuestArena::GuestArenaAllocate_nid_postfix(size, 65536));
    check(bytes != nullptr, "guest allocation failed");
    GuestArena::GuestArenaCommit_nid_postfix(bytes, size, 0x04, size);
#if defined(__linux__) || defined(__APPLE__)
    GuestWriteWatch::GuestWriteWatchRegister_nid_postfix(bytes, size);
#endif
    GuestAllocations::Mutation mutation;
    mutation.Add(bytes, size, true, true, gpu);
    return bytes;
}

void collectGroups(Replay& replay) {
    for (const auto& chunk : replay.reader.Chunks()) {
        if (chunk.kind == FrameMemoryKind::Delta) replay.addDelta(chunk);
    }
}

FrameCall memoryCall(std::uint64_t group, std::uint64_t thread) {
    FrameCall call;
    call.kind = FrameCallKind::Memory;
    call.values = {group};
    call.thread = thread;
    return call;
}

void testMemoryOrder(const std::filesystem::path& directory) {
    constexpr std::size_t Size = 64u * 1024u * 1024u;
    auto* bytes = allocate(Size);
    const std::vector<std::byte> first(Size, std::byte{0x11});
    const std::vector<std::byte> second(4096, std::byte{0x22});
    FrameCaptureWriter writer(directory);
    writer.WriteDelta(1, 0, address(bytes), first);
    writer.WriteDelta(2, 0, address(bytes + Size - second.size()), second);
    writer.Finish("{}");
    const FrameCaptureReader reader(directory);
    Options options;
    options.release = false;
    Replay replay{options, reader};
    replay.recording = true;
    collectGroups(replay);
    const std::array calls{memoryCall(1, 1), memoryCall(2, 2)};
    replay.runWindow(calls);
    check(std::all_of(bytes, bytes + Size - second.size(), [](std::byte value) { return value == std::byte{0x11}; }), "first delta was not restored");
    check(std::equal(second.begin(), second.end(), bytes + Size - second.size()), "an earlier delta overwrote the later thread's delta");
}

void testReusedMemory(const std::filesystem::path& directory) {
#if defined(_WIN32) || defined(__linux__) || defined(__APPLE__)
    constexpr std::size_t Size = 2 * FrameCaptureWriter::BlockBytes;
    auto* bytes = allocate(Size);
    auto* cpu = allocate(FrameCaptureWriter::BlockBytes, false);
    std::fill_n(bytes, Size, std::byte{0x7f});
    std::fill_n(cpu, FrameCaptureWriter::BlockBytes, std::byte{0x55});
    std::vector<std::byte> expected(Size);
    std::fill(expected.begin() + FrameCaptureWriter::BlockBytes, expected.end(), std::byte{0x22});
    std::uintptr_t base = 0;
    std::size_t arenaSize = 0;
    GuestArena::GuestArenaRange_nid_postfix(&base, &arenaSize);
    FrameCaptureWriter writer(directory);
    writer.WriteRange(address(bytes), Size, FrameRangeKind::Watched, ReadWrite, FrameRangeAccess::Readable | FrameRangeAccess::Writable | FrameRangeAccess::Gpu);
    writer.WriteRange(address(cpu), FrameCaptureWriter::BlockBytes, FrameRangeKind::Unwatched, ReadWrite, FrameRangeAccess::Readable | FrameRangeAccess::Writable);
    check(writer.WriteSnapshot(address(bytes), expected) == FrameCaptureWriter::BlockBytes, "zero snapshot block was not elided");
    writer.Finish("{\"arena_base\":" + std::to_string(base) + "}");
    const FrameCaptureReader reader(directory);
    const auto skipped = restoreMemory(reader);
    check(std::equal(expected.begin(), expected.end(), bytes), "reused GPU memory did not restore zero and nonzero snapshot blocks");
    check(skipped.bytes == FrameCaptureWriter::BlockBytes, "unexpected skipped memory");
    check(std::all_of(cpu, cpu + FrameCaptureWriter::BlockBytes, [](std::byte value) { return value == std::byte{0x55}; }), "reused CPU memory was overwritten");
#endif
}

void testUnreadRange(const std::filesystem::path& directory) {
    constexpr std::size_t Page = 4096;
    constexpr std::size_t Size = FrameCaptureWriter::BlockBytes;
    constexpr std::uint32_t NoAccess = 0x01;
    auto* const bytes = allocate(Size);
    std::fill_n(bytes, Size, std::byte{0x7f});
    std::uintptr_t base = 0;
    std::size_t arenaSize = 0;
    GuestArena::GuestArenaRange_nid_postfix(&base, &arenaSize);
    const auto access = FrameRangeAccess::Readable | FrameRangeAccess::Writable | FrameRangeAccess::Gpu | FrameRangeAccess::GpuWritable;
    const auto pages = [](std::size_t count, int value) { return std::vector<std::byte>(count * Page, static_cast<std::byte>(value)); };
    FrameCaptureWriter writer(directory);
    writer.WriteRange(address(bytes), 4 * Page, FrameRangeKind::Watched, ReadWrite, access);
    writer.WriteRange(address(bytes + 4 * Page), 4 * Page, FrameRangeKind::Unwatched, NoAccess, access);
    writer.WriteRange(address(bytes + 8 * Page), Size - 8 * Page, FrameRangeKind::Watched, ReadWrite, access);
    writer.WriteSnapshot(address(bytes), pages(1, 0x11));
    writer.WriteSnapshot(address(bytes + 8 * Page), pages(1, 0x12));
    writer.WriteDelta(1, 0, address(bytes + 3 * Page), pages(2, 0x21));
    writer.WriteDelta(2, 0, address(bytes + 4 * Page), pages(2, 0x22));
    writer.WriteDelta(3, 0, address(bytes + 7 * Page), pages(2, 0x23));
    writer.Finish("{\"arena_base\":" + std::to_string(base) + "}");
    const FrameCaptureReader reader(directory);
    const auto skipped = restoreMemory(reader);
    check(skipped.bytes == 0, "a range the recorder could not read was skipped");
    const auto starts = [&] {
        constexpr std::array expected{0x11, 0, 0, 0, 0x21, 0x22, 0, 0x23, 0x12, 0, 0, 0, 0, 0, 0, 0};
        for (std::size_t page = 0; page < expected.size(); ++page) {
            if (!std::all_of(bytes + page * Page, bytes + (page + 1) * Page, [&](std::byte value) { return value == static_cast<std::byte>(expected[page]); })) return page;
        }
        return expected.size();
    };
    if (const auto wrong = starts(); wrong != Size / Page) throw std::runtime_error("page " + std::to_string(wrong) + " starts with " + std::to_string(static_cast<int>(bytes[wrong * Page])));
    const auto contents = unreadContents(reader, skipped);
    check(contents.unread == 4 * Page && contents.recorded == 3 * Page, "the memory the recorder could not read is not counted by what it recorded later");
    auto since = watchBaseline(reader, skipped);
    std::fill_n(bytes, Size, std::byte{0x3c});
    static_cast<void>(resetMemory(reader, skipped, since, ResetFault::None, true));
    if (const auto wrong = starts(); wrong != Size / Page) throw std::runtime_error("page " + std::to_string(wrong) + " starts the next pass with " + std::to_string(static_cast<int>(bytes[wrong * Page])));
}

void testSharedPage(const std::filesystem::path& directory) {
#if defined(__linux__) || defined(__APPLE__)
    constexpr std::size_t Page = 65536;
    auto* page = static_cast<std::byte*>(GuestArena::GuestArenaAllocate_nid_postfix(Page, Page));
    check(page != nullptr, "guest reservation failed");
    GuestArena::GuestArenaRelease_nid_postfix(page, Page);
    const std::vector<std::byte> gpu(0x20, std::byte{0x3c});
    const std::vector<std::byte> cpu(0x40, std::byte{0x5a});
    std::uintptr_t base = 0;
    std::size_t arenaSize = 0;
    GuestArena::GuestArenaRange_nid_postfix(&base, &arenaSize);
    FrameCaptureWriter writer(directory);
    writer.WriteRange(address(page + 0x20), gpu.size(), FrameRangeKind::Watched, ReadWrite, FrameRangeAccess::Readable | FrameRangeAccess::Writable | FrameRangeAccess::Gpu);
    writer.WriteRange(address(page + 0x40), cpu.size(), FrameRangeKind::Unwatched, ReadWrite, FrameRangeAccess::Readable | FrameRangeAccess::Writable);
    writer.WriteSnapshot(address(page + 0x20), gpu);
    writer.WriteSnapshot(address(page + 0x40), cpu);
    writer.Finish("{\"arena_base\":" + std::to_string(base) + "}");
    const FrameCaptureReader reader(directory);
    const auto skipped = restoreMemory(reader);
    check(skipped.bytes == 0, "a range sharing a page with an earlier one was skipped");
    check(std::equal(gpu.begin(), gpu.end(), page + 0x20) && std::equal(cpu.begin(), cpu.end(), page + 0x40), "ranges sharing a page were not restored");
    check(GuestWriteWatch::GuestWriteWatchCovers_nid_postfix(address(page), static_cast<std::size_t>(sysconf(_SC_PAGESIZE))), "a watched range inside a page left the page that holds it unwatched");
#else
    static_cast<void>(directory);
#endif
}

void testSubPageResets(const std::filesystem::path& directory) {
    constexpr std::size_t Block = 65536;
    auto* const block = allocate(Block);
    auto* const left = block + 0x100;
    auto* const right = block + 0x800;
    const std::vector<std::byte> leftBytes(0x600, std::byte{0x11});
    const std::vector<std::byte> rightBytes(0x400, std::byte{0x22});
    const auto access = FrameRangeAccess::Readable | FrameRangeAccess::Writable | FrameRangeAccess::Gpu;
    std::uintptr_t base = 0;
    std::size_t arenaSize = 0;
    GuestArena::GuestArenaRange_nid_postfix(&base, &arenaSize);
    FrameCaptureWriter writer(directory);
    writer.WriteRange(address(left), leftBytes.size(), FrameRangeKind::Watched, ReadWrite, access);
    writer.WriteRange(address(right), rightBytes.size(), FrameRangeKind::Watched, ReadWrite, access);
    writer.WriteSnapshot(address(left), leftBytes);
    writer.WriteSnapshot(address(right), rightBytes);
    writer.Finish("{\"arena_base\":" + std::to_string(base) + "}");
    const FrameCaptureReader reader(directory);
    const auto skipped = restoreMemory(reader);
    check(skipped.bytes == 0, "a range sharing a page with another was skipped");
    check(AgcDriver::GuestMemory::Watched(address(block), 4096), "the page the two ranges share is not write-watched");
    auto since = watchBaseline(reader, skipped);
    const auto reset = [&] { return resetMemory(reader, skipped, since, ResetFault::None, true); };
    const auto restored = [&] { return std::equal(leftBytes.begin(), leftBytes.end(), left) && std::equal(rightBytes.begin(), rightBytes.end(), right); };
    const auto idle = reset();
    check(idle.compared == 0 && idle.rewritten == 0 && idle.workers == 0, "a reset after a pass that wrote nothing compared or rewrote memory, or counted threads that compared nothing");
    for (int pass = 0; pass < 4; ++pass) {
        const bool both = pass % 2 == 1;
        std::memset(left, 0x40 + pass, 0x10);
        if (both) std::memset(right + 0x3f0, 0x50 + pass, 0x10);
        const auto result = reset();
        check(restored(), "a reset did not restore two ranges sharing one page");
        check(result.compared == leftBytes.size() + rightBytes.size(), "a reset did not compare the two ranges of the written page");
        check(result.rewritten == leftBytes.size() + (both ? rightBytes.size() : 0u), "a reset rewrote a range sharing a page with a written one, or missed a written range");
    }
    const auto settled = reset();
    check(settled.compared == 0 && settled.rewritten == 0, "the writes a reset made counted as writes of the next pass");
    AgcDriver::GuestMemory::SetChangedSinceWalkFailureForTest(true);
    const auto unwalked = reset();
    AgcDriver::GuestMemory::SetChangedSinceWalkFailureForTest(false);
    check(unwalked.compared == leftBytes.size() + rightBytes.size() && unwalked.rewritten == 0, "a reset whose write walk failed did not compare the memory it could not walk");
    bool refused = false;
    try {
        static_cast<void>(resetMemory(reader, skipped, since, ResetFault::Remap, false));
    } catch (const std::runtime_error& error) {
        refused = std::string_view(error.what()).find("mapped or unmapped during the reset") != std::string_view::npos;
    }
    check(refused, "a reset accepted a mapping change made during it");
}

void testPartialWalk(const std::filesystem::path& directory) {
    constexpr std::size_t Block = 65536;
    constexpr std::size_t Bytes = 4 * Block;
    auto* const bytes = allocate(Bytes);
    std::vector<std::byte> captured(Bytes);
    for (std::size_t index = 0; index < Bytes; ++index) captured[index] = static_cast<std::byte>(index * 7 + 3);
    std::uintptr_t base = 0;
    std::size_t arenaSize = 0;
    GuestArena::GuestArenaRange_nid_postfix(&base, &arenaSize);
    FrameCaptureWriter writer(directory);
    writer.WriteRange(address(bytes), Bytes, FrameRangeKind::Watched, ReadWrite, FrameRangeAccess::Readable | FrameRangeAccess::Writable | FrameRangeAccess::Gpu);
    writer.WriteSnapshot(address(bytes), captured);
    writer.Finish("{\"arena_base\":" + std::to_string(base) + "}");
    const FrameCaptureReader reader(directory);
    const auto skipped = restoreMemory(reader);
    check(skipped.bytes == 0, "the captured range was skipped");
    auto since = watchBaseline(reader, skipped);
    const auto reset = [&] { return resetMemory(reader, skipped, since, ResetFault::None, true); };
    const auto restored = [&] { return std::equal(captured.begin(), captured.end(), bytes); };
    check(reset().compared == 0, "a reset after a pass that wrote nothing compared memory");
    bytes[0] = ~bytes[0];
    bytes[3 * Block + 0x123] = ~bytes[3 * Block + 0x123];
    AgcDriver::GuestMemory::SetChangedSinceWalkFailureForTest(true);
    ResetResult cut;
    try {
        cut = reset();
    } catch (...) {
        AgcDriver::GuestMemory::SetChangedSinceWalkFailureForTest(false);
        throw;
    }
    AgcDriver::GuestMemory::SetChangedSinceWalkFailureForTest(false);
    check(restored(), "a reset whose write walks failed after collecting half of the range did not restore it");
    check(cut.compared == Bytes && cut.rewritten == 2 * 4096u, "a reset whose write walks failed after collecting half of the range did not compare it whole and rewrite exactly the two written pages");
    bytes[Block + 5] = ~bytes[Block + 5];
    const auto next = reset();
    check(restored() && next.rewritten == 4096u, "the reset after one whose write walks failed partway did not rewrite exactly the page written since");
    check(reset().compared == 0, "the writes of a reset after a partial walk counted as writes of the next pass");
}

void testSinglePageCut(const std::filesystem::path& directory) {
    constexpr std::size_t Block = 65536;
    auto* const bytes = allocate(Block);
    std::uintptr_t base = 0;
    std::size_t arenaSize = 0;
    GuestArena::GuestArenaRange_nid_postfix(&base, &arenaSize);
    FrameCaptureWriter writer(directory);
    writer.WriteRange(address(bytes), Block, FrameRangeKind::Watched, ReadWrite, FrameRangeAccess::Readable | FrameRangeAccess::Writable | FrameRangeAccess::Gpu);
    writer.Finish("{\"arena_base\":" + std::to_string(base) + "}");
    const FrameCaptureReader reader(directory);
    const auto skipped = restoreMemory(reader);
    check(skipped.bytes == 0, "the captured range was skipped");
    static_cast<void>(watchBaseline(reader, skipped));
    constexpr std::size_t Page = 4096;
    const auto page = address(bytes) + 3 * Page;
    std::vector<std::pair<std::uint64_t, std::uint64_t>> changed;
    const auto baseline = AgcDriver::GuestMemory::ChangedSince(page, Page, 0, changed);
    check(baseline != 0 && AgcDriver::GuestMemory::UnchangedSince(page, Page, baseline), "the page was not proven unchanged after its baseline walk");
    bytes[3 * Page + 7] = ~bytes[3 * Page + 7];
    AgcDriver::GuestMemory::SetChangedSinceWalkFailureForTest(true);
    try {
        AgcDriver::GuestMemory::ChangedSince(page, Page, baseline, changed);
    } catch (...) {
        AgcDriver::GuestMemory::SetChangedSinceWalkFailureForTest(false);
        throw;
    }
    AgcDriver::GuestMemory::SetChangedSinceWalkFailureForTest(false);
    check(!AgcDriver::GuestMemory::UnchangedSince(page, Page, baseline), "a write found by a single-page walk that failed was recorded with the generation of the baseline and lost");
}

void testLargeRange(const std::filesystem::path& directory) {
    constexpr std::size_t Bytes = 2 * ResetPiece + 65536;
    auto* const bytes = allocate(Bytes);
    std::uintptr_t base = 0;
    std::size_t arenaSize = 0;
    GuestArena::GuestArenaRange_nid_postfix(&base, &arenaSize);
    FrameCaptureWriter writer(directory);
    writer.WriteRange(address(bytes), Bytes, FrameRangeKind::Watched, ReadWrite, FrameRangeAccess::Readable | FrameRangeAccess::Writable | FrameRangeAccess::Gpu);
    writer.Finish("{\"arena_base\":" + std::to_string(base) + "}");
    const FrameCaptureReader reader(directory);
    const auto skipped = restoreMemory(reader);
    check(skipped.bytes == 0, "the captured range was skipped");
    auto since = watchBaseline(reader, skipped);
    std::memset(bytes, 0x5a, Bytes);
    const auto result = resetMemory(reader, skipped, since, ResetFault::None, true);
    check(std::all_of(bytes, bytes + Bytes, [](std::byte value) { return value == std::byte{0}; }), "a reset of one large range did not restore it");
    check(result.rewritten == Bytes, "a reset of one large written range did not rewrite all of it");
    check(std::thread::hardware_concurrency() < 2 || result.workers >= 2, "a reset of one range larger than two pieces compared and rewrote it on fewer than two threads");
}

std::atomic<std::uint64_t> flushLandsAt{0};
void (*flushChained)(std::uint64_t, std::size_t) = nullptr;

void landRecordedStore(std::uint64_t address, std::size_t bytes) {
    auto target = flushLandsAt.load(std::memory_order_acquire);
    if (target != 0 && address <= target && target < address + bytes && flushLandsAt.compare_exchange_strong(target, 0)) *reinterpret_cast<volatile std::uint32_t*>(static_cast<std::uintptr_t>(target)) = 0x3f000000u;
    if (flushChained != nullptr) flushChained(address, bytes);
}

bool testFlushedOwner(const std::filesystem::path& directory) {
    std::unique_ptr<AgcDriver::VulkanDevice> device;
    try {
        device = std::make_unique<AgcDriver::VulkanDevice>();
    } catch (const AgcDriver::VulkanUnavailable& error) {
        if (std::getenv("ANYPS5_REQUIRE_VULKAN") != nullptr) throw;
        std::printf("skipped, no usable Vulkan device: %s\n", error.what());
        return false;
    }
    constexpr std::size_t Bytes = 4u * 65536u;
    auto* const block = allocate(Bytes);
    const std::vector<std::byte> captured(Bytes, std::byte{0});
    std::uintptr_t base = 0;
    std::size_t arenaSize = 0;
    GuestArena::GuestArenaRange_nid_postfix(&base, &arenaSize);
    FrameCaptureWriter writer(directory);
    writer.WriteRange(address(block), Bytes, FrameRangeKind::Watched, ReadWrite, FrameRangeAccess::Readable | FrameRangeAccess::Writable | FrameRangeAccess::Gpu);
    writer.WriteSnapshot(address(block), captured);
    writer.Finish("{\"arena_base\":" + std::to_string(base) + "}");
    const FrameCaptureReader reader(directory);
    const auto skipped = restoreMemory(reader);
    check(skipped.bytes == 0, "the captured range was skipped");
    const auto context = AgcDriver::VulkanDeviceTestAccess::ContextOf(*device);
    AgcDriver::Graphics::DepthSurfaceView(context, {address(block), 0, {64, 64}, VK_FORMAT_D32_SFLOAT, 1.0f, 0}, false);
    device->WaitIdle();
    auto since = watchBaseline(reader, skipped);
    std::exception_ptr failure;
    std::vector<std::pair<std::uint64_t, std::uint64_t>> owned;
    AgcDriverGpuOwnedRanges_nid_no_patch(address(block), Bytes, owned, &failure);
    rethrowDriverFailure(failure);
    check(owned.empty(), "a depth surface that holds no results only on the GPU is among the GPU-owned ranges");
    std::size_t owners = 0;
    AgcDriverResidentOwnersOver_nid_no_patch(address(block), 4096u, false, &owners, &failure);
    rethrowDriverFailure(failure);
    check(owners == 1, "the depth surface over the captured range is not resident");
    flushChained = AgcDriver::GuestMemory::CurrentFlushHook();
    AgcDriver::GuestMemory::SetFlushHook(&landRecordedStore);
    flushLandsAt.store(address(block) + 0x100u, std::memory_order_release);
    ResetResult result;
    try {
        result = resetMemory(reader, skipped, since, ResetFault::None, true);
    } catch (...) {
        AgcDriver::GuestMemory::SetFlushHook(flushChained);
        throw;
    }
    AgcDriver::GuestMemory::SetFlushHook(flushChained);
    check(flushLandsAt.load() == 0, "the reset's flush did not land the recorded store");
    check(result.flushed != 0, "the reset did not add the page its flush wrote to the pages it compares");
    check(result.retired.depthSurfaces == 1, "the reset did not retire the depth surface under the page its flush wrote");
    AgcDriverResidentOwnersOver_nid_no_patch(address(block), 4096u, false, &owners, &failure);
    rethrowDriverFailure(failure);
    check(owners == 0, "a depth surface under a page the reset's flush wrote stayed resident");
    check(std::all_of(block, block + Bytes, [](std::byte value) { return value == std::byte{0}; }), "the reset did not restore the page its flush wrote");
    AgcDriver::Graphics::ClearDepthSurfaces(context.device);
    return true;
}

void imageBarrier(const AgcDriver::Graphics::Context& context, VkCommandBuffer commands, VkImage image, VkImageLayout from, VkAccessFlags source, VkAccessFlags destination) {
    VkImageMemoryBarrier barrier{VK_STRUCTURE_TYPE_IMAGE_MEMORY_BARRIER};
    barrier.srcAccessMask = source;
    barrier.dstAccessMask = destination;
    barrier.oldLayout = from;
    barrier.newLayout = VK_IMAGE_LAYOUT_GENERAL;
    barrier.srcQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED;
    barrier.dstQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED;
    barrier.image = image;
    barrier.subresourceRange = {VK_IMAGE_ASPECT_COLOR_BIT, 0, 1, 0, 1};
    context.Function<PFN_vkCmdPipelineBarrier>("vkCmdPipelineBarrier")(commands, VK_PIPELINE_STAGE_ALL_COMMANDS_BIT, VK_PIPELINE_STAGE_ALL_COMMANDS_BIT, 0, 0, nullptr, 0, nullptr, 1, &barrier);
}

std::vector<std::uint32_t> resolvedTexels(const AgcDriver::Graphics::Context& context, VkImage image, std::uint32_t side) {
    AgcDriver::Graphics::ColorTarget single{};
    single.extent = {side, side};
    single.format = VK_FORMAT_R8G8B8A8_UNORM;
    single.elementBytes = 4;
    single.samples = 1;
    single.bytes = static_cast<std::uint64_t>(side) * side * 4u;
    AgcDriver::Graphics::RenderTarget resolved(context, single, false);
    AgcDriver::Graphics::Buffer readback(context, static_cast<std::size_t>(single.bytes), VK_BUFFER_USAGE_TRANSFER_DST_BIT);
    AgcDriver::Graphics::CommandBatch batch(context);
    imageBarrier(context, batch.Handle(), image, VK_IMAGE_LAYOUT_GENERAL, VK_ACCESS_MEMORY_WRITE_BIT, VK_ACCESS_TRANSFER_READ_BIT);
    imageBarrier(context, batch.Handle(), resolved.Image(), VK_IMAGE_LAYOUT_UNDEFINED, 0, VK_ACCESS_TRANSFER_WRITE_BIT);
    VkImageResolve region{};
    region.srcSubresource = {VK_IMAGE_ASPECT_COLOR_BIT, 0, 0, 1};
    region.dstSubresource = region.srcSubresource;
    region.extent = {side, side, 1};
    context.Function<PFN_vkCmdResolveImage>("vkCmdResolveImage")(batch.Handle(), image, VK_IMAGE_LAYOUT_GENERAL, resolved.Image(), VK_IMAGE_LAYOUT_GENERAL, 1, &region);
    imageBarrier(context, batch.Handle(), resolved.Image(), VK_IMAGE_LAYOUT_GENERAL, VK_ACCESS_TRANSFER_WRITE_BIT, VK_ACCESS_TRANSFER_READ_BIT);
    VkBufferImageCopy copy{};
    copy.imageSubresource = region.dstSubresource;
    copy.imageExtent = region.extent;
    context.Function<PFN_vkCmdCopyImageToBuffer>("vkCmdCopyImageToBuffer")(batch.Handle(), resolved.Image(), VK_IMAGE_LAYOUT_GENERAL, readback.Handle(), 1, &copy);
    AgcDriver::Graphics::RecordMemoryBarrier(context, batch.Handle(), VK_PIPELINE_STAGE_TRANSFER_BIT, VK_PIPELINE_STAGE_HOST_BIT, VK_ACCESS_TRANSFER_WRITE_BIT, VK_ACCESS_HOST_READ_BIT);
    batch.SubmitAndWait();
    readback.Invalidate();
    std::vector<std::uint32_t> texels(static_cast<std::size_t>(side) * side);
    std::memcpy(texels.data(), readback.Bytes().data(), texels.size() * sizeof(std::uint32_t));
    return texels;
}

bool testUntouchedGpuOwner(const std::filesystem::path& directory) {
    std::unique_ptr<AgcDriver::VulkanDevice> device;
    try {
        device = std::make_unique<AgcDriver::VulkanDevice>();
    } catch (const AgcDriver::VulkanUnavailable& error) {
        if (std::getenv("ANYPS5_REQUIRE_VULKAN") != nullptr) throw;
        std::printf("skipped, no usable Vulkan device: %s\n", error.what());
        return false;
    }
    constexpr std::uint32_t Side = 256;
    constexpr std::size_t Bytes = 1u << 20u;
    constexpr std::uint32_t Drawn = 0x40404040u;
    auto* const block = allocate(Bytes);
    std::uintptr_t base = 0;
    std::size_t arenaSize = 0;
    GuestArena::GuestArenaRange_nid_postfix(&base, &arenaSize);
    FrameCaptureWriter writer(directory);
    writer.WriteRange(address(block), Bytes, FrameRangeKind::Watched, ReadWrite, FrameRangeAccess::Readable | FrameRangeAccess::Writable | FrameRangeAccess::Gpu);
    writer.Finish("{\"arena_base\":" + std::to_string(base) + "}");
    const FrameCaptureReader reader(directory);
    const auto skipped = restoreMemory(reader);
    check(skipped.bytes == 0, "the captured range was skipped");
    const auto context = AgcDriver::VulkanDeviceTestAccess::ContextOf(*device);
    AgcDriver::Graphics::ColorTarget target{};
    target.address = target.surfaceAddress = address(block);
    target.extent = target.surfaceExtent = {Side, Side};
    target.format = VK_FORMAT_R8G8B8A8_UNORM;
    target.elementBytes = 4;
    target.samples = 4;
    target.tileMode = AgcDriver::Graphics::ColorTileMode::RenderTarget;
    target.bytes = AgcDriver::Graphics::ColorTargetLayout(Side, Side, target.tileMode, target.elementBytes).Bytes();
    check(AgcDriver::Graphics::MultisampledColorBytes(target) == Bytes, "the multisampled colour target does not cover the captured range exactly");
    const auto bind = [&] {
        VkImage image = VK_NULL_HANDLE;
        std::lock_guard lock(AgcDriver::GuestMemory::GpuMutex());
        check(AgcDriver::Graphics::MultisampleTargetView(context, target, &image) != VK_NULL_HANDLE && image != VK_NULL_HANDLE, "the multisampled colour target has no view");
        device->SubmitRecorded(true);
        device->WaitIdle();
        return image;
    };
    const auto drawn = bind();
    {
        AgcDriver::Graphics::CommandBatch batch(context);
        imageBarrier(context, batch.Handle(), drawn, VK_IMAGE_LAYOUT_GENERAL, VK_ACCESS_MEMORY_WRITE_BIT, VK_ACCESS_TRANSFER_WRITE_BIT);
        VkClearColorValue clear{};
        clear.float32[0] = clear.float32[1] = clear.float32[2] = clear.float32[3] = 64.0f / 255.0f;
        const VkImageSubresourceRange whole{VK_IMAGE_ASPECT_COLOR_BIT, 0, 1, 0, 1};
        context.Function<PFN_vkCmdClearColorImage>("vkCmdClearColorImage")(batch.Handle(), drawn, VK_IMAGE_LAYOUT_GENERAL, &clear, 1, &whole);
        batch.SubmitAndWait();
    }
    const auto before = resolvedTexels(context, drawn, Side);
    check(std::ranges::all_of(before, [](std::uint32_t texel) { return texel == Drawn; }), "the colour drawn through Vulkan did not reach every sample");
    auto since = watchBaseline(reader, skipped);
    Runs changed;
    static_cast<void>(changedSince(address(block), Bytes, since, changed));
    check(changed.empty(), "a page under the GPU-only owner was written although only Vulkan drew into it");
    std::size_t owners = 0;
    std::exception_ptr failure;
    AgcDriverResidentOwnersOver_nid_no_patch(address(block), Bytes, true, &owners, &failure);
    rethrowDriverFailure(failure);
    check(owners == 1, "the multisampled colour target does not hold its results only on the GPU");
    const auto result = resetMemory(reader, skipped, since, ResetFault::None, false);
    check(result.retired.color >= 1, "the reset did not retire a GPU-only owner over pages nobody wrote");
    check(result.compared >= Bytes && result.rewritten == 0, "the reset did not compare the GPU-only owner's pages, or rewrote pages that matched the capture");
    AgcDriverResidentOwnersOver_nid_no_patch(address(block), Bytes, true, &owners, &failure);
    rethrowDriverFailure(failure);
    check(owners == 0, "a GPU-only owner over pages nobody wrote survived the reset");
    check(std::all_of(block, block + Bytes, [](std::byte value) { return value == std::byte{0}; }), "the reset changed the captured bytes under the GPU-only owner");
    const auto after = resolvedTexels(context, bind(), Side);
    check(std::ranges::all_of(after, [](std::uint32_t texel) { return texel == 0u; }), "the target bound again after the reset kept the samples drawn in the earlier pass");
    std::lock_guard lock(AgcDriver::GuestMemory::GpuMutex());
    AgcDriver::Graphics::ClearMultisampleTargets(context.device);
    return true;
}

void testWatchedExisting(const std::filesystem::path& directory) {
#ifdef __linux__
    constexpr std::size_t Size = 3u * 65536u;
    auto* bytes = static_cast<std::byte*>(GuestArena::GuestArenaAllocate_nid_postfix(Size, 65536));
    check(bytes != nullptr, "guest allocation failed");
    GuestArena::GuestArenaCommit_nid_postfix(bytes, Size, 0x04, Size);
    {
        GuestAllocations::Mutation mutation;
        mutation.Add(bytes, Size, true, true, true);
    }
    const auto watched = bytes + 65536 + 0x30;
    const std::size_t watchedBytes = 0x100;
    check(!GuestWriteWatch::GuestWriteWatchCovers_nid_postfix(address(watched), watchedBytes), "the writable mapping was already write-watched");
    std::uintptr_t base = 0;
    std::size_t arenaSize = 0;
    GuestArena::GuestArenaRange_nid_postfix(&base, &arenaSize);
    FrameCaptureWriter writer(directory);
    writer.WriteRange(address(watched), watchedBytes, FrameRangeKind::Watched, ReadWrite, FrameRangeAccess::Readable | FrameRangeAccess::Writable | FrameRangeAccess::Gpu);
    writer.Finish("{\"arena_base\":" + std::to_string(base) + "}");
    const FrameCaptureReader reader(directory);
    const auto skipped = restoreMemory(reader);
    check(skipped.bytes == 0, "a watched range on a writable mapping was skipped");
    check(GuestWriteWatch::GuestWriteWatchCovers_nid_postfix(address(watched), watchedBytes), "a watched range on an already writable mapping was not write-watched");
#else
    static_cast<void>(directory);
#endif
}

void testWatchedRestore(const std::filesystem::path& directory) {
#if defined(__linux__) || defined(__APPLE__)
    constexpr std::size_t Size = 65536;
    auto* page = static_cast<std::byte*>(GuestArena::GuestArenaAllocate_nid_postfix(Size, Size));
    check(page != nullptr, "guest reservation failed");
    GuestArena::GuestArenaRelease_nid_postfix(page, Size);
    std::uintptr_t base = 0;
    std::size_t arenaSize = 0;
    GuestArena::GuestArenaRange_nid_postfix(&base, &arenaSize);
    FrameCaptureWriter writer(directory);
    writer.WriteRange(address(page), Size, FrameRangeKind::Watched, ReadWrite, FrameRangeAccess::Readable | FrameRangeAccess::Writable | FrameRangeAccess::Gpu);
    writer.Finish("{\"arena_base\":" + std::to_string(base) + "}");
    const FrameCaptureReader reader(directory);
    const auto skipped = restoreMemory(reader);
    check(skipped.bytes == 0, "a watched range was skipped");
    check(GuestWriteWatch::GuestWriteWatchCovers_nid_postfix(address(page), Size), "the replay did not put a watched range under the write watch");
#else
    static_cast<void>(directory);
#endif
}

void testHostNeighbors(const std::filesystem::path& directory) {
#if defined(__linux__) || defined(__APPLE__)
    const auto page = static_cast<std::size_t>(sysconf(_SC_PAGESIZE));
    constexpr std::size_t ReservedPages = 256;
#ifdef __APPLE__
    void* const hint = reinterpret_cast<void*>(0x400000000000ull);
#else
    void* const hint = nullptr;
#endif
    void* mapped = mmap(hint, ReservedPages * page, PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANONYMOUS, -1, 0);
    check(mapped != MAP_FAILED, "host allocation failed");
    auto* occupied = static_cast<std::byte*>(mapped);
    auto* available = occupied + page;
    check(munmap(available, (ReservedPages - 1) * page) == 0, "host page release failed");
    std::uintptr_t base = 0;
    std::size_t arenaSize = 0;
    GuestArena::GuestArenaRange_nid_postfix(&base, &arenaSize);
    FrameCaptureWriter writer(directory);
    writer.WriteRange(address(occupied), page, FrameRangeKind::Host, ReadWrite, FrameRangeAccess::Readable | FrameRangeAccess::Writable);
    writer.WriteRange(address(available), page, FrameRangeKind::Host, ReadWrite, FrameRangeAccess::Readable | FrameRangeAccess::Writable | FrameRangeAccess::Gpu);
    writer.Finish("{\"arena_base\":" + std::to_string(base) + "}");
    const FrameCaptureReader reader(directory);
    const auto skipped = restoreMemory(reader);
    check(skipped.bytes == page, "an occupied CPU host range was not the only range skipped");
#else
    static_cast<void>(directory);
#endif
}

void testHostOrder(const std::filesystem::path& directory) {
#ifdef _WIN32
    constexpr std::size_t Granularity = 64u * 1024u;
    constexpr std::size_t Page = 4096u;
    void* region = VirtualAlloc(nullptr, 4 * Granularity, MEM_RESERVE | MEM_TOP_DOWN, PAGE_NOACCESS);
    check(region != nullptr, "host region reservation failed");
    const auto low = address(region);
    const auto high = low + 2 * Granularity;
    std::uintptr_t base = 0;
    std::size_t arenaSize = 0;
    GuestArena::GuestArenaRange_nid_postfix(&base, &arenaSize);
    FrameCaptureWriter writer(directory);
    writer.WriteRange(high, Page, FrameRangeKind::Host, ReadWrite, FrameRangeAccess::Readable | FrameRangeAccess::Writable);
    writer.WriteRange(low, Page, FrameRangeKind::Host, ReadWrite, FrameRangeAccess::Readable | FrameRangeAccess::Writable);
    writer.Finish("{\"arena_base\":" + std::to_string(base) + "}");
    const FrameCaptureReader reader(directory);
    check(VirtualFree(region, 0, MEM_RELEASE) != 0, "host region release failed");
    const auto skipped = restoreMemory(reader);
    check(skipped.bytes == 0, "a host range listed after a higher one was skipped");
    for (const auto page : {low, high}) {
        MEMORY_BASIC_INFORMATION info{};
        check(VirtualQuery(reinterpret_cast<const void*>(static_cast<std::uintptr_t>(page)), &info, sizeof(info)) != 0, "host range query failed");
        check(info.State == MEM_COMMIT, "a host range listed in descending order is not committed");
    }
#else
    static_cast<void>(directory);
#endif
}

std::uint64_t freeHostAddress(std::size_t bytes) {
    std::uintptr_t base = 0;
    std::size_t arenaSize = 0;
    GuestArena::GuestArenaRange_nid_postfix(&base, &arenaSize);
    check(arenaSize != 0, "the guest arena is not reserved");
    progress();
    constexpr std::size_t Span = std::size_t{1} << 30;
#ifdef _WIN32
    void* const reserved = VirtualAlloc(nullptr, Span, MEM_RESERVE, PAGE_NOACCESS);
    check(reserved != nullptr, "host reservation failed");
    check(VirtualFree(reserved, 0, MEM_RELEASE) != 0, "host reservation release failed");
#elif defined(__linux__)
    void* const reserved = mmap(nullptr, Span, PROT_NONE, MAP_PRIVATE | MAP_ANONYMOUS, -1, 0);
    check(reserved != MAP_FAILED, "host reservation failed");
    check(munmap(reserved, Span) == 0, "host reservation release failed");
#endif
#if defined(_WIN32) || defined(__linux__)
    const auto middle = address(reserved) + Span / 2;
    check(bytes <= Span / 2 && !GuestArena::GuestArenaContains_nid_postfix(reinterpret_cast<const void*>(static_cast<std::uintptr_t>(middle)), bytes), "the host reservation is inside the guest arena");
    return middle;
#else
    static_cast<void>(bytes);
    throw std::runtime_error("host ranges are replayed on Windows and Linux only");
#endif
}

constexpr std::uint32_t GpuReadWrite = FrameRangeAccess::Readable | FrameRangeAccess::Writable | FrameRangeAccess::Gpu | FrameRangeAccess::GpuWritable;

void testGpuHostRanges(const std::filesystem::path& directory, const std::vector<std::uint64_t>& addresses, std::uint32_t access = GpuReadWrite, bool recorded = true, bool expectGpuWritable = true) {
    constexpr std::uint64_t Bytes = 0x10000;
    std::uintptr_t base = 0;
    std::size_t arenaSize = 0;
    GuestArena::GuestArenaRange_nid_postfix(&base, &arenaSize);
    std::vector<std::vector<std::byte>> contents;
    FrameCaptureWriter writer(directory);
    for (std::size_t index = 0; index < addresses.size(); ++index) {
        auto& bytes = contents.emplace_back(Bytes);
        for (std::size_t at = 0; at < bytes.size(); ++at) bytes[at] = static_cast<std::byte>(at * 7 + index * 13 + 1);
        writer.WriteRange(addresses[index], Bytes, FrameRangeKind::Host, ReadWrite, access);
        writer.WriteSnapshot(addresses[index], bytes);
    }
    writer.Finish("{\"arena_base\":" + std::to_string(base) + (recorded ? ",\"gpu_write_access\" : 1}" : "}"));
    const FrameCaptureReader reader(directory);
    const auto skipped = restoreMemory(reader);
    check(skipped.bytes == 0, "a GPU-visible host range was skipped");
    for (std::size_t index = 0; index < addresses.size(); ++index) {
        check(std::memcmp(reinterpret_cast<const void*>(static_cast<std::uintptr_t>(addresses[index])), contents[index].data(), Bytes) == 0, "a GPU-visible host range does not hold its captured contents");
        const auto owner = GuestAllocations::GuestAllocationsLookup_nid_postfix(static_cast<std::uintptr_t>(addresses[index]), false);
        check(owner != nullptr && owner->address <= addresses[index] && addresses[index] + Bytes <= owner->address + owner->bytes && owner->gpu, "a restored GPU-visible host range has no GPU owner");
        check(owner->readable == ((access & FrameRangeAccess::Readable) != 0) && owner->writable == ((access & FrameRangeAccess::Writable) != 0), "a restored GPU-visible host range lost its CPU access");
        check(owner->gpuWritable == expectGpuWritable, expectGpuWritable ? "a restored GPU-visible host range has no writable GPU owner" : "a restored GPU-read-only host range became GPU-writable");
    }
}

std::uint64_t arenaHostAddress() {
    constexpr std::size_t Bytes = 0x10000;
    auto* const reserved = GuestArena::GuestArenaAllocate_nid_postfix(Bytes, 65536);
    check(reserved != nullptr, "guest allocation failed");
    GuestArena::GuestArenaRelease_nid_postfix(reserved, Bytes);
    return address(reserved);
}

void testMapperHostRange(const std::filesystem::path& directory) {
    testGpuHostRanges(directory, {arenaHostAddress()});
}

void testGpuWriteAccess(const std::filesystem::path& directory, const std::string& mode) {
    if (mode == "gpu_only_range") testGpuHostRanges(directory, {arenaHostAddress()}, FrameRangeAccess::Gpu | FrameRangeAccess::GpuWritable);
    else if (mode == "gpu_read_only_range") testGpuHostRanges(directory, {arenaHostAddress()}, FrameRangeAccess::Readable | FrameRangeAccess::Gpu, true, false);
    else testGpuHostRanges(directory, {arenaHostAddress()}, FrameRangeAccess::Gpu, false, true);
}

void testRecordedGpuWriteAccess(const std::filesystem::path& directory) {
    constexpr std::size_t Size = 1u << 20;
    auto* const gpuOnly = static_cast<std::byte*>(GuestArena::GuestArenaAllocate_nid_postfix(Size, 65536));
    auto* const gpuReadOnly = static_cast<std::byte*>(GuestArena::GuestArenaAllocate_nid_postfix(Size, 65536));
    check(gpuOnly != nullptr && gpuReadOnly != nullptr, "guest allocation failed");
    GuestArena::GuestArenaCommit_nid_postfix(gpuOnly, Size, 0x04, Size);
    GuestArena::GuestArenaCommit_nid_postfix(gpuReadOnly, Size, 0x04, Size);
    {
        GuestAllocations::Mutation mutation;
        mutation.Add(gpuOnly, Size, false, false, true, true);
        mutation.Add(gpuReadOnly, Size, true, false, true, false);
    }
    auto* recorder = AgcDriver::FrameRecorder::Active();
    check(recorder != nullptr, "frame recorder is disabled");
    recorder->FrameBoundary();
    recorder->FrameBoundary();
    const FrameCaptureReader reader(directory);
    check(reader.Header().find("\"gpu_write_access\":1") != std::string::npos, "the capture header does not say that it records GPU write access");
    const auto accessAt = [&](const std::byte* pointer) {
        for (const auto& chunk : reader.Chunks()) {
            if (chunk.kind == FrameMemoryKind::Range && chunk.address <= address(pointer) && address(pointer) < chunk.address + chunk.bytes) return chunk.access;
        }
        throw std::runtime_error("an allocation is not among the captured ranges");
    };
    check(accessAt(gpuOnly) == (FrameRangeAccess::Gpu | FrameRangeAccess::GpuWritable), "a GPU-only allocation was not recorded as GPU-writable without CPU access");
    check(accessAt(gpuReadOnly) == (FrameRangeAccess::Readable | FrameRangeAccess::Gpu), "a GPU-read-only allocation was not recorded as GPU-read-only");
}

void testRecordedAccessUpgrade(const std::filesystem::path& directory) {
    constexpr std::size_t Size = 1u << 20;
    auto* const bytes = static_cast<std::byte*>(GuestArena::GuestArenaAllocate_nid_postfix(Size, 65536));
    check(bytes != nullptr, "guest allocation failed");
    GuestArena::GuestArenaCommit_nid_postfix(bytes, Size, 0x04, Size);
    {
        GuestAllocations::Mutation mutation;
        mutation.Add(bytes, Size, true, false, true, false);
    }
    auto* recorder = AgcDriver::FrameRecorder::Active();
    check(recorder != nullptr, "frame recorder is disabled");
    recorder->FrameBoundary();
    {
        GuestAllocations::Mutation mutation;
        mutation.Protect(bytes, Size, true, true, true, true, [] {});
    }
    recorder->FrameBoundary();
    const FrameCaptureReader reader(directory);
    std::size_t matches = 0;
    for (const auto& chunk : reader.Chunks()) {
        if (chunk.kind != FrameMemoryKind::Range || chunk.address > address(bytes) || address(bytes) >= chunk.address + chunk.bytes) continue;
        ++matches;
        check(chunk.access == GpuReadWrite, "a range that became GPU-writable during the capture keeps its old access");
    }
    check(matches == 1, "an access upgrade did not merge into the captured range");
}

void testUnregisteredRange(const std::filesystem::path& directory) {
    constexpr std::size_t Size = 65536;
    auto* const bytes = static_cast<std::byte*>(GuestArena::GuestArenaAllocate_nid_postfix(Size, 65536));
    check(bytes != nullptr, "guest allocation failed");
    GuestArena::GuestArenaCommit_nid_postfix(bytes, Size, 0x04, Size);
    std::fill_n(bytes, Size, std::byte{0x55});
    std::uintptr_t base = 0;
    std::size_t arenaSize = 0;
    GuestArena::GuestArenaRange_nid_postfix(&base, &arenaSize);
    FrameCaptureWriter writer(directory);
    writer.WriteRange(address(bytes), Size, FrameRangeKind::Host, ReadWrite, GpuReadWrite);
    writer.Finish("{\"arena_base\":" + std::to_string(base) + ",\"gpu_write_access\":1}");
    const FrameCaptureReader reader(directory);
    bool refused = false;
    try {
        restoreMemory(reader);
    } catch (const std::runtime_error&) {
        refused = true;
    }
    check(refused, "a GPU range over a writable mapping without a guest allocation was accepted");
    check(std::all_of(bytes, bytes + Size, [](std::byte value) { return value == std::byte{0x55}; }), "a writable mapping without a guest allocation was overwritten");
}

void testGpuWriteHeader() {
    check(recordedGpuWrites(R"({"gpu_write_access" : 1})"), "spaced GPU write metadata was ignored");
    check(recordedGpuWrites("{\n\"gpu_write_access\"\t:\r1\n}"), "formatted GPU write metadata was ignored");
    check(recordedGpuWrites(R"({"\u0067pu_write_access":1})"), "escaped GPU write metadata was ignored");
    check(!recordedGpuWrites(R"({"gpu_wri\te_access":1})"), "short JSON escape selected the permission policy");
    check(!recordedGpuWrites(R"({"env":{"gpu_write_access":1}})"), "nested metadata selected the permission policy");
    check(!recordedGpuWrites(R"({"warning":"\"gpu_write_access\":1"})"), "string contents selected the permission policy");
    check(!recordedGpuWrites("{}") && !recordedGpuWrites(R"({"gpu_write_access":0})"), "legacy metadata was not recognized");
    for (const auto* header : {"", R"({"gpu_write_access":10})", R"({"gpu_write_access":true})", R"({"gpu_write_access":"1"})", R"({"gpu_write_access":1,"gpu_write_access":0})"}) {
        bool refused = false;
        try {
            recordedGpuWrites(header);
        } catch (const std::runtime_error&) {
            refused = true;
        }
        check(refused, "invalid GPU write metadata was accepted");
    }
}

void testOverlappingRangeAccess(const std::filesystem::path& directory, bool reverse) {
    constexpr std::size_t Size = 65536;
    auto* const bytes = allocate(Size, false);
    std::fill_n(bytes, Size, std::byte{0x55});
    std::uintptr_t base = 0;
    std::size_t arenaSize = 0;
    GuestArena::GuestArenaRange_nid_postfix(&base, &arenaSize);
    FrameCaptureWriter writer(directory);
    const auto write = [&](bool tail) {
        writer.WriteRange(address(bytes) + (tail ? Size / 2 : 0), tail ? Size / 2 : Size, FrameRangeKind::Watched, ReadWrite,
                          tail ? FrameRangeAccess::Readable | FrameRangeAccess::Gpu : GpuReadWrite);
    };
    write(reverse);
    write(!reverse);
    writer.Finish("{\"arena_base\":" + std::to_string(base) + ",\"gpu_write_access\" : 1}");
    const FrameCaptureReader reader(directory);
    bool refused = false;
    try {
        restoreMemory(reader);
    } catch (const std::runtime_error& error) {
        refused = std::string_view(error.what()) == "frame replay: overlapping captured ranges";
    }
    check(refused, "overlapping range permissions were accepted");
    check(std::all_of(bytes, bytes + Size, [](std::byte value) { return value == std::byte{0x55}; }), "overlap validation changed memory");
    const auto owner = GuestAllocations::GuestAllocationsLookup_nid_postfix(address(bytes), false);
    check(owner != nullptr && !owner->gpu, "overlap validation changed owner permissions");
}

void testRegisteredRangeAccess(const std::filesystem::path& directory) {
    constexpr std::size_t Size = 65536;
    auto* const bytes = allocate(Size, false);
    const std::vector<std::byte> captured(Size, std::byte{0x3c});
    std::uintptr_t base = 0;
    std::size_t arenaSize = 0;
    GuestArena::GuestArenaRange_nid_postfix(&base, &arenaSize);
    FrameCaptureWriter writer(directory);
    writer.WriteRange(address(bytes), Size, FrameRangeKind::Watched, ReadWrite, GpuReadWrite);
    writer.WriteSnapshot(address(bytes), captured);
    writer.Finish("{\"arena_base\":" + std::to_string(base) + ",\"gpu_write_access\":1}");
    const FrameCaptureReader reader(directory);
    const auto skipped = restoreMemory(reader);
    check(skipped.bytes == 0, "a GPU range over a registered allocation was skipped");
    check(std::equal(captured.begin(), captured.end(), bytes), "a registered allocation does not hold its captured contents");
    const auto owner = GuestAllocations::GuestAllocationsLookup_nid_postfix(reinterpret_cast<std::uintptr_t>(bytes), false);
    check(owner != nullptr && owner->gpu && owner->gpuWritable, "a registered allocation did not gain the captured GPU write access");
}

void testHostOwner(const std::filesystem::path& directory) {
    testGpuHostRanges(directory, {freeHostAddress(0x10000)});
}

void testUnsortedHostRanges(const std::filesystem::path& directory) {
    const auto first = freeHostAddress(0x40000);
    testGpuHostRanges(directory, {first + 0x20000, first});
}

void testUnwatched() {
    auto* recorder = AgcDriver::FrameRecorder::Active();
    check(recorder != nullptr, "frame recorder is disabled");
    try {
        recorder->FrameBoundary();
    } catch (const std::runtime_error& error) {
        check(std::string_view(error.what()).find("write watch is unavailable") != std::string_view::npos, "a capture without the write watch failed for another reason");
        return;
    }
    check(false, "a capture started without the write watch");
}

std::uint64_t mapperAddress() {
    std::uintptr_t window = 0;
    std::size_t windowBytes = 0;
    int error = 0;
    GuestArena::GuestArenaMapperWindow_nid_no_patch(&window, &windowBytes, &error);
    check(window != 0 && windowBytes != 0, "the mapper window is not reserved");
    return window + windowBytes / 2;
}

bool testMapperWindowDeltas(const std::filesystem::path& directory, bool watched) {
    constexpr std::size_t Size = 1u << 20;
    constexpr std::size_t AddedBytes = FrameCaptureWriter::BlockBytes;
    constexpr std::size_t TotalBytes = Size + AddedBytes;
    constexpr std::size_t Page = 4096;
    auto* const memory = reinterpret_cast<std::byte*>(static_cast<std::uintptr_t>(mapperAddress()));
    auto* const added = memory + Size;
    const auto configureWatch = [&](std::byte* range, std::size_t bytes) {
#ifdef __linux__
        if (watched) GuestWriteWatch::GuestWriteWatchRegister_nid_postfix(range, bytes);
#endif
        if (watched) {
            if (!AgcDriver::GuestMemory::Watched(address(range), bytes)) return false;
        } else if (AgcDriver::GuestMemory::Watched(address(range), bytes)) {
            check(AgcDriver::GuestMemory::ImportWatched(address(range), bytes, [] { return true; }, false), "unwatching the mapper window range failed");
        }
        check(AgcDriver::GuestMemory::Watched(address(range), bytes) == watched, "the mapper window range has the wrong write-watch state");
        return true;
    };
    GuestArena::MapperAccess access;
    GuestArena::GuestArenaCommit_nid_postfix(memory, Size, 0x04, Size);
    if (!configureWatch(memory, Size)) return false;
    {
        GuestAllocations::Mutation mutation;
        mutation.Add(memory + 17, Size - 34, true, true, true, true);
        mutation.Add(memory + 3, 5, true, true, true, true);
    }
    std::fill_n(memory, Size, std::byte{0x11});
    auto* const early = memory + 3 * Page;
    auto* const late = memory + 9 * Page;
    auto* const reused = memory + 12 * Page;
    auto* recorder = AgcDriver::FrameRecorder::Active();
    check(recorder != nullptr, "frame recorder is disabled");
    Shader shader{};
    shader.file_header = 0x34333231u;
    shader.version = 0x18u;
    shader.header_size = sizeof(Shader);
    shader.shader_size = Page;
    shader.code = reused;
    recorder->FrameBoundary();
    recorder->RegisterShader(&shader);
    memory[17] = std::byte{0x41};
    memory[Size - 18] = std::byte{0x42};
    memory[3] = std::byte{0x43};
    memory[7] = std::byte{0x44};
    std::fill_n(early, Page, std::byte{0x5a});
    GuestArena::GuestArenaCommit_nid_postfix(added, AddedBytes, 0x04, AddedBytes);
    check(configureWatch(added, AddedBytes), "the late mapper window range could not configure its write-watch state");
    {
        GuestAllocations::Mutation mutation;
        mutation.Add(added + 23, AddedBytes - 46, true, true, true, true);
    }
    std::fill_n(added, AddedBytes, std::byte{0x22});
    recorder->Suspend([] {});
    std::fill_n(late, Page, std::byte{0x6b});
    std::fill_n(reused, Page, std::byte{0x7c});
    added[23] = std::byte{0x51};
    added[AddedBytes - 24] = std::byte{0x52};
    std::fill_n(added + Page, Page, std::byte{0x33});
    recorder->Suspend([] {});
    std::fill_n(reused, Page, std::byte{0x11});
    recorder->RegisterShader(&shader);
    recorder->FrameBoundary();
    const FrameCaptureReader reader(directory);
    std::vector<std::byte> replayed(TotalBytes);
    const auto apply = [&](const FrameMemoryChunk& chunk) {
        const auto begin = std::max(address(memory), chunk.address);
        const auto end = std::min(address(memory) + TotalBytes, chunk.address + chunk.bytes);
        if (begin >= end) return;
        const auto data = reader.Read(chunk);
        std::memcpy(replayed.data() + (begin - address(memory)), data.data() + (begin - chunk.address), end - begin);
    };
    for (const auto& chunk : reader.Chunks()) {
        if (chunk.kind == FrameMemoryKind::Snapshot) apply(chunk);
    }
    const auto holds = [&](const std::byte* page, std::byte value) {
        const auto offset = static_cast<std::size_t>(page - memory);
        return std::all_of(replayed.begin() + offset, replayed.begin() + offset + Page, [&](std::byte byte) { return byte == value; });
    };
    std::size_t suspends = 0;
    std::size_t registrations = 0;
    for (const auto& call : reader.Calls()) {
        if (call.kind == FrameCallKind::Memory) {
            for (const auto& chunk : reader.Chunks()) {
                if (chunk.kind == FrameMemoryKind::Delta && chunk.group == call.values.at(0)) apply(chunk);
            }
        }
        if (call.kind == FrameCallKind::RegisterShader) {
            ++registrations;
            check(holds(reused, std::byte{0x11}), "shader registration sees stale host code after an ordinary delta");
        }
        if (call.kind == FrameCallKind::Suspend) {
            ++suspends;
            check(holds(early, std::byte{0x5a}), "early host store missing at suspend");
            check(replayed[17] == std::byte{0x41} && replayed[Size - 18] == std::byte{0x42}, "partial boundary stores missing at suspend");
            check(replayed[3] == std::byte{0x43} && replayed[7] == std::byte{0x44}, "sub-page range stores missing at suspend");
            check(replayed[Size + 23] == static_cast<std::byte>(suspends == 1 ? 0x22 : 0x51), "late leading boundary missing at suspend");
            check(replayed[TotalBytes - 24] == static_cast<std::byte>(suspends == 1 ? 0x22 : 0x52), "late trailing boundary missing at suspend");
            check(holds(late, static_cast<std::byte>(suspends == 1 ? 0x11 : 0x6b)), "late host store has wrong suspend timing");
            check(holds(reused, static_cast<std::byte>(suspends == 1 ? 0x11 : 0x7c)), "temporary host code has wrong suspend timing");
        }
    }
    check(suspends == 2 && registrations == 2, "capture checkpoints missing");
    check(holds(reused, std::byte{0x11}), "restored host code missing at final boundary");
    check(holds(added + Page, std::byte{0x33}), "late host store missing at final boundary");
    return true;
}

std::uint64_t groupBeforeSuspend(const FrameCaptureReader& reader, std::size_t index) {
    const FrameCall* previous = nullptr;
    for (const auto& call : reader.Calls()) {
        if (call.kind == FrameCallKind::Suspend) {
            if (index == 0) return previous != nullptr && previous->kind == FrameCallKind::Memory ? previous->values.at(0) : 0;
            --index;
        }
        previous = &call;
    }
    return 0;
}

void testMapperWindowEdgeSettlement(const std::filesystem::path& directory) {
    using AgcDriver::DriverDetail::DriverTestAccess;
    constexpr std::size_t Size = 65536;
    GuestArena::MapperAccess access;
    auto* memory = reinterpret_cast<std::byte*>(static_cast<std::uintptr_t>(mapperAddress()));
    GuestArena::GuestArenaCommit_nid_postfix(memory, Size, ReadWrite, Size);
    if (AgcDriver::GuestMemory::Watched(address(memory), Size)) {
        check(AgcDriver::GuestMemory::ImportWatched(address(memory), Size, [] { return true; }, false), "unwatching edge memory failed");
    }
    {
        GuestAllocations::Mutation mutation;
        mutation.Add(memory + 3, 5, true, true, true, true);
    }
    std::fill_n(memory + 3, 5, std::byte{0x11});
    auto* recorder = AgcDriver::FrameRecorder::Active();
    check(recorder != nullptr, "frame recorder is disabled");
    recorder->FrameBoundary();
    recorder->Suspend([] {});
    memory[3] = std::byte{0x42};
    const auto settlementEdge = address(memory + 3);
    const auto serial = DriverTestAccess::Accept();
    recorder->SetSettlementWaitObserverForTest([&] {
        memory[4] = std::byte{0x73};
        DriverTestAccess::Complete(serial);
    });
    recorder->Suspend([] {});
    recorder->SetSettlementWaitObserverForTest({});
    recorder->FrameBoundary();
    const FrameCaptureReader reader(directory);
    const auto group = groupBeforeSuspend(reader, 1);
    check(group != 0, "edge-only delta missing before the second suspend");
    const auto call = std::ranges::find_if(reader.Calls(), [&](const auto& entry) {
        return entry.kind == FrameCallKind::Memory && entry.values.at(0) == group;
    });
    check(call != reader.Calls().end() && call->accepted == serial && call->completed == serial, "edge-only delta has unsettled serials");
    for (const auto& chunk : reader.Chunks()) {
        if (chunk.kind != FrameMemoryKind::Delta || chunk.group != group || chunk.address != settlementEdge) continue;
        const auto bytes = reader.Read(chunk);
        check(bytes.size() >= 2 && bytes[0] == std::byte{0x42} && bytes[1] == std::byte{0x73}, "edge delta has pre-settlement bytes");
        return;
    }
    check(false, "settled edge missing from suspend delta");
}

void testMapperWindowPageSettlement(const std::filesystem::path& directory) {
    using AgcDriver::DriverDetail::DriverTestAccess;
    constexpr std::size_t Size = 65536;
    constexpr std::size_t Page = 4096;
    GuestArena::MapperAccess access;
    auto* memory = reinterpret_cast<std::byte*>(static_cast<std::uintptr_t>(mapperAddress()));
    GuestArena::GuestArenaCommit_nid_postfix(memory, Size, ReadWrite, Size);
    if (AgcDriver::GuestMemory::Watched(address(memory), Size)) {
        check(AgcDriver::GuestMemory::ImportWatched(address(memory), Size, [] { return true; }, false), "unwatching page memory failed");
    }
    {
        GuestAllocations::Mutation mutation;
        mutation.Add(memory, Page, true, true, true, true);
    }
    std::fill_n(memory, Page, std::byte{0x11});
    auto* recorder = AgcDriver::FrameRecorder::Active();
    check(recorder != nullptr, "frame recorder is disabled");
    recorder->FrameBoundary();
    recorder->Suspend([] {});
    const auto serial = DriverTestAccess::Accept();
    recorder->SetSettlementWaitObserverForTest([&] {
        std::fill_n(memory, Page, std::byte{0x73});
        DriverTestAccess::Complete(serial);
    });
    recorder->FrameBoundary();
    recorder->SetSettlementWaitObserverForTest({});
    const FrameCaptureReader reader(directory);
    const auto& calls = reader.Calls();
    const auto end = std::ranges::find_if(calls, [](const auto& call) { return call.kind == FrameCallKind::End; });
    check(end != calls.end() && end != calls.begin(), "missing final capture boundary");
    const auto& call = *std::prev(end);
    check(call.kind == FrameCallKind::Memory && call.accepted == serial && call.completed == serial, "missing settled delta before the final boundary");
    for (const auto& chunk : reader.Chunks()) {
        if (chunk.kind != FrameMemoryKind::Delta || chunk.group != call.values.at(0) || chunk.address != address(memory) || chunk.bytes != Page) continue;
        check(std::ranges::all_of(reader.Read(chunk), [](auto byte) { return byte == std::byte{0x73}; }), "final delta holds pre-settlement page bytes");
        return;
    }
    check(false, "final delta omitted the completed page write");
}

bool testMapperWindowTrappedStall(const std::filesystem::path& directory) {
    using AgcDriver::DriverDetail::DriverTestAccess;
    constexpr std::size_t Size = 65536;
    constexpr std::size_t Page = 4096;
    auto* memory = reinterpret_cast<std::byte*>(static_cast<std::uintptr_t>(mapperAddress()));
    GuestArena::MapperAccess access;
    GuestArena::GuestArenaCommit_nid_postfix(memory, Size, ReadWrite, Size);
    GuestWriteWatch::GuestWriteWatchRegister_nid_postfix(memory, Size);
    if (!GuestWriteWatch::GuestWriteWatchCovers_nid_postfix(address(memory), Page)) return false;
    {
        GuestAllocations::Mutation mutation;
        mutation.Add(memory, Page, true, true, true, true);
    }
    static std::atomic<bool> resolved{false};
    if (!GuestWriteWatch::GuestWriteWatchSetReadTrapResolver_nid_postfix([](std::uintptr_t begin, std::uintptr_t end) {
            resolved.store(true);
            GuestWriteWatch::GuestWriteWatchReleaseReads_nid_postfix(begin, end - begin);
        })) return false;
    auto* recorder = AgcDriver::FrameRecorder::Active();
    check(recorder != nullptr, "frame recorder is disabled");
    recorder->FrameBoundary();
    check(GuestWriteWatch::GuestWriteWatchTrapReads_nid_postfix(address(memory), Page), "could not trap the captured Host page");
    const auto serial = DriverTestAccess::Accept();
    recorder->FrameBoundary();
    DriverTestAccess::Complete(serial);
    GuestWriteWatch::GuestWriteWatchReleaseReads_nid_postfix(address(memory), Page);
    const FrameCaptureReader reader(directory);
    check(!resolved.load(), "capture entered the read-trap resolver during a stalled submission");
    check(reader.Header().find("made no progress") != std::string::npos, "capture missed the stalled submission");
    return true;
}

void testMapperWindowAccessUpgrade(const std::filesystem::path& directory) {
    constexpr std::size_t Size = 65536;
    GuestArena::MapperAccess access;
    auto* memory = reinterpret_cast<std::byte*>(static_cast<std::uintptr_t>(mapperAddress()));
    GuestArena::GuestArenaCommit_nid_postfix(memory, Size, ReadWrite, Size);
    if (AgcDriver::GuestMemory::Watched(address(memory), Size)) {
        check(AgcDriver::GuestMemory::ImportWatched(address(memory), Size, [] { return true; }, false), "unwatching upgrade memory failed");
    }
    auto* begin = memory + 4096 + 3;
    constexpr auto bytes = Size - 2 * 4096 - 6;
    {
        GuestAllocations::Mutation mutation;
        mutation.Add(memory, Size, true, true, false, false);
    }
    std::fill_n(memory, Size, std::byte{0x11});
    auto* recorder = AgcDriver::FrameRecorder::Active();
    check(recorder != nullptr, "frame recorder is disabled");
    recorder->FrameBoundary();
    {
        GuestAllocations::Mutation mutation;
        mutation.Protect(begin, bytes, true, true, true, true, [] {});
    }
    std::fill_n(begin, bytes, std::byte{0});
    recorder->Suspend([] {});
    begin[-1] = std::byte{0x84};
    begin[bytes] = std::byte{0x95};
    begin[0] = std::byte{0x42};
    begin[4096] = std::byte{0x53};
    begin[bytes - 1] = std::byte{0x64};
    recorder->Suspend([] {});
    recorder->FrameBoundary();
    const FrameCaptureReader reader(directory);
    validateRangeOverlaps(reader);
    bool upgraded = false;
    std::uint64_t cpuBytes = 0;
    for (const auto& chunk : reader.Chunks()) {
        if (chunk.address >= address(memory + Size) || chunk.address + chunk.bytes <= address(memory)) continue;
        if (chunk.kind == FrameMemoryKind::Range && (chunk.access & FrameRangeAccess::Gpu) != 0) {
            check(chunk.address == address(begin) && chunk.bytes == bytes, "GPU permissions extend beyond the upgraded slice");
            upgraded = true;
        } else if (chunk.kind == FrameMemoryKind::Range) {
            check(chunk.access == (FrameRangeAccess::Readable | FrameRangeAccess::Writable), "CPU-only neighbor permissions changed");
            cpuBytes += chunk.bytes;
        }
        if (chunk.kind == FrameMemoryKind::Delta) {
            const auto low = address(begin) & ~std::uint64_t{4095};
            const auto high = (address(begin + bytes) + 4095) & ~std::uint64_t{4095};
            const bool slice = chunk.address >= address(begin) && chunk.address + chunk.bytes <= address(begin + bytes);
            const bool lowEdge = chunk.address >= low && chunk.address + chunk.bytes <= address(begin);
            const bool highEdge = chunk.address >= address(begin + bytes) && chunk.address + chunk.bytes <= high;
            check(slice || lowEdge || highEdge, "delta includes a CPU-only neighbor page the upgraded slice does not share");
        }
    }
    check(upgraded && cpuBytes == Size - bytes, "missing range metadata after the slice upgrade");
    std::vector<std::byte> window(Size, std::byte{0x11});
    for (const auto& chunk : reader.Chunks()) {
        if (chunk.kind != FrameMemoryKind::Delta || chunk.address >= address(memory + Size) || chunk.address + chunk.bytes <= address(memory)) continue;
        const auto first = std::max(chunk.address, address(memory));
        const auto end = std::min(chunk.address + chunk.bytes, address(memory + Size));
        const auto data = reader.Read(chunk);
        std::copy_n(data.begin() + (first - chunk.address), end - first, window.begin() + (first - address(memory)));
    }
    check(std::equal(window.begin(), window.end(), memory), "the deltas do not replay the CPU stores to the slice and its CPU-only neighbors");
    std::vector<std::byte> replayed(bytes, std::byte{0x11});
    for (std::size_t suspend = 0; suspend < 2; ++suspend) {
        const auto group = groupBeforeSuspend(reader, suspend);
        check(group != 0, "upgraded host range missing a suspend delta");
        for (const auto& chunk : reader.Chunks()) {
            if (chunk.kind != FrameMemoryKind::Delta || chunk.group != group) continue;
            const auto first = std::max(chunk.address, address(begin));
            const auto end = std::min(chunk.address + chunk.bytes, address(begin) + bytes);
            if (first >= end) continue;
            const auto data = reader.Read(chunk);
            std::copy_n(data.begin() + (first - chunk.address), end - first, replayed.begin() + (first - address(begin)));
        }
        if (suspend == 0) check(std::ranges::all_of(replayed, [](auto byte) { return byte == std::byte{0}; }), "upgrade delta did not clear the captured range");
        else check(std::equal(replayed.begin(), replayed.end(), begin), "upgraded page or boundary writes missing");
    }
}

std::atomic<std::uint32_t*> pendingResult{nullptr};

void storePendingResult(std::uint64_t begin, std::size_t bytes) {
    auto* const result = pendingResult.load();
    if (result == nullptr || begin >= address(result) + sizeof(std::uint32_t) || address(result) >= begin + bytes) return;
    *result = 1;
    pendingResult = nullptr;
}

std::vector<std::uint64_t> deltaGroupsHolding(const FrameCaptureReader& reader, const std::byte* page) {
    std::vector<std::uint64_t> groups;
    for (const auto& chunk : reader.Chunks()) {
        if (chunk.kind != FrameMemoryKind::Delta || chunk.address >= address(page) + 4096 || address(page) >= chunk.address + chunk.bytes) continue;
        if (std::find(groups.begin(), groups.end(), chunk.group) == groups.end()) groups.push_back(chunk.group);
    }
    return groups;
}

void testPagesCollectedOnce(const std::filesystem::path& directory) {
    constexpr std::size_t Size = 1u << 20;
    constexpr std::size_t Page = 4096;
    auto* bytes = allocate(Size);
    std::fill_n(bytes, Size, std::byte{0});
    auto* x = bytes + 2 * FrameCaptureWriter::BlockBytes;
    auto* y = bytes + 4 * FrameCaptureWriter::BlockBytes;
    auto* shader = reinterpret_cast<Shader*>(x + 2 * Page);
    *shader = {};
    shader->file_header = 0x34333231u;
    shader->version = 0x18u;
    shader->header_size = sizeof(Shader);
    auto* recorder = AgcDriver::FrameRecorder::Active();
    check(recorder != nullptr, "frame recorder is disabled");
    recorder->FrameBoundary();
    std::fill_n(x, Page, std::byte{0x31});
    recorder->Suspend([] {});
    std::fill_n(x + FrameCaptureWriter::BlockBytes, Page, std::byte{0x4d});
    recorder->RegisterShader(shader);
    recorder->RegisterShader(shader);
    auto* late = allocate(Size);
    std::fill_n(late, Size, std::byte{0});
    auto* lateSource = late + 2 * FrameCaptureWriter::BlockBytes;
    std::fill_n(lateSource, Page, std::byte{0x57});
    std::fill_n(y, Page, std::byte{0x65});
    recorder->Suspend([] {});
    recorder->Suspend([] {});
    recorder->FrameBoundary();
    const FrameCaptureReader reader(directory);
    const auto first = groupBeforeSuspend(reader, 0);
    const auto second = groupBeforeSuspend(reader, 1);
    check(first != 0 && second != 0, "the CPU writes before the first two suspend points are not in memory deltas");
    std::string failures;
    const auto expectOnce = [&](const std::byte* page, std::uint64_t group, const char* name) {
        const auto groups = deltaGroupsHolding(reader, page);
        if (groups == std::vector<std::uint64_t>{group}) return;
        failures += std::string(failures.empty() ? "" : "; ") + name + (groups.empty() ? " is in no memory delta" : " is in memory delta groups");
        for (const auto held : groups) failures += " " + std::to_string(held);
        failures += ", not only in group " + std::to_string(group);
    };
    expectOnce(x, first, "the page written before the first suspend point");
    expectOnce(y, second, "the page written before the second suspend point");
    expectOnce(lateSource, second, "the written page of the range committed during the capture");
    const auto& calls = reader.Calls();
    const auto registration = std::find_if(calls.begin(), calls.end(), [](const FrameCall& call) { return call.kind == FrameCallKind::RegisterShader; });
    if (registration == calls.end() || registration + 1 == calls.end() || (registration + 1)->kind != FrameCallKind::RegisterShader) failures += std::string(failures.empty() ? "" : "; ") + "the second registration of the shader collected its blocks again";
    if (!failures.empty()) throw std::runtime_error(failures);
}

void testPendingResultRead(const std::filesystem::path& directory) {
    constexpr std::size_t Size = 1u << 20;
    constexpr std::size_t Page = 4096;
    auto* bytes = allocate(Size);
    std::fill_n(bytes, Size, std::byte{0});
    auto* page = bytes + 2 * FrameCaptureWriter::BlockBytes;
    auto* result = reinterpret_cast<std::uint32_t*>(page + Page - sizeof(std::uint32_t));
    auto* recorder = AgcDriver::FrameRecorder::Active();
    check(recorder != nullptr, "frame recorder is disabled");
    recorder->FrameBoundary();
    struct FlushHookReset {
        ~FlushHookReset() {
            AgcDriver::GuestMemory::SetFlushHook(nullptr);
            pendingResult = nullptr;
        }
    } reset;
    AgcDriver::GuestMemory::SetFlushHook(&storePendingResult);
    std::fill_n(page, Page - sizeof(std::uint32_t), std::byte{0x3c});
    pendingResult = result;
    recorder->Suspend([] {});
    auto* late = allocate(Size);
    std::fill_n(late, Size, std::byte{0});
    auto* latePage = late + 2 * FrameCaptureWriter::BlockBytes;
    auto* lateResult = reinterpret_cast<std::uint32_t*>(latePage + Page - sizeof(std::uint32_t));
    std::fill_n(latePage, Page - sizeof(std::uint32_t), std::byte{0x3c});
    pendingResult = lateResult;
    recorder->Suspend([] {});
    recorder->FrameBoundary();
    AgcDriver::GuestMemory::SetFlushHook(nullptr);
    const FrameCaptureReader reader(directory);
    const auto first = groupBeforeSuspend(reader, 0);
    const auto second = groupBeforeSuspend(reader, 1);
    check(first != 0 && second != 0, "the CPU writes before the suspend points are not in memory deltas");
    std::string failures;
    const auto expectStored = [&](const std::uint32_t* word, std::uint64_t group, const char* name) {
        std::optional<std::uint32_t> held;
        for (const auto& chunk : reader.Chunks()) {
            if (chunk.kind != FrameMemoryKind::Delta || chunk.group != group || chunk.address > address(word) || address(word) + sizeof(std::uint32_t) > chunk.address + chunk.bytes) continue;
            const auto data = reader.Read(chunk);
            std::uint32_t value = 0;
            std::memcpy(&value, data.data() + (address(word) - chunk.address), sizeof(value));
            held = value;
        }
        if (held == 1u) return;
        failures += std::string(failures.empty() ? "" : "; ") + name + (held ? " read the page before the result pending over it was stored: it holds " + std::to_string(*held) + ", not 1" : std::string(" does not hold the page the CPU wrote"));
    };
    expectStored(result, first, "the memory delta before the first suspend point");
    expectStored(lateResult, second, "the memory delta that added the range committed during the capture");
    if (!failures.empty()) throw std::runtime_error(failures);
}

void testPartlyCoveredBlock(const std::filesystem::path& directory) {
    constexpr std::size_t Page = 4096;
    auto* bytes = allocate(4 * Page);
    std::fill_n(bytes, 4 * Page, std::byte{0x2b});
    auto* shader = reinterpret_cast<Shader*>(bytes + 2 * Page);
    *shader = {};
    shader->file_header = 0x34333231u;
    shader->version = 0x18u;
    shader->header_size = sizeof(Shader);
    auto* recorder = AgcDriver::FrameRecorder::Active();
    check(recorder != nullptr, "frame recorder is disabled");
    recorder->FrameBoundary();
    recorder->RegisterShader(shader);
    recorder->FrameBoundary();
    const FrameCaptureReader reader(directory);
    const auto groups = deltaGroupsHolding(reader, bytes);
    if (groups.empty()) return;
    std::string failure = "the page written before the capture, in a shader block the captured ranges cover only in part, is in memory delta groups";
    for (const auto held : groups) failure += " " + std::to_string(held);
    throw std::runtime_error(failure);
}

void testLateClear(const std::filesystem::path& directory) {
    constexpr std::size_t Size = 1u << 20;
    constexpr std::size_t Page = 4096;
    auto* recorder = AgcDriver::FrameRecorder::Active();
    check(recorder != nullptr, "frame recorder is disabled");
    recorder->FrameBoundary();
    auto* late = allocate(Size);
    std::fill_n(late, Size, std::byte{0});
    auto* x = late + 2 * FrameCaptureWriter::BlockBytes;
    auto* shader = reinterpret_cast<Shader*>(x + 2 * Page);
    *shader = {};
    shader->file_header = 0x34333231u;
    shader->version = 0x18u;
    shader->header_size = sizeof(Shader);
    auto* neighbor = x + FrameCaptureWriter::BlockBytes;
    std::fill_n(neighbor, Page, std::byte{0x5a});
    recorder->RegisterShader(shader);
    std::fill_n(neighbor, Page, std::byte{0});
    recorder->Suspend([] {});
    recorder->Suspend([] {});
    recorder->FrameBoundary();
    const FrameCaptureReader reader(directory);
    std::uint64_t holding = 0;
    std::uint64_t lastGroup = 0;
    std::byte last{0};
    for (const auto& chunk : reader.Chunks()) {
        if (chunk.kind != FrameMemoryKind::Delta || chunk.address > address(neighbor) || address(neighbor) + Page > chunk.address + chunk.bytes) continue;
        ++holding;
        if (chunk.group < lastGroup) continue;
        lastGroup = chunk.group;
        last = reader.Read(chunk)[address(neighbor) - chunk.address];
    }
    check(holding != 0, "the neighbour of the registered shader is in no memory delta");
    if (last != std::byte{0}) throw std::runtime_error("the last memory delta holding the neighbour of the registered shader (group " + std::to_string(lastGroup) + " of " + std::to_string(holding) + " holding it) has byte " + std::to_string(static_cast<int>(last)) + ", not the 0 the CPU stored after the registration");
}

std::byte lastDeltaByte(const FrameCaptureReader& reader, const std::byte* at) {
    std::uint64_t lastGroup = 0;
    std::byte last{0};
    bool held = false;
    for (const auto& chunk : reader.Chunks()) {
        if (chunk.kind != FrameMemoryKind::Delta || chunk.address > address(at) || address(at) >= chunk.address + chunk.bytes) continue;
        held = true;
        if (chunk.group < lastGroup) continue;
        lastGroup = chunk.group;
        last = reader.Read(chunk)[address(at) - chunk.address];
    }
    check(held, "the written byte is in no memory delta");
    return last;
}

void testStoreBetweenWalks(const std::filesystem::path& directory) {
    constexpr std::size_t Size = 1u << 20;
    constexpr std::size_t Page = 4096;
    auto* bytes = allocate(Size);
    std::fill_n(bytes, Size, std::byte{0});
    auto* page = bytes + 2 * FrameCaptureWriter::BlockBytes;
    auto* recorder = AgcDriver::FrameRecorder::Active();
    check(recorder != nullptr, "frame recorder is disabled");
    recorder->FrameBoundary();
    std::fill_n(page, 16, std::byte{0x31});
    recorder->Suspend([] {});
    AgcDriver::GuestMemory::StoreOwnBytes(address(page), 16, [&] {
        std::fill_n(page, 16, std::byte{0x42});
        page[Page - 1] = std::byte{0x6b};
    });
    recorder->Suspend([] {});
    recorder->Suspend([] {});
    recorder->FrameBoundary();
    const FrameCaptureReader reader(directory);
    const auto held = lastDeltaByte(reader, page + Page - 1);
    if (held != std::byte{0x6b}) throw std::runtime_error("the last memory delta holding the page has byte " + std::to_string(static_cast<int>(held)) + ", not the 107 the CPU stored between the walks of a driver store");
}

void testStoreAfterUnwatch(const std::filesystem::path& directory) {
    constexpr std::size_t Size = 1u << 20;
    constexpr std::size_t Page = 4096;
    auto* bytes = allocate(Size);
    std::fill_n(bytes, Size, std::byte{0});
    auto* imported = bytes + 2 * FrameCaptureWriter::BlockBytes;
    auto* neighbor = imported + Page;
    auto* recorder = AgcDriver::FrameRecorder::Active();
    check(recorder != nullptr, "frame recorder is disabled");
    recorder->FrameBoundary();
    check(AgcDriver::GuestMemory::ImportWatched(address(imported), Page, [] { return true; }, false), "the import of the page failed");
    check(!AgcDriver::GuestMemory::Watched(address(imported), Page), "the import left the page in the write watch");
    std::fill_n(imported, 16, std::byte{0x51});
    std::fill_n(neighbor, 16, std::byte{0x52});
    recorder->Suspend([] {});
    std::fill_n(imported + 16, 16, std::byte{0x53});
    recorder->Suspend([] {});
    recorder->Suspend([] {});
    recorder->FrameBoundary();
    const FrameCaptureReader reader(directory);
    std::string failures;
    const auto expect = [&](const std::byte* at, std::byte value, const char* name) {
        const auto held = lastDeltaByte(reader, at);
        if (held == value) return;
        failures += std::string(failures.empty() ? "" : "; ") + name + " holds " + std::to_string(static_cast<int>(held)) + ", not " + std::to_string(static_cast<int>(value));
    };
    expect(imported, std::byte{0x51}, "the CPU store to the page after its import left the write watch");
    expect(imported + 16, std::byte{0x53}, "the CPU store to that page after the next memory delta");
    expect(neighbor, std::byte{0x52}, "the CPU store to the watched page beside it in the same block");
    if (!failures.empty()) throw std::runtime_error(failures);
}

void testGpuStoreRestoredUnwatched(const std::filesystem::path& directory) {
    constexpr std::size_t Page = 4096;
    constexpr std::uint32_t Stored = 0x600dcafeu;
    auto* block = allocate(1u << 20);
    std::fill_n(block, 1u << 20, std::byte{0});
    auto* commands = reinterpret_cast<std::uint32_t*>(block);
    auto* page = block + 2 * FrameCaptureWriter::BlockBytes;
    auto* label = reinterpret_cast<std::uint32_t*>(page);
    AgcDriver::GuestMemory::Unwatch(address(page), Page);
    check(!AgcDriver::GuestMemory::Watched(address(page), Page), "the page is in the write watch");
    auto* recorder = AgcDriver::FrameRecorder::Active();
    check(recorder != nullptr, "frame recorder is disabled");
    recorder->FrameBoundary();
    const std::array<std::uint32_t, 5> write{0xc0033700u, 0x00100200u, static_cast<std::uint32_t>(address(label)), static_cast<std::uint32_t>(address(label) >> 32u), Stored};
    std::memcpy(commands, write.data(), sizeof(write));
    Packet packet{commands, static_cast<std::uint32_t>(write.size()), 0, {}};
    check(sceAgcDriverSubmitDcb(&packet) == 0, "the label write was not submitted");
    AgcDriverWaitIdle_nid_postfix();
    check(std::atomic_ref<std::uint32_t>(*label).load(std::memory_order_acquire) == Stored, "the queue did not write the label");
    check(!AgcDriver::GuestMemory::Watched(address(page), Page), "the label write returned the page to the write watch");
    std::atomic_ref<std::uint32_t>(*label).store(0, std::memory_order_release);
    recorder->FrameBoundary();
    const FrameCaptureReader reader(directory);
    check(lastDeltaByte(reader, page) == std::byte{0}, "the capture lost the title's restore of the bytes it recorded before a queue's store, so the replayed store survives");
}

void testUnalignedUnwatchedRange(const std::filesystem::path& directory) {
    constexpr std::size_t Block = FrameCaptureWriter::BlockBytes;
    constexpr std::size_t Page = 4096;
    auto* block = static_cast<std::byte*>(GuestArena::GuestArenaAllocate_nid_postfix(Block, Block));
    check(block != nullptr, "guest reservation failed");
    GuestArena::GuestArenaCommit_nid_postfix(block, Block, 0x04, Block);
    std::fill_n(block, Block, std::byte{0});
    AgcDriver::GuestMemory::Unwatch(address(block), Block);
    check(!AgcDriver::GuestMemory::Watched(address(block), Block), "the range is write-watched");
    auto* range = block + 32;
    {
        GuestAllocations::Mutation mutation;
        mutation.Add(range, 3 * Page, true, true, false);
    }
    auto* recorder = AgcDriver::FrameRecorder::Active();
    check(recorder != nullptr, "frame recorder is disabled");
    recorder->FrameBoundary();
    auto* head = block + 64;
    auto* interior = block + Page + 8;
    *head = std::byte{0x41};
    *interior = std::byte{0x42};
    recorder->FrameBoundary();
    const FrameCaptureReader reader(directory);
    check(lastDeltaByte(reader, head) == std::byte{0x41}, "the capture lost a store to the first page of a range that starts inside it");
    check(lastDeltaByte(reader, interior) == std::byte{0x42}, "the capture lost a store to a whole page inside a range that starts inside a page");
}

std::byte* comparedRacePage = nullptr;

void unwatchComparedRacePage() {
    AgcDriver::GuestMemory::SetComparedDecisionHookForTest(nullptr);
    check(AgcDriver::GuestMemory::ImportWatched(address(comparedRacePage), 4096, [] { return true; }, false), "the import of the page failed");
    std::fill_n(comparedRacePage + 32, 16, std::byte{0x5c});
}

void testComparedUnwatchRace() {
    constexpr std::size_t Size = 1u << 20;
    constexpr std::size_t Page = 4096;
    auto* bytes = allocate(Size);
    std::fill_n(bytes, Size, std::byte{0});
    comparedRacePage = bytes + 2 * FrameCaptureWriter::BlockBytes;
    struct ComparedReset {
        ~ComparedReset() {
            AgcDriver::GuestMemory::SetComparedDecisionHookForTest(nullptr);
            AgcDriver::GuestMemory::SetLeftWatchCompare(false);
        }
    } reset;
    AgcDriver::GuestMemory::SetLeftWatchCompare(true);
    check(AgcDriver::GuestMemory::Watched(address(comparedRacePage), Page), "the page is not in the write watch");
    AgcDriver::GuestMemory::SeedComparedPages(address(comparedRacePage), std::span<const std::byte>(comparedRacePage, Page));
    std::vector<std::pair<std::uint64_t, std::uint64_t>> changed;
    AgcDriver::GuestMemory::SetComparedDecisionHookForTest(&unwatchComparedRacePage);
    AgcDriver::GuestMemory::ChangedComparedPages(address(comparedRacePage), Page, changed);
    AgcDriver::GuestMemory::SetComparedDecisionHookForTest(nullptr);
    check(!AgcDriver::GuestMemory::Watched(address(comparedRacePage), Page), "the import left the page in the write watch");
    AgcDriver::GuestMemory::ChangedComparedPages(address(comparedRacePage), Page, changed);
    if (changed.empty()) throw std::runtime_error("the CPU store to a page that left the write watch while its compare entry was being checked was not reported");
}

void testComparedSharedPage() {
    constexpr std::size_t Size = 1u << 20;
    auto* bytes = allocate(Size);
    std::fill_n(bytes, Size, std::byte{0});
    auto* const page = bytes + 2 * FrameCaptureWriter::BlockBytes;
    AgcDriver::GuestMemory::Unwatch(address(page), 4096);
    check(!AgcDriver::GuestMemory::Watched(address(page), 4096), "the page is write-watched");
    struct ComparedReset {
        ~ComparedReset() { AgcDriver::GuestMemory::SetLeftWatchCompare(false); }
    } reset;
    AgcDriver::GuestMemory::SetLeftWatchCompare(true);
    const std::span<std::byte> late(page + 64, 960);
    const std::span<std::byte> early(page + 2048, 1024);
    AgcDriver::GuestMemory::SeedComparedPages(address(late.data()), late);
    AgcDriver::GuestMemory::SeedComparedPages(address(early.data()), early);
    std::vector<std::pair<std::uint64_t, std::uint64_t>> changed;
    const auto unchanged = [&](std::span<std::byte> range, const char* when) {
        AgcDriver::GuestMemory::ChangedComparedPages(address(range.data()), range.size(), changed);
        if (!changed.empty()) throw std::runtime_error(std::string("an unchanged range of a shared page was reported ") + when);
    };
    unchanged(late, "after seeding");
    early[8] = std::byte{0x41};
    late[8] = std::byte{0x42};
    AgcDriver::GuestMemory::ChangedComparedPages(address(early.data()), early.size(), changed);
    check(!changed.empty(), "the store to the second range of a shared page was not reported");
    AgcDriver::GuestMemory::UpdateComparedPages(address(early.data()), early);
    AgcDriver::GuestMemory::ChangedComparedPages(address(late.data()), late.size(), changed);
    if (changed.empty()) throw std::runtime_error("the store to a range made after its check was lost: recording the other range of the shared page took it into the compared copy");
    AgcDriver::GuestMemory::UpdateComparedPages(address(late.data()), late);
    unchanged(early, "after the other range was recorded");
    unchanged(late, "after it was recorded");
    auto* const whole = page + 4096;
    AgcDriver::GuestMemory::Unwatch(address(whole), 4096);
    AgcDriver::GuestMemory::SeedComparedPages(address(whole), std::span<const std::byte>(whole, 4096));
    whole[8] = std::byte{0x43};
    AgcDriver::GuestMemory::UpdateComparedPages(address(whole), std::span<const std::byte>(whole, 64));
    whole[8] = std::byte{0};
    AgcDriver::GuestMemory::ChangedComparedPages(address(whole), 4096, changed);
    if (changed.empty()) throw std::runtime_error("a page recorded in part and then stored back to its seeded bytes was not reported, so the replay keeps the recorded part");
}

#ifdef _WIN32
bool consumeWrites(std::uintptr_t begin, std::size_t bytes, void (*written)(void*, std::uintptr_t, std::uintptr_t), void* context) {
    std::vector<void*> pages(256);
    auto count = pages.size();
    if (!GuestArena::GuestArenaCollectWrites_nid_postfix(begin, bytes, pages.data(), &count, true)) return false;
    for (std::size_t index = 0; index < count; ++index) {
        const auto page = reinterpret_cast<std::uintptr_t>(pages[index]);
        written(context, page, page + 4096);
    }
    return true;
}

void testFreshNote(const std::filesystem::path& directory) {
    constexpr std::size_t Size = 1u << 20;
    constexpr std::size_t Page = 4096;
    auto* bytes = allocate(Size);
    std::fill_n(bytes, Size, std::byte{0});
    auto* block = bytes + 2 * FrameCaptureWriter::BlockBytes;
    auto* recorder = AgcDriver::FrameRecorder::Active();
    check(recorder != nullptr, "frame recorder is disabled");
    recorder->FrameBoundary();
    recorder->Suspend([] {});
    struct FreshHookReset {
        ~FreshHookReset() { AgcDriver::GuestMemory::SetFreshCollectHook(nullptr); }
    } reset;
    AgcDriver::GuestMemory::SetFreshCollectHook(&consumeWrites);
    *(block + Page) = std::byte{0x6b};
    AgcDriver::GuestMemory::MarkWritten(address(block + 3 * Page), 16);
    AgcDriver::GuestMemory::SetFreshCollectHook(nullptr);
    recorder->Suspend([] {});
    recorder->Suspend([] {});
    recorder->FrameBoundary();
    const FrameCaptureReader reader(directory);
    const auto held = lastDeltaByte(reader, block + Page);
    if (held != std::byte{0x6b}) throw std::runtime_error("the last memory delta holding the page has byte " + std::to_string(static_cast<int>(held)) + ", not the 107 the CPU stored before a fresh collect noted the page");
}
#endif

std::uintptr_t mockHandles = 1;
std::map<VkFence, bool> mockFences;

VKAPI_ATTR VkResult VKAPI_CALL mockAllocateCommandBuffers(VkDevice, const VkCommandBufferAllocateInfo*, VkCommandBuffer* commands) {
    *commands = reinterpret_cast<VkCommandBuffer>(mockHandles++);
    return VK_SUCCESS;
}

VKAPI_ATTR void VKAPI_CALL mockFreeCommandBuffers(VkDevice, VkCommandPool, std::uint32_t, const VkCommandBuffer*) {}

VKAPI_ATTR VkResult VKAPI_CALL mockCreateFence(VkDevice, const VkFenceCreateInfo*, const VkAllocationCallbacks*, VkFence* fence) {
    *fence = reinterpret_cast<VkFence>(mockHandles++);
    mockFences[*fence] = false;
    return VK_SUCCESS;
}

VKAPI_ATTR void VKAPI_CALL mockDestroyFence(VkDevice, VkFence fence, const VkAllocationCallbacks*) {
    mockFences.erase(fence);
}

VKAPI_ATTR VkResult VKAPI_CALL mockGetFenceStatus(VkDevice, VkFence fence) {
    return mockFences.at(fence) ? VK_SUCCESS : VK_NOT_READY;
}

VKAPI_ATTR VkResult VKAPI_CALL mockWaitForFences(VkDevice, std::uint32_t count, const VkFence* fences, VkBool32, std::uint64_t) {
    for (std::uint32_t index = 0; index < count; ++index) mockFences.at(fences[index]) = true;
    return VK_SUCCESS;
}

VKAPI_ATTR VkResult VKAPI_CALL mockResetFences(VkDevice, std::uint32_t count, const VkFence* fences) {
    for (std::uint32_t index = 0; index < count; ++index) mockFences.at(fences[index]) = false;
    return VK_SUCCESS;
}

VKAPI_ATTR VkResult VKAPI_CALL mockBeginCommandBuffer(VkCommandBuffer, const VkCommandBufferBeginInfo*) {
    return VK_SUCCESS;
}

VKAPI_ATTR VkResult VKAPI_CALL mockEndCommandBuffer(VkCommandBuffer) {
    return VK_SUCCESS;
}

VKAPI_ATTR VkResult VKAPI_CALL mockQueueSubmit(VkQueue, std::uint32_t, const VkSubmitInfo*, VkFence) {
    return VK_SUCCESS;
}

VKAPI_ATTR VkResult VKAPI_CALL mockDeviceWaitIdle(VkDevice) {
    return VK_SUCCESS;
}

VKAPI_ATTR void VKAPI_CALL mockCmdUpdateBuffer(VkCommandBuffer, VkBuffer, VkDeviceSize, VkDeviceSize, const void*) {}
VKAPI_ATTR void VKAPI_CALL mockCmdPipelineBarrier(VkCommandBuffer, VkPipelineStageFlags, VkPipelineStageFlags, VkDependencyFlags, std::uint32_t, const VkMemoryBarrier*, std::uint32_t, const VkBufferMemoryBarrier*, std::uint32_t, const VkImageMemoryBarrier*) {}
VKAPI_ATTR void VKAPI_CALL mockCmdBeginQuery(VkCommandBuffer, VkQueryPool, std::uint32_t, VkQueryControlFlags) {}
VKAPI_ATTR void VKAPI_CALL mockCmdEndQuery(VkCommandBuffer, VkQueryPool, std::uint32_t) {}
VKAPI_ATTR void VKAPI_CALL mockCmdResetQueryPool(VkCommandBuffer, VkQueryPool, std::uint32_t, std::uint32_t) {}
VKAPI_ATTR void VKAPI_CALL mockCmdCopyQueryPoolResults(VkCommandBuffer, VkQueryPool, std::uint32_t, std::uint32_t, VkBuffer, VkDeviceSize, VkDeviceSize, VkQueryResultFlags) {}
VKAPI_ATTR void VKAPI_CALL mockCmdBindPipeline(VkCommandBuffer, VkPipelineBindPoint, VkPipeline) {}
VKAPI_ATTR void VKAPI_CALL mockCmdPushConstants(VkCommandBuffer, VkPipelineLayout, VkShaderStageFlags, std::uint32_t, std::uint32_t, const void*) {}
VKAPI_ATTR void VKAPI_CALL mockCmdDispatch(VkCommandBuffer, std::uint32_t, std::uint32_t, std::uint32_t) {}

PFN_vkVoidFunction VKAPI_CALL mockProc(VkDevice, const char* name) {
    static const std::map<std::string_view, PFN_vkVoidFunction> table{
        {"vkAllocateCommandBuffers", reinterpret_cast<PFN_vkVoidFunction>(mockAllocateCommandBuffers)},
        {"vkFreeCommandBuffers", reinterpret_cast<PFN_vkVoidFunction>(mockFreeCommandBuffers)},
        {"vkCreateFence", reinterpret_cast<PFN_vkVoidFunction>(mockCreateFence)},
        {"vkDestroyFence", reinterpret_cast<PFN_vkVoidFunction>(mockDestroyFence)},
        {"vkGetFenceStatus", reinterpret_cast<PFN_vkVoidFunction>(mockGetFenceStatus)},
        {"vkWaitForFences", reinterpret_cast<PFN_vkVoidFunction>(mockWaitForFences)},
        {"vkResetFences", reinterpret_cast<PFN_vkVoidFunction>(mockResetFences)},
        {"vkBeginCommandBuffer", reinterpret_cast<PFN_vkVoidFunction>(mockBeginCommandBuffer)},
        {"vkEndCommandBuffer", reinterpret_cast<PFN_vkVoidFunction>(mockEndCommandBuffer)},
        {"vkQueueSubmit", reinterpret_cast<PFN_vkVoidFunction>(mockQueueSubmit)},
        {"vkDeviceWaitIdle", reinterpret_cast<PFN_vkVoidFunction>(mockDeviceWaitIdle)},
        {"vkCmdUpdateBuffer", reinterpret_cast<PFN_vkVoidFunction>(mockCmdUpdateBuffer)},
        {"vkCmdPipelineBarrier", reinterpret_cast<PFN_vkVoidFunction>(mockCmdPipelineBarrier)},
        {"vkCmdBeginQuery", reinterpret_cast<PFN_vkVoidFunction>(mockCmdBeginQuery)},
        {"vkCmdEndQuery", reinterpret_cast<PFN_vkVoidFunction>(mockCmdEndQuery)},
        {"vkCmdResetQueryPool", reinterpret_cast<PFN_vkVoidFunction>(mockCmdResetQueryPool)},
        {"vkCmdCopyQueryPoolResults", reinterpret_cast<PFN_vkVoidFunction>(mockCmdCopyQueryPoolResults)},
        {"vkCmdBindPipeline", reinterpret_cast<PFN_vkVoidFunction>(mockCmdBindPipeline)},
        {"vkCmdPushConstants", reinterpret_cast<PFN_vkVoidFunction>(mockCmdPushConstants)},
        {"vkCmdDispatch", reinterpret_cast<PFN_vkVoidFunction>(mockCmdDispatch)},
    };
    const auto found = table.find(name);
    return found == table.end() ? nullptr : found->second;
}

AgcDriver::Graphics::Context mockContext() {
    AgcDriver::Graphics::Context context{};
    context.device = reinterpret_cast<VkDevice>(mockHandles++);
    context.queue = reinterpret_cast<VkQueue>(mockHandles++);
    context.deviceProc = mockProc;
    return context;
}

constexpr std::size_t FilledBytes = 4096;
std::atomic<std::byte*> pendingFill{nullptr};
std::atomic<int> landedFills{0};

struct DirectViews {
    static constexpr std::size_t Bytes = 65536;
    std::int64_t physical = -1;
    void* first = nullptr;
    void* second = nullptr;

    void Map() {
        check(sceKernelAllocateMainDirectMemory(Bytes, Bytes, 0, &physical) == 0, "could not allocate shared direct memory");
        check(sceKernelMapDirectMemory(&first, Bytes, 0x33, 0, physical, Bytes) == 0, "could not map the first view");
        check(sceKernelMapDirectMemory(&second, Bytes, 0x33, 0, physical, Bytes) == 0, "could not map the second view");
        check(first != second, "the direct-memory views have the same guest address");
    }

    ~DirectViews() {
        if (second != nullptr) sceKernelMunmap(address(second), Bytes);
        if (first != nullptr) sceKernelMunmap(address(first), Bytes);
        if (physical >= 0) sceKernelReleaseDirectMemory(physical, Bytes);
    }
};

void landPendingFill(std::uint64_t begin, std::size_t bytes) {
    auto* const fill = pendingFill.load();
    if (fill == nullptr || begin >= address(fill) + FilledBytes || address(fill) >= begin + bytes) return;
    std::fill_n(fill, FilledBytes, std::byte{0x5a});
    pendingFill = nullptr;
    ++landedFills;
}

void testGpuWriteBeforeDelta(const std::filesystem::path& directory, bool aliased, bool pace) {
    DirectViews views;
    if (aliased) views.Map();
    auto* const bytes = aliased ? static_cast<std::byte*>(views.first) : allocate(FrameCaptureWriter::BlockBytes);
    auto* const page = bytes + FilledBytes;
    auto* const destination = aliased ? static_cast<std::byte*>(views.second) + FilledBytes : page;
    std::fill_n(page, FilledBytes, std::byte{0x11});
    check(*destination == std::byte{0x11}, "the delta view cannot see the initial contents");
    const std::vector<std::byte> cleared(FilledBytes);
    {
        FrameCaptureWriter writer(directory);
        writer.WriteDelta(1, 0, address(destination), cleared);
        writer.Finish("{}");
    }
    const FrameCaptureReader reader(directory);
    Options options;
    options.pace = pace;
    options.release = false;
    options.strict = pace;
    Replay replay{options, reader};
    replay.recording = true;
    if (aliased) {
        replay.aliases.Add(address(views.first), DirectViews::Bytes, address(views.first));
        replay.aliases.Add(address(views.second), DirectViews::Bytes, address(views.first));
    }
    collectGroups(replay);
    struct ActiveRecorder {
        std::unique_ptr<AgcDriver::Graphics::Recorder> recorder;
        ~ActiveRecorder() {
            AgcDriver::GuestMemory::SetFlushHook(nullptr);
            pendingFill = nullptr;
            std::lock_guard gpu(AgcDriver::GuestMemory::GpuMutex());
            recorder.reset();
        }
    } active{std::make_unique<AgcDriver::Graphics::Recorder>(mockContext())};
    {
        std::lock_guard gpu(AgcDriver::GuestMemory::GpuMutex());
        active.recorder->Activate();
        active.recorder->NotePendingWrite(address(page), FilledBytes);
    }
    AgcDriver::GuestMemory::SetFlushHook(&landPendingFill);
    pendingFill = page;
    check(AgcDriver::Graphics::Recorder::SnapshotWriteOverlaps(address(page), FilledBytes), "the GPU write is not pending in the driver's write snapshot");
    replay.execute(memoryCall(1, 1));
    std::vector<std::byte> replayed(FilledBytes);
    AgcDriver::GuestMemory::ReadCommitted(address(page), replayed);
    check(landedFills.load() == 1, "the GPU write pending over the page never landed, so the test did not exercise the replay's order");
    const auto stale = std::find_if(replayed.begin(), replayed.end(), [](std::byte value) { return value != std::byte{0}; });
    if (stale != replayed.end()) throw std::runtime_error("the replay restored a memory delta while a GPU write over its range was still pending, and the next read landed that write over it: the page holds byte " + std::to_string(static_cast<int>(*stale)) + ", not the 0 the capture recorded after the write");
    if (aliased) {
        constexpr std::size_t WordBytes = sizeof(std::uint32_t);
        pendingFill = page;
        replay.releaseStaged({{address(destination), std::vector<std::byte>(WordBytes)}});
        AgcDriver::GuestMemory::ReadCommitted(address(page), replayed);
        check(landedFills.load() == 2 && std::ranges::all_of(std::span(replayed).first(WordBytes), [](auto byte) { return byte == std::byte{0}; }),
            "a pending write through the peer view overwrote the staged word");
    }
}

std::uint64_t snapshotPeer = 0;
std::byte* snapshotSource = nullptr;

void changeBackingBeforePeerRead(std::uint64_t begin, std::size_t bytes) {
    if (begin <= snapshotPeer && snapshotPeer - begin < bytes) *snapshotSource = std::byte{0x22};
}

void testDirectMemoryAliasSnapshots(const std::filesystem::path& directory) {
    DirectViews views;
    views.Map();
    auto* const first = static_cast<std::byte*>(views.first);
    auto* const second = static_cast<std::byte*>(views.second);
    *first = std::byte{0x11};
    *second = std::byte{0x11};
    snapshotSource = std::min(first, second, std::less<>{});
    snapshotPeer = std::max(address(first), address(second));
    AgcDriver::FrameRecorder::SetBeforeSnapshotForTest([] {
        AgcDriver::GuestMemory::SetFlushHook(&changeBackingBeforePeerRead);
    });
    auto* const recorder = AgcDriver::FrameRecorder::Active();
    check(recorder != nullptr, "frame recorder is disabled");
    recorder->FrameBoundary();
    AgcDriver::FrameRecorder::SetBeforeSnapshotForTest({});
    AgcDriver::GuestMemory::SetFlushHook(nullptr);
    recorder->FrameBoundary();

    const FrameCaptureReader reader(directory);
    for (const auto* view : {first, second}) {
        const auto start = address(view);
        const auto snapshot = std::ranges::find_if(reader.Chunks(), [&](const auto& chunk) {
            return chunk.kind == FrameMemoryKind::Snapshot && chunk.address == start;
        });
        check(snapshot != reader.Chunks().end(), "an alias view has no snapshot");
        check(reader.Read(*snapshot).front() == std::byte{0x22}, "an alias snapshot disagrees with the settled shared backing");
    }
}

void testDirectMemoryAliasInspection(const std::filesystem::path& directory) {
    constexpr std::uint64_t First = 0x20000, Second = 0x50000;
    constexpr auto Access = FrameRangeAccess::Readable | FrameRangeAccess::Writable | FrameRangeAccess::Gpu | FrameRangeAccess::GpuWritable;
    {
        FrameCaptureWriter writer(directory);
        writer.WriteRange(First, DirectViews::Bytes, FrameRangeKind::DirectAlias, ReadWrite, Access);
        writer.WriteRange(Second - 1, 1, FrameRangeKind::Unwatched, ReadWrite, Access);
        writer.WriteRange(Second, DirectViews::Bytes, FrameRangeKind::DirectAlias, ReadWrite, Access);
        writer.WriteSnapshot(Second - 1, std::array{std::byte{0x77}});
        writer.WriteSnapshot(First, std::array{std::byte{0x22}});
        writer.WriteSnapshot(First + 1, std::array{std::byte{0x33}});
        writer.WriteSnapshot(Second + 1, std::array{std::byte{0x55}});
        writer.WriteDelta(1, 0, First, std::array{std::byte{1}, std::byte{2}, std::byte{3}});
        writer.WriteDelta(2, 0, Second + 1, std::array{std::byte{4}, std::byte{5}});
        writer.WriteDelta(3, 0, First + 2, std::array{std::byte{6}});
        writer.Finish("{}");
    }
    const FrameCaptureReader reader(directory);
    CapturedMemory memory(reader);
    check(memory.Read(Second - 1, 3) == std::vector{std::byte{0x77}, std::byte{0x22}, std::byte{0x55}},
        "offline inspection did not use both views' snapshots in record order");
    for (const auto& chunk : reader.Chunks()) {
        if (chunk.kind == FrameMemoryKind::Delta) {
            const auto* record = &chunk;
            memory.Apply(std::span(&record, 1));
        }
    }
    check(memory.Read(First, 3) == std::vector{std::byte{1}, std::byte{4}, std::byte{6}},
        "offline inspection did not apply alias deltas in record order");
    check(memory.Read(Second - 1, 4) == std::vector{std::byte{0x77}, std::byte{1}, std::byte{4}, std::byte{6}},
        "offline inspection did not apply a peer delta to the aliased part of a read");
}

void testDirectMemoryAliasDeltaOrder(const std::filesystem::path& directory) {
    DirectViews views;
    views.Map();
    const auto first = address(views.first);
    const auto second = address(views.second);
    const std::array expected{std::byte{1}, std::byte{9}, std::byte{3}, std::byte{4}};
    {
        FrameCaptureWriter writer(directory);
        writer.WriteDelta(1, 0, first, std::array{std::byte{1}, std::byte{2}, std::byte{3}, std::byte{4}});
        writer.WriteDelta(1, 0, second + 1, std::array{std::byte{9}});
        writer.Finish("{}");
    }
    const FrameCaptureReader reader(directory);
    Options options;
    options.pace = false;
    Replay replay{options, reader};
    replay.aliases.Add(first, DirectViews::Bytes, first);
    replay.aliases.Add(second, DirectViews::Bytes, first);
    collectGroups(replay);
    replay.execute(memoryCall(1, 1));
    check(std::ranges::equal(expected, std::span(static_cast<const std::byte*>(views.second), expected.size())),
        "a deferred dword overwrote a later delta through its peer");
}

void testHeldLabelSeededAfterPendingWrite(const std::filesystem::path& directory) {
    constexpr std::uint16_t Patch = 0x1234;
    auto* bytes = allocate(FrameCaptureWriter::BlockBytes);
    std::fill_n(bytes, FrameCaptureWriter::BlockBytes, std::byte{0x11});
    auto* const label = reinterpret_cast<std::uint64_t*>(bytes);
    auto* const high = bytes + sizeof(std::uint32_t);
    {
        FrameCaptureWriter writer(directory);
        writer.WriteDelta(1, 0, address(label), std::as_bytes(std::span(&Patch, 1)));
        writer.Finish("{}");
    }
    const FrameCaptureReader reader(directory);
    Options options;
    options.pace = false;
    options.release = false;
    Replay replay{options, reader};
    collectGroups(replay);
    struct ActiveRecorder {
        std::unique_ptr<AgcDriver::Graphics::Recorder> recorder;
        ~ActiveRecorder() {
            AgcDriver::GuestMemory::SetFlushHook(nullptr);
            pendingFill = nullptr;
            std::lock_guard gpu(AgcDriver::GuestMemory::GpuMutex());
            recorder.reset();
        }
    } active{std::make_unique<AgcDriver::Graphics::Recorder>(mockContext())};
    {
        std::lock_guard gpu(AgcDriver::GuestMemory::GpuMutex());
        active.recorder->Activate();
        active.recorder->NotePendingWrite(address(high), FilledBytes);
    }
    AgcDriver::GuestMemory::SetFlushHook(&landPendingFill);
    pendingFill = high;
    check(AgcDriver::Graphics::Recorder::SnapshotWriteOverlaps(address(high), sizeof(std::uint32_t)), "the GPU write is not pending in the driver's write snapshot");
    check(!AgcDriver::Graphics::Recorder::SnapshotWriteOverlaps(address(label), sizeof(Patch)), "the GPU write pending over the label's high dword also covers the recorded bytes");
    AgcDriver::AwaitedWait wait;
    wait.address = address(label);
    wait.mask = ~std::uint64_t{0};
    wait.function = 3;
    wait.bytes = sizeof(std::uint64_t);
    const auto staged = replay.restoreGroup(1, false, {wait});
    check(landedFills.load() == 1, "the GPU write pending over the label's high dword never landed");
    check(staged.size() == 1 && staged.front().value.size() == sizeof(std::uint64_t), "the held label was not staged once at its wait's width");
    std::uint64_t value = 0;
    std::memcpy(&value, staged.front().value.data(), sizeof(value));
    check(value == 0x5a5a5a5a11111234ull, "the held label was staged with bytes read before the GPU write pending over it landed");
}

void testUnwrittenDeltaBesideBusyQueue(const std::filesystem::path& directory) {
    auto* block = allocate(1u << 20);
    std::fill_n(block, 1u << 20, std::byte{0});
    auto* commands = reinterpret_cast<std::uint32_t*>(block);
    auto* gate = reinterpret_cast<std::uint32_t*>(block + 4096);
    auto* done = gate + 1;
    const auto low = [](const void* pointer) { return static_cast<std::uint32_t>(address(pointer)); };
    const auto high = [](const void* pointer) { return static_cast<std::uint32_t>(address(pointer) >> 32u); };
    const std::array<std::uint32_t, 12> words{0xc0053c00u, 0x13u, low(gate), high(gate), 1u, 0xffffffffu, 4u, 0xc0033700u, 0x00100200u, low(done), high(done), 1u};
    std::memcpy(commands, words.data(), sizeof(words));
    auto* recorder = AgcDriver::FrameRecorder::Active();
    check(recorder != nullptr, "frame recorder is disabled");
    recorder->FrameBoundary();
    Packet packet{commands, static_cast<std::uint32_t>(words.size()), 0, {}};
    check(sceAgcDriverSubmitDcb(&packet) == 0, "the gated label write was not submitted");
    const auto parked = [&] {
        std::array<AgcDriver::AwaitedWait, 8> waits{};
        const auto count = AgcDriverAwaitedWaits_nid_postfix(waits.data(), waits.size());
        return std::any_of(waits.begin(), waits.begin() + static_cast<std::ptrdiff_t>(count), [&](const auto& wait) { return wait.address == address(gate); });
    };
    const auto deadline = std::chrono::steady_clock::now() + std::chrono::seconds(10);
    while (!parked()) {
        check(std::chrono::steady_clock::now() < deadline, "the queue never waited on its gate");
        std::this_thread::yield();
    }
    struct ActiveRecorder {
        std::unique_ptr<AgcDriver::Graphics::Recorder> recorder;
        void reset() {
            AgcDriver::GuestMemory::SetFlushHook(nullptr);
            std::lock_guard gpu(AgcDriver::GuestMemory::GpuMutex());
            recorder.reset();
        }
        ~ActiveRecorder() { reset(); }
    } active{std::make_unique<AgcDriver::Graphics::Recorder>(mockContext())};
    {
        std::lock_guard gpu(AgcDriver::GuestMemory::GpuMutex());
        active.recorder->Activate();
        active.recorder->NotePendingWrite(address(gate), sizeof(std::uint32_t));
    }
    AgcDriver::GuestMemory::SetFlushHook([](std::uint64_t, std::size_t) {});
    check(!AgcDriverSettled_nid_postfix(), "the queue counts as waiting on the title while a GPU write over its gate is pending, so the test cannot tell whether a delta waits for it");
    recorder->Suspend([] {});
    active.reset();
    std::atomic_ref<std::uint32_t>(*gate).store(1, std::memory_order_release);
    AgcDriverWaitIdle_nid_postfix();
    check(std::atomic_ref<std::uint32_t>(*done).load(std::memory_order_acquire) == 1, "the queue did not pass its gate");
    recorder->FrameBoundary();
    const FrameCaptureReader reader(directory);
    check(reader.Header().find("neither finished nor waited") == std::string::npos, "a memory delta with no written or unwatched block waited for GPU work it would not read, and the capture stopped");
}

void testOlderVersionsRefused(const std::filesystem::path& directory) {
    constexpr std::size_t Size = FrameCaptureWriter::BlockBytes;
    auto* bytes = allocate(Size);
    std::fill_n(bytes, Size, std::byte{0x55});
    std::uintptr_t base = 0;
    std::size_t arenaSize = 0;
    GuestArena::GuestArenaRange_nid_postfix(&base, &arenaSize);
    for (const std::string_view magic : {std::string_view("aps5-frame-calls 1\n"), std::string_view("aps5-frame-calls 2\n"), std::string_view("aps5-frame-calls 5\n")}) {
        const auto format = std::string(1, magic[magic.size() - 2]);
        const auto capture = directory / ("format-" + format);
        {
            FrameCaptureWriter writer(capture);
            writer.WriteRange(address(bytes), Size, FrameRangeKind::Watched, ReadWrite, FrameRangeAccess::Readable | FrameRangeAccess::Writable | FrameRangeAccess::Gpu);
            writer.WriteSnapshot(address(bytes), std::vector<std::byte>(Size, std::byte{0x7f}));
            writer.Finish("{\"arena_base\":" + std::to_string(base) + "}");
        }
        {
            std::fstream calls(capture / FrameCaptureWriter::CallsName, std::ios::binary | std::ios::in | std::ios::out);
            calls.write(magic.data(), static_cast<std::streamsize>(magic.size()));
            check(calls.good(), ("cannot write the calls format " + format + " magic").c_str());
        }
        const FrameCaptureReader reader(capture);
        std::string refusal;
        try {
            restoreMemory(reader);
        } catch (const std::runtime_error& error) {
            refusal = error.what();
        }
        check(!refusal.empty(), ("the replay restored a calls format " + format + " capture, whose memory deltas may hold values the GPU stored").c_str());
        if (refusal.find("record the capture again") == std::string::npos) throw std::runtime_error("the calls format " + format + " capture was refused for another reason: " + refusal);
        check(std::all_of(bytes, bytes + Size, [](std::byte value) { return value == std::byte{0x55}; }), ("the replay restored memory before refusing the calls format " + format + " capture").c_str());
    }
}

void testMergedBlocks() {
    using Blocks = std::vector<std::pair<std::uint64_t, std::uint64_t>>;
    Blocks aligned{{0x20000, 0x30000}, {0x10000, 0x20000}, {0x18000, 0x28000}, {0x30000, 0x40000}};
    AgcDriver::FrameRecorder::MergeOverlappingBlocks(aligned);
    check(aligned == Blocks{{0x10000, 0x30000}, {0x30000, 0x40000}}, "aligned overlapping blocks are not merged into their union, or touching blocks are");
    Blocks unaligned{{0x10000, 0x20000}, {0x1fffe, 0x20006}, {0x20002, 0x20010}, {0x20004, 0x20008}};
    AgcDriver::FrameRecorder::MergeOverlappingBlocks(unaligned);
    check(unaligned == Blocks{{0x10000, 0x20000}, {0x1fffe, 0x20006}, {0x20002, 0x20010}, {0x20004, 0x20008}}, "a block with an unaligned edge was merged, so its GPU-stored words would be kept whole");
}

void testCapturedSpans() {
    constexpr std::uint64_t Page = AgcDriver::FrameRecorder::HostPageBytes;
    constexpr std::uint64_t Base = 0x7f0000000000;
    AgcDriver::FrameRecorder::CapturedSpans captured;
    captured.Add(Base, Base + 3 * Page);
    captured.Add(Base + Page + 0x100, Base + Page + 0x200);
    captured.Add(Base + 4 * Page - 0x80, Base + 4 * Page + 0x80);
    captured.Add(Base + 4 * Page, Base + 5 * Page);
    captured.Add(Base + 7 * Page, Base + 8 * Page);
    captured.Add(Base + 8 * Page, Base + 9 * Page);
    const auto covered = [&](std::uint64_t begin, std::uint64_t end) {
        std::uint64_t bytes = 0;
        captured.Covering(begin, end, [&](std::uint64_t first, std::uint64_t stop) { bytes += stop - first; });
        return bytes;
    };
    check(covered(Base + Page, Base + 2 * Page) == Page, "a page inside a readable range was not covered once, so a smaller range starting inside it hid the rest or counted twice");
    check(covered(Base + Page + 0x300, Base + Page + 0x400) == 0x100, "bytes of a readable range after a smaller range it contains were missed");
    check(covered(Base + 4 * Page, Base + 5 * Page) == Page, "a host page overlapping the tail of a readable range was not covered once");
    check(covered(Base + 3 * Page, Base + 4 * Page) == 0x80, "the tail of a readable range ending inside a page was not covered");
    check(covered(Base + 6 * Page, Base + 10 * Page) == 2 * Page, "adjacent readable ranges were not covered once each");
    check(captured.spans.size() == 3, "overlapping or adjacent readable ranges were not merged into disjoint spans");
}

std::vector<std::byte> fillWords(std::initializer_list<std::uint32_t> words) {
    std::vector<std::byte> bytes(words.size() * 4);
    std::size_t at = 0;
    for (const auto word : words) {
        std::memcpy(bytes.data() + at, &word, 4);
        at += 4;
    }
    return bytes;
}

void testUnalignedGpuFill() {
    using Runs = std::vector<std::pair<std::size_t, std::size_t>>;
    constexpr std::uint64_t Base = 0x100000;
    constexpr std::array<std::uint32_t, 4> Pattern{0xa1a1a1a1u, 0xb2b2b2b2u, 0xc3c3c3c3u, 0xd4d4d4d4u};
    Runs runs;
    {
        AgcDriver::FrameRecorder::GpuStores stores;
        stores.Fill(Base + 4, 20, Pattern);
        const auto title = fillWords({0x11111111u, Pattern[0], Pattern[1], 0x22222222u, Pattern[3], Pattern[0], 0x33333333u, 0x44444444u});
        const auto driver = stores.KeepTitleWords(Base, title, runs, false);
        check(driver == 16, "a 20-byte fill at an address that is not 16-aligned was not matched word by word from its own start");
        check(runs == Runs{{0, 4}, {12, 4}, {24, 8}}, "the title's words around and inside a 20-byte fill at an address that is not 16-aligned were not kept");
    }
    {
        AgcDriver::FrameRecorder::GpuStores stores;
        stores.Fill(Base + 4, 20, Pattern);
        const std::array<std::byte, 2> stored{std::byte{0x5a}, std::byte{0x6b}};
        stores.Store(Base + 14, stored);
        const auto title = fillWords({0x11111111u, Pattern[0], Pattern[1], 0x6b5ac3c3u, Pattern[3], Pattern[0], 0x33333333u});
        const auto driver = stores.KeepTitleWords(Base, title, runs, false);
        check(driver == 20, "a store that split a 20-byte fill at an address that is not 16-aligned changed the pattern of the pieces it left");
        check(runs == Runs{{0, 4}, {24, 4}}, "a store that split a 20-byte fill at an address that is not 16-aligned kept driver words as the title's");
    }
}

void testEopTokens() {
    Frames frames;
    auto output = std::make_shared<ReplayOutput>(frames);
    AgcDriverRegisterVideoOutput_nid_postfix(7, output);
    std::barrier together(2);
    std::atomic<int> wrong{0};
    const auto worker = [&](int lane) {
        for (int round = 0; round < 2000; ++round) {
            const auto requested = AgcDriver::EopFlipTokenBase + round * 8 + lane * 2;
            together.arrive_and_wait();
            try {
                if (AgcDriverReserveEopFlipAt_nid_postfix({7, -1, 1, 0}, requested) != requested) ++wrong;
            } catch (const std::exception&) { ++wrong; }
        }
    };
    std::thread first(worker, 0), second(worker, 1);
    first.join();
    second.join();
    check(wrong.load() == 0, "concurrent explicit EOP reservations returned the wrong token");
    const auto high = AgcDriver::EopFlipTokenBase + 20000;
    check(AgcDriverReserveEopFlipAt_nid_postfix({7, -1, 1, 0}, high) == high, "explicit high token was not reserved");
    check(AgcDriverReserveEopFlipAt_nid_postfix({7, -1, 1, 0}, high - 1) == high - 1, "explicit lower token was not reserved");
    check(AgcDriverReserveEopFlip_nid_postfix({7, -1, 1, 0}) == high + 1, "ordinary reservation reused an explicit token");
    bool rejected = false;
    try { AgcDriverReserveEopFlipAt_nid_postfix({7, -1, 1, 0}, high); }
    catch (const std::runtime_error&) { rejected = true; }
    check(rejected, "duplicate explicit token was not rejected");
    AgcDriverUnregisterVideoOutput_nid_postfix(7, output);
}

class ReservationOutput final : public AgcDriver::IVideoOutput {
public:
    explicit ReservationOutput(Frames& frames) : frames(frames) {}
    std::shared_ptr<AgcDriver::IFlipRequest> Reserve(const AgcDriver::FlipInfo&) override {
        ++reservations;
        if (failure) std::rethrow_exception(failure);
        return available ? std::make_shared<ReplayFlip>(frames) : nullptr;
    }
    void Fail(std::exception_ptr error) noexcept override { frames.Failed(error); }
    std::exception_ptr failure;
    bool available = true;
    std::size_t reservations = 0;

private:
    Frames& frames;
};

FrameCall reservationCall(std::uint32_t token) {
    FrameCall call;
    call.kind = FrameCallKind::ReserveEopFlip;
    call.values = {7, static_cast<std::uint64_t>(-1), 1, 99, token};
    return call;
}

template <typename TException>
void expectReservationFailure(Replay& replay, const FrameCall& call) {
    const auto kept = replay.keptReservations.load();
    bool failed = false;
    try { replay.runWindow(std::span(&call, 1)); }
    catch (const TException&) { failed = true; }
    check(failed, "the replay accepted a failed EOP reservation");
    check(replay.keptReservations.load() == kept, "a failed EOP reservation was counted as kept");
}

void testRepeatedReservations(const std::filesystem::path& directory, bool driverFailure) {
    FrameCaptureWriter writer(directory);
    writer.Finish("{}");
    const FrameCaptureReader reader(directory);
    Options options;
    options.pace = false;
    options.release = false;
    Replay replay{options, reader};
    auto output = std::make_shared<ReservationOutput>(replay.frames);
    AgcDriverRegisterVideoOutput_nid_postfix(7, output);
    AgcDriverRegisterVideoOutput_nid_postfix(8, output);
    const auto call = reservationCall(AgcDriver::EopFlipTokenBase);
    replay.execute(call);
    expectReservationFailure<AgcDriver::EopFlipAlreadyReserved>(replay, call);
    replay.pass = 1;
    if (driverFailure) {
        AgcDriverReportFailure_nid_postfix(std::make_exception_ptr(std::runtime_error("reservation driver failure")));
        expectReservationFailure<std::runtime_error>(replay, call);
        bool failed = false;
        try { AgcDriverShutdown_nid_postfix(); }
        catch (const std::runtime_error& error) { failed = std::string_view(error.what()) == "reservation driver failure"; }
        check(failed, "the injected driver failure was not propagated at shutdown");
        return;
    }
    replay.runWindow(std::span(&call, 1));
    check(replay.keptReservations.load() == 1 && output->reservations == 1, "a compatible pending reservation was not kept without allocating again");
    for (std::size_t field = 0; field < 4; ++field) {
        auto different = call;
        ++different.values[field];
        expectReservationFailure<std::runtime_error>(replay, different);
    }
    auto missing = call;
    missing.values[0] = 9;
    expectReservationFailure<std::runtime_error>(replay, missing);
    expectReservationFailure<std::runtime_error>(replay, reservationCall(AgcDriver::EopFlipTokenBase - 1));
    expectReservationFailure<std::runtime_error>(replay, reservationCall(AgcDriver::EopFlipTokenLimit + 1));
    const auto fresh = reservationCall(AgcDriver::EopFlipTokenBase + 1);
    output->failure = std::make_exception_ptr(std::bad_alloc{});
    expectReservationFailure<std::bad_alloc>(replay, fresh);
    output->failure = std::make_exception_ptr(std::runtime_error("reservation output failure"));
    expectReservationFailure<std::runtime_error>(replay, fresh);
    output->failure = nullptr;
    output->available = false;
    expectReservationFailure<std::runtime_error>(replay, fresh);
    output->available = true;
    AgcDriverUnregisterVideoOutput_nid_postfix(7, output);
    auto replacement = std::make_shared<ReservationOutput>(replay.frames);
    AgcDriverRegisterVideoOutput_nid_postfix(7, replacement);
    replay.runWindow(std::span(&call, 1));
    check(replay.keptReservations.load() == 1 && replacement->reservations == 1, "a closed output's token was kept after reopening");
    AgcDriverUnregisterVideoOutput_nid_postfix(7, replacement);
    AgcDriverUnregisterVideoOutput_nid_postfix(8, output);
}

class WaitingOutput final : public AgcDriver::IVideoOutput {
public:
    WaitingOutput(Frames& frames, const std::uint32_t* label) : frames(frames), label(label) {}
    std::shared_ptr<AgcDriver::IFlipRequest> Reserve(const AgcDriver::FlipInfo&) override {
        const auto deadline = Clock::now() + std::chrono::seconds(2);
        while (std::atomic_ref<std::uint32_t>(*const_cast<std::uint32_t*>(label)).load(std::memory_order_acquire) == 0) {
            check(Clock::now() < deadline, "a blocking driver call prevented the later memory update");
            std::this_thread::yield();
        }
        return std::make_shared<ReplayFlip>(frames);
    }
    void Fail(std::exception_ptr error) noexcept override { frames.Failed(error); }

private:
    Frames& frames;
    const std::uint32_t* label;
};

void testTraceWindow(const std::filesystem::path& directory) {
    const char* traceDirectory = std::getenv("APS5_TRACE_DIR");
    check(traceDirectory != nullptr && AgcDriver::PerformanceTrace::Configured(), "the trace window test runs without APS5_TRACE_DIR and APS5_TRACE_FRAMES");
    const auto summaryPath = std::filesystem::path(traceDirectory) / "aps5-summary.jsonl";
    std::filesystem::remove(summaryPath);
    FrameCaptureWriter writer(directory);
    writer.Finish("{}");
    const FrameCaptureReader reader(directory);
    Options options;
    options.pace = false;
    options.release = false;
    Replay replay{options, reader};
    auto output = std::make_shared<ReplayOutput>(replay.frames);
    AgcDriverRegisterVideoOutput_nid_postfix(7, output);
    std::array<std::uint32_t, AgcDriver::FlipPacketWords> words{AgcDriver::FlipPacketHeader, 7, 0xffffffffu, 1, 0, 0};
    FrameCall flip;
    flip.kind = FrameCallKind::Submit;
    flip.thread = 1;
    flip.address = address(words.data());
    flip.size = words.size();
    const std::array calls{flip, flip, flip};
    replay.runWindow(calls);
    AgcDriverWaitIdle_nid_postfix();
    check(replay.frames.Times().size() == calls.size(), "a replayed flip was lost");
    AgcDriver::PerformanceTrace::StopOutput();
    std::ifstream summary(summaryPath);
    std::string line;
    check(static_cast<bool>(std::getline(summary, line)), "replayed frames did not open and close the trace window");
    check(line.find("\"presents\":2,") != std::string::npos, "the trace window did not count each replayed flip as a present");
    AgcDriverUnregisterVideoOutput_nid_postfix(7, output);
}

void testAwaitedLabelAcrossChunks(const std::filesystem::path& directory, std::size_t split) {
    constexpr std::uint64_t Ready = 0x1122334455667788ull;
    auto* bytes = allocate(FrameCaptureWriter::BlockBytes);
    auto* const label = reinterpret_cast<std::uint64_t*>(bytes);
    auto* const done = reinterpret_cast<std::uint32_t*>(bytes + 0x100);
    auto* const commands = reinterpret_cast<std::uint32_t*>(bytes + 0x1000);
    const auto value = std::as_bytes(std::span(&Ready, 1));
    FrameCaptureWriter writer(directory);
    writer.WriteDelta(1, 0, address(label), value.first(split));
    writer.WriteDelta(1, 0, address(label) + split, value.subspan(split));
    writer.Finish("{}");
    const FrameCaptureReader reader(directory);
    Options options;
    options.pace = false;
    options.release = false;
    Replay replay{options, reader};
    collectGroups(replay);
    check(replay.groups[1].size() == 2, "the capture did not keep the awaited label in two chunks");
    const std::array<std::uint32_t, 14> words{
        0xc0070000u | (0x93u << 8u), 0x13u, static_cast<std::uint32_t>(address(label)), static_cast<std::uint32_t>(address(label) >> 32u),
        static_cast<std::uint32_t>(Ready), static_cast<std::uint32_t>(Ready >> 32u), 0xffffffffu, 0xffffffffu, 0,
        0xc0030000u | (0x37u << 8u), 0x100u, static_cast<std::uint32_t>(address(done)), static_cast<std::uint32_t>(address(done) >> 32u), 1};
    std::memcpy(commands, words.data(), sizeof(words));
    AgcDriverSubmitGraphics_nid_postfix(commands, static_cast<std::uint32_t>(words.size()));
    const auto parked = [&] {
        std::array<AgcDriver::AwaitedWait, 8> waits{};
        const auto count = AgcDriverAwaitedWaits_nid_postfix(waits.data(), waits.size());
        return std::any_of(waits.begin(), waits.begin() + static_cast<std::ptrdiff_t>(count), [&](const auto& wait) { return wait.address == address(label) && wait.bytes == sizeof(std::uint64_t); });
    };
    auto deadline = std::chrono::steady_clock::now() + std::chrono::seconds(10);
    while (!parked() && std::chrono::steady_clock::now() < deadline) std::this_thread::yield();
    check(parked(), "the 64-bit wait never reached the awaited-wait registry");
    check(replay.restoreGroup(1, false).empty(), "an unheld awaited label was staged");
    deadline = std::chrono::steady_clock::now() + std::chrono::seconds(10);
    while (std::atomic_ref<std::uint32_t>(*done).load(std::memory_order_acquire) != 1 && std::chrono::steady_clock::now() < deadline) std::this_thread::yield();
    check(std::atomic_ref<std::uint32_t>(*done).load(std::memory_order_acquire) == 1, "the wait did not pass on the restored label");
    check(AgcDriver::GuestMemory::LoadAlignedLabel(address(label), sizeof(std::uint64_t)) == Ready, "the restored label differs from the captured value");
    AgcDriverWaitIdle_nid_postfix();
}

void testRewindControlAcrossChunks(const std::filesystem::path& directory) {
    auto* bytes = allocate(FrameCaptureWriter::BlockBytes);
    auto* const done = reinterpret_cast<std::uint32_t*>(bytes + 0x100);
    auto* const commands = reinterpret_cast<std::uint32_t*>(bytes + 0x1000);
    auto* const control = commands + 1;
    const auto valid = AgcDriver::Pm4::RewindValid;
    const auto value = std::as_bytes(std::span(&valid, 1));
    FrameCaptureWriter writer(directory);
    writer.WriteDelta(1, 0, address(control), value.first(sizeof(std::uint16_t)));
    writer.WriteDelta(1, 0, address(control) + sizeof(std::uint16_t), value.subspan(sizeof(std::uint16_t)));
    writer.Finish("{}");
    const FrameCaptureReader reader(directory);
    Options options;
    options.pace = false;
    options.release = false;
    Replay replay{options, reader};
    collectGroups(replay);
    check(replay.groups[1].size() == 2, "the capture did not keep the REWIND control in two chunks");
    const std::array<std::uint32_t, 7> words{0xc0005900u, 0, 0xc0030000u | (0x37u << 8u), 0x100u, static_cast<std::uint32_t>(address(done)), static_cast<std::uint32_t>(address(done) >> 32u), 1};
    std::memcpy(commands, words.data(), sizeof(words));
    AgcDriverSubmitGraphics_nid_postfix(commands, static_cast<std::uint32_t>(words.size()));
    const auto parked = [&] {
        std::array<AgcDriver::AwaitedWait, 8> waits{};
        const auto count = AgcDriverAwaitedWaits_nid_postfix(waits.data(), waits.size());
        return std::any_of(waits.begin(), waits.begin() + static_cast<std::ptrdiff_t>(count), [&](const auto& wait) { return wait.address == address(control) && Replay::rewindWait(wait); });
    };
    auto deadline = std::chrono::steady_clock::now() + std::chrono::seconds(10);
    while (!parked() && std::chrono::steady_clock::now() < deadline) std::this_thread::yield();
    check(parked(), "the REWIND never reached the awaited-wait registry");
    check(replay.restoreGroup(1, false).empty(), "a parked REWIND control was staged");
    deadline = std::chrono::steady_clock::now() + std::chrono::seconds(10);
    while (std::atomic_ref<std::uint32_t>(*done).load(std::memory_order_acquire) != 1 && std::chrono::steady_clock::now() < deadline) std::this_thread::yield();
    check(std::atomic_ref<std::uint32_t>(*done).load(std::memory_order_acquire) == 1, "the REWIND tail did not run on the restored control");
    check(std::atomic_ref<std::uint32_t>(*control).load(std::memory_order_acquire) == valid, "the restored REWIND control differs from the captured value");
    AgcDriverWaitIdle_nid_postfix();
}

void testHeldLabelOverlappedByLaterChunk(const std::filesystem::path& directory) {
    constexpr std::uint64_t Ready = 0x1122334455667788ull;
    constexpr std::uint16_t Patch = 0xabcd;
    auto* bytes = allocate(FrameCaptureWriter::BlockBytes);
    auto* const label = reinterpret_cast<std::uint64_t*>(bytes);
    FrameCaptureWriter writer(directory);
    writer.WriteDelta(1, 0, address(label), std::as_bytes(std::span(&Ready, 1)));
    writer.WriteDelta(1, 0, address(label) + sizeof(std::uint16_t), std::as_bytes(std::span(&Patch, 1)));
    writer.Finish("{}");
    const FrameCaptureReader reader(directory);
    Options options;
    options.pace = false;
    options.release = false;
    Replay replay{options, reader};
    collectGroups(replay);
    check(replay.groups[1].size() == 2, "the capture did not keep the held label in two chunks");
    AgcDriver::AwaitedWait wait;
    wait.address = address(label);
    wait.reference = Ready;
    wait.mask = ~std::uint64_t{0};
    wait.function = 3;
    wait.bytes = sizeof(std::uint64_t);
    auto expected = Ready;
    std::memcpy(reinterpret_cast<std::byte*>(&expected) + sizeof(std::uint16_t), &Patch, sizeof(Patch));
    const auto staged = replay.restoreGroup(1, false, {wait});
    check(staged.size() == 1 && staged.front().address == address(label) && staged.front().value.size() == sizeof(std::uint64_t), "the held label was not staged once at its wait's width");
    std::uint64_t value = 0;
    std::memcpy(&value, staged.front().value.data(), sizeof(value));
    check(value == expected, "the held label was staged with a value that a later overlapping chunk replaced");
    check(AgcDriver::GuestMemory::LoadAlignedLabel(address(label), sizeof(std::uint64_t)) == 0, "the held label was written before its release");
}

void testHeldWaitsOverlapping(const std::filesystem::path& directory) {
    constexpr std::uint64_t Before = 0x0000000700000000ull;
    constexpr std::uint16_t Patch = 0x1234;
    auto* bytes = allocate(FrameCaptureWriter::BlockBytes);
    auto* const label = reinterpret_cast<std::uint64_t*>(bytes);
    std::atomic_ref<std::uint64_t>(*label).store(Before, std::memory_order_release);
    FrameCaptureWriter writer(directory);
    writer.WriteDelta(1, 0, address(label), std::as_bytes(std::span(&Patch, 1)));
    writer.Finish("{}");
    const FrameCaptureReader reader(directory);
    Options options;
    options.pace = false;
    options.release = false;
    Replay replay{options, reader};
    collectGroups(replay);
    AgcDriver::AwaitedWait high;
    high.address = address(label) + sizeof(std::uint32_t);
    high.reference = 9;
    high.mask = 0xffffffffu;
    high.function = 3;
    high.bytes = sizeof(std::uint32_t);
    AgcDriver::AwaitedWait whole;
    whole.address = address(label);
    whole.reference = Before | Patch;
    whole.mask = ~std::uint64_t{0};
    whole.function = 3;
    whole.bytes = sizeof(std::uint64_t);
    const auto staged = replay.restoreGroup(1, false, {high, whole});
    check(staged.size() == 1 && staged.front().address == address(label) && staged.front().value.size() == sizeof(std::uint64_t), "the held qword wait was not staged once over the dword wait inside it");
    std::uint64_t value = 0;
    std::memcpy(&value, staged.front().value.data(), sizeof(value));
    check(value == (Before | Patch), "the held qword was staged with a value other than the one the group leaves");
    check(AgcDriver::GuestMemory::LoadAlignedLabel(address(label), sizeof(std::uint64_t)) == Before, "a held qword wait was written before its release");
}

void testStagedWordKeepsLaterBytes(const std::filesystem::path& directory) {
    constexpr std::uint64_t Before = 0x0000000700000000ull;
    constexpr std::uint64_t Landed = 0x0000000900ab0000ull;
    constexpr std::uint16_t Patch = 0x1234;
    auto* bytes = allocate(FrameCaptureWriter::BlockBytes);
    auto* const label = reinterpret_cast<std::uint64_t*>(bytes);
    std::atomic_ref<std::uint64_t>(*label).store(Before, std::memory_order_release);
    FrameCaptureWriter writer(directory);
    writer.WriteDelta(1, 0, address(label), std::as_bytes(std::span(&Patch, 1)));
    writer.Finish("{}");
    const FrameCaptureReader reader(directory);
    Options options;
    options.pace = false;
    options.release = false;
    Replay replay{options, reader};
    collectGroups(replay);
    AgcDriver::AwaitedWait wait;
    wait.address = address(label);
    wait.reference = Landed | Patch;
    wait.mask = ~std::uint64_t{0};
    wait.function = 3;
    wait.bytes = sizeof(std::uint64_t);
    const auto staged = replay.restoreGroup(1, false, {wait});
    check(staged.size() == 1 && staged.front().value.size() == sizeof(std::uint64_t), "the held label was not staged once at its wait's width");
    check(AgcDriver::GuestMemory::LoadAlignedLabel(address(label), sizeof(std::uint64_t)) == Before, "the held label was written before its release");
    std::atomic_ref<std::uint64_t>(*label).store(Landed, std::memory_order_release);
    replay.releaseStaged(staged);
    const auto value = AgcDriver::GuestMemory::LoadAlignedLabel(address(label), sizeof(std::uint64_t));
    check(value == (Landed | Patch), "the staged label replaced bytes the capture did not record with the ones sampled before a store landed on them");
}

void testLateReleaseFromChunks(const std::filesystem::path& directory, bool split) {
    constexpr std::uint64_t Ready = 0x0000000911223344ull;
    auto* bytes = allocate(FrameCaptureWriter::BlockBytes);
    auto* const label = reinterpret_cast<std::uint64_t*>(bytes);
    std::atomic_ref<std::uint64_t>(*label).store(split ? 0 : (Ready & ~std::uint64_t{0xffffffffu}) | 1u, std::memory_order_release);
    const auto value = std::as_bytes(std::span(&Ready, 1));
    FrameCaptureWriter writer(directory);
    writer.WriteDelta(1, 0, address(label), value.first(sizeof(std::uint32_t)));
    if (split) writer.WriteDelta(1, 0, address(label) + sizeof(std::uint32_t), value.subspan(sizeof(std::uint32_t)));
    writer.Finish("{}");
    const FrameCaptureReader reader(directory);
    Options options;
    options.pace = false;
    options.release = false;
    Replay replay{options, reader};
    collectGroups(replay);
    check(replay.groups[1].size() == (split ? 2u : 1u), "the capture did not keep the awaited label's recorded bytes in the expected chunks");
    AgcDriver::AwaitedWait wait;
    wait.address = address(label);
    wait.reference = Ready;
    wait.mask = ~std::uint64_t{0};
    wait.function = 3;
    wait.bytes = sizeof(std::uint64_t);
    check(replay.writeRecordedValue(memoryCall(1, 1), wait), "a late 64-bit wait was not released from the recorded bytes of its label");
    check(AgcDriver::GuestMemory::LoadAlignedLabel(address(label), sizeof(std::uint64_t)) == Ready, "the late release did not leave the label the recorded bytes and the bytes the capture did not record");
    AgcDriver::AwaitedWait unmet = wait;
    unmet.reference = Ready + 1;
    std::atomic_ref<std::uint64_t>(*label).store(0, std::memory_order_release);
    check(!replay.writeRecordedValue(memoryCall(1, 1), unmet), "a late release published a recorded value its wait does not accept");
    check(AgcDriver::GuestMemory::LoadAlignedLabel(address(label), sizeof(std::uint64_t)) == 0, "a refused late release changed the label");
}

bool testPassWork() {
    const auto idle = workCounters();
    check(!idle.batchStamps, "batch stamps were on before the replay requested them");
    check(workJson(workSince(idle)) == ",\"draws\":0,\"dispatches\":0,\"gpu_busy_ms\":null,\"timed_batches\":0", "a pass without batch stamps reported work or a GPU time");
    check(drawProfileJson(drawProfileSince(drawProfileTotals())).empty(), "a pass without APS5_PROFILE_DRAW reported draw profile totals");
    std::unique_ptr<AgcDriver::VulkanDevice> device;
    try {
        device = std::make_unique<AgcDriver::VulkanDevice>();
    } catch (const AgcDriver::VulkanUnavailable& error) {
        if (std::getenv("ANYPS5_REQUIRE_VULKAN") != nullptr) throw;
        std::printf("skipped, no usable Vulkan device: %s\n", error.what());
        return false;
    }
    if (!device->DmaBufImportSelected() && !GuestMemoryLifetimeHasHostImports(device->Device())) return false;
    AgcDriverRequestBatchStamps_nid_postfix();
    const auto start = workCounters();
    check(start.batchStamps, "the replay's request did not turn batch stamps on");
    std::thread([] {
        auto& counters = AgcDriver::PacketCounters::ThisThread();
        counters.CountDraw();
        counters.CountDraw();
        counters.CountDispatch();
    }).join();
    auto* const block = allocate(65536);
    constexpr std::array<std::uint32_t, 4> pattern{1, 2, 3, 4};
    {
        std::lock_guard lock(AgcDriver::GuestMemory::GpuMutex());
        check(device->FillBuffer(address(block), 4096, pattern), "the device did not fill guest memory on the GPU");
    }
    device->WaitIdle();
    const auto work = workSince(start);
    check(work.draws == 2 && work.dispatches == 1, "the pass did not count the draws and the dispatch its workers executed");
    check(work.batchStamps && work.stampedBatches != 0, "the batch of the fill was not timed");
    const auto json = workJson(work);
    check(json.starts_with(",\"draws\":2,\"dispatches\":1,\"gpu_busy_ms\":") && json.find("null") == std::string::npos && json.ends_with(",\"timed_batches\":" + std::to_string(work.stampedBatches)), "the pass did not report the GPU time of its timed batches");
    return true;
}

void testPassDrawProfile() {
    const auto start = drawProfileTotals();
    check(start.enabled, "APS5_PROFILE_DRAW did not enable the draw profile totals");
    std::thread([] {
        AgcDriver::PerformanceCounters::AddPacketNanoseconds(true, 2500000);
        AgcDriver::PerformanceCounters::AddPacketNanoseconds(false, 1250000);
    }).join();
    const auto json = drawProfileJson(drawProfileSince(start));
    check(json == ",\"profiled_draws\":0,\"draw_packet_ms\":2.500,\"dispatch_packet_ms\":1.250,\"draw_phase_totals_ms\":{\"validate\":0.000,\"vertex\":0.000,\"setup\":0.000,\"readTarget\":0.000,\"prepare\":0.000,\"lookup\":0.000,\"resources\":0.000,\"pipeline\":0.000,\"record\":0.000,\"keep\":0.000,\"sync\":0.000,\"writeBack\":0.000,\"describe\":0.000}", "a pass did not report the packet time its workers added and every draw phase");
}

void testBlockingSubmission(const std::filesystem::path& directory) {
    auto* bytes = allocate(FrameCaptureWriter::BlockBytes);
    auto* label = reinterpret_cast<std::uint32_t*>(bytes);
    const std::uint32_t ready = 1;
    FrameCaptureWriter writer(directory);
    writer.WriteDelta(1, 0, address(label), std::as_bytes(std::span(&ready, 1)));
    writer.Finish("{}");
    const FrameCaptureReader reader(directory);
    Options options;
    options.pace = false;
    options.release = false;
    Replay replay{options, reader};
    collectGroups(replay);
    auto output = std::make_shared<WaitingOutput>(replay.frames, label);
    AgcDriverRegisterVideoOutput_nid_postfix(7, output);
    std::array<std::uint32_t, AgcDriver::FlipPacketWords> words{AgcDriver::FlipPacketHeader, 7, 0xffffffffu, 1, 0, 0};
    for (const auto kind : {FrameCallKind::Submit, FrameCallKind::Flip, FrameCallKind::ReserveEopFlip}) {
        *label = 0;
        FrameCall submit;
        submit.kind = kind;
        submit.thread = 1;
        submit.address = address(words.data());
        submit.size = words.size();
        submit.values = {7, static_cast<std::uint64_t>(-1), 1, 0, AgcDriver::EopFlipTokenBase};
        const std::array calls{submit, memoryCall(1, 2)};
        replay.runWindow(calls);
        check(*label == ready && replay.unfinished == 0, "blocking submission did not complete");
    }
    check(replay.frames.Times().size() == 2, "blocking submissions lost a flip");
    AgcDriverUnregisterVideoOutput_nid_postfix(7, output);
}

void testClippedHostShader(const std::filesystem::path& directory) {
    constexpr std::size_t Page = AgcDriver::FrameRecorder::HostPageBytes;
    constexpr std::size_t CodeBytes = 256;
#ifdef _WIN32
    auto* memory = static_cast<std::byte*>(VirtualAlloc(nullptr, 2 * Page, MEM_RESERVE | MEM_COMMIT, PAGE_READWRITE));
#else
    void* mapped = mmap(nullptr, 2 * Page, PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANONYMOUS, -1, 0);
    auto* memory = mapped != MAP_FAILED ? static_cast<std::byte*>(mapped) : nullptr;
#endif
    check(memory != nullptr, "host shader allocation failed");
    {
        GuestAllocations::Mutation mutation;
        mutation.Add(memory + 32, Page / 2, true, false, true);
    }
    auto* shader = reinterpret_cast<Shader*>(memory + 64);
    auto* code = memory + 64 + sizeof(Shader);
    auto* recorder = AgcDriver::FrameRecorder::Active();
    check(recorder != nullptr, "frame recorder is disabled");
    recorder->FrameBoundary();
    *shader = {};
    shader->file_header = 0x34333231u;
    shader->version = 0x18u;
    shader->header_size = sizeof(Shader);
    shader->shader_size = CodeBytes;
    shader->code = code;
    std::fill_n(code, CodeBytes, std::byte{0x51});
    recorder->RegisterShader(shader);
    std::fill_n(code, CodeBytes, std::byte{0x52});
    recorder->RegisterShader(shader);
    recorder->FrameBoundary();
    const FrameCaptureReader reader(directory);
    check(lastDeltaByte(reader, code) == std::byte{0x52}, "the capture lost a rewrite of host shader code in a page a captured range covers only in part");
}

void testShaderCode(const std::filesystem::path& directory, bool host, std::string_view mode = {}) {
    const bool prologue = mode.starts_with("shader_prologue_");
    const bool readOnly = mode.ends_with("readonly");
    const bool cacheHit = mode == "shader_host_cache_hit";
    const bool hostHeader = readOnly || cacheHit || mode.ends_with("header");
    std::byte* hostMemory = nullptr;
    auto* bytes = allocate(1u << 20);
    auto* shader = reinterpret_cast<Shader*>(bytes);
    auto* code = bytes + (1u << 19) + 256;
    constexpr std::size_t CodeBytes = 3 * FrameCaptureWriter::BlockBytes;
#if defined(_WIN32) || defined(__linux__) || defined(__APPLE__)
    if (host) {
#ifdef _WIN32
        auto* memory = static_cast<std::byte*>(VirtualAlloc(nullptr, CodeBytes + 4096, MEM_RESERVE | MEM_COMMIT, PAGE_READWRITE));
#else
        void* mapped = mmap(nullptr, CodeBytes + 4096, PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANONYMOUS, -1, 0);
        auto* memory = mapped != MAP_FAILED ? static_cast<std::byte*>(mapped) : nullptr;
#endif
        check(memory != nullptr, "host shader allocation failed");
        if (!prologue) {
            GuestAllocations::Mutation mutation;
            mutation.Add(memory, CodeBytes + 4096, true, true, true, !cacheHit);
        }
        if (mode == "shader_prologue_partial") {
            GuestAllocations::Mutation mutation;
            mutation.Add(memory + 1024, 1024, true, false, false);
        }
        hostMemory = memory;
        if (hostHeader) shader = reinterpret_cast<Shader*>(memory);
        code = memory + 256;
    }
#endif
    *shader = {};
    shader->file_header = 0x34333231u;
    shader->version = 0x18u;
    shader->header_size = sizeof(Shader);
    shader->shader_size = CodeBytes;
    shader->code = code;
    auto* recorder = AgcDriver::FrameRecorder::Active();
    check(recorder != nullptr, "frame recorder is disabled");
    if (!prologue) recorder->FrameBoundary();
    std::vector<std::byte> expected(CodeBytes);
    for (std::size_t i = 0; i < expected.size(); ++i) expected[i] = static_cast<std::byte>(i * 31 + 17);
    std::memcpy(code, expected.data(), expected.size());
    std::vector<std::byte> expectedHeader(sizeof(Shader));
    std::memcpy(expectedHeader.data(), shader, expectedHeader.size());
    if (readOnly) {
#ifdef _WIN32
        DWORD previous = 0;
        check(VirtualProtect(hostMemory, CodeBytes + 4096, PAGE_READONLY, &previous) != 0, "cannot protect host shader pages");
#elif defined(__linux__) || defined(__APPLE__)
        check(mprotect(hostMemory, CodeBytes + 4096, PROT_READ) == 0, "cannot protect host shader pages");
#endif
    }
    recorder->RegisterShader(shader);
    if (cacheHit) {
        using AgcDriver::DriverDetail::DriverTestAccess;
        const auto serial = DriverTestAccess::Accept();
        bool waited = false;
        recorder->SetSettlementWaitObserverForTest([&] {
            waited = true;
            DriverTestAccess::Complete(serial);
        });
        recorder->RegisterShader(shader);
        recorder->SetSettlementWaitObserverForTest({});
        if (!waited) DriverTestAccess::Complete(serial);
        check(!waited, "an unchanged GPU-read-only shader page waited for unrelated work");
    }
    recorder->FrameBoundary();
    if (prologue) recorder->FrameBoundary();
    const FrameCaptureReader reader(directory);
    if (cacheHit) {
        const auto registration = std::ranges::find_if(reader.Calls(), [](const auto& call) { return call.kind == FrameCallKind::RegisterShader; });
        check(registration != reader.Calls().end() && std::next(registration) != reader.Calls().end() && std::next(registration)->kind == FrameCallKind::RegisterShader,
              "an unchanged shader registration is missing or published a delta");
    }
    if (mode == "shader_prologue_partial") validateRangeOverlaps(reader);
    std::vector<std::byte> captured(CodeBytes);
    std::vector<std::byte> capturedHeader(sizeof(Shader));
    const auto applyBytes = [&](const FrameMemoryChunk& chunk, std::uint64_t target, std::span<std::byte> bytes) {
        const auto begin = std::max(target, chunk.address);
        const auto end = std::min(target + bytes.size(), chunk.address + chunk.bytes);
        if (begin >= end) return;
        const auto data = reader.Read(chunk);
        std::memcpy(bytes.data() + begin - target, data.data() + begin - chunk.address, end - begin);
    };
    const auto apply = [&](const FrameMemoryChunk& chunk) {
        applyBytes(chunk, address(code), captured);
        if (hostHeader) applyBytes(chunk, address(shader), capturedHeader);
    };
    for (const auto& chunk : reader.Chunks()) if (chunk.kind == FrameMemoryKind::Snapshot) apply(chunk);
    bool registered = false;
    for (const auto& call : reader.Calls()) {
        if (call.kind == FrameCallKind::RegisterShader) {
            registered = true;
            break;
        }
        if (call.kind != FrameCallKind::Memory) continue;
        for (const auto& chunk : reader.Chunks()) {
            if (chunk.kind == FrameMemoryKind::Delta && chunk.group == call.values.at(0)) apply(chunk);
        }
    }
    if (hostHeader && captured == expected) check(capturedHeader == expectedHeader, "the host shader header was not captured before registration");
    if (readOnly && captured == expected) {
        const bool protectedHeader = std::ranges::any_of(reader.Chunks(), [&](const auto& chunk) {
            return chunk.kind == FrameMemoryKind::Range && chunk.address <= address(shader) &&
                address(shader) - chunk.address < chunk.bytes && (chunk.access & AgcDriver::FrameRangeAccess::Writable) == 0;
        });
        check(protectedHeader, "the read-only host shader was recorded with write access");
    }
    check(registered && captured == expected, "the complete separate shader code was not captured before registration");
    CapturedMemory memory(reader);
    std::map<std::uint64_t, std::vector<const FrameMemoryChunk*>> groups;
    for (const auto& chunk : reader.Chunks()) {
        if (chunk.kind == FrameMemoryKind::Delta) groups[chunk.group].push_back(&chunk);
    }
    std::optional<std::vector<std::byte>> listed;
    for (const auto& call : reader.Calls()) {
        if (call.kind == FrameCallKind::RegisterShader) {
            listed = memory.Read(address(code), CodeBytes);
            break;
        }
        if (call.kind != FrameCallKind::Memory) continue;
        if (const auto found = groups.find(call.values.at(0)); found != groups.end()) memory.Apply(found->second);
    }
    check(listed && *listed == expected, "the offline shader listing read other code than the capture holds at the registration");
}

void testDeltaPaths(const std::filesystem::path& directory, std::string_view mode) {
    constexpr std::size_t Block = FrameCaptureWriter::BlockBytes;
    constexpr std::size_t PieceBytes = Block + Block / 2;
    const bool host = mode != "shader_unaligned_restored";
    const bool rewritten = mode == "shader_host_rewritten";
    const std::size_t codeBytes = host ? 3 * Block : Block;
    Shader* shader = nullptr;
    std::byte* code = nullptr;
    if (host) {
        shader = reinterpret_cast<Shader*>(allocate(1u << 20));
        std::byte* memory = nullptr;
#ifdef _WIN32
        memory = static_cast<std::byte*>(VirtualAlloc(nullptr, codeBytes + 4096, MEM_RESERVE | MEM_COMMIT, PAGE_READWRITE));
#elif defined(__linux__)
        void* mapped = mmap(nullptr, codeBytes + 4096, PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANONYMOUS, -1, 0);
        memory = mapped != MAP_FAILED ? static_cast<std::byte*>(mapped) : nullptr;
#endif
        check(memory != nullptr, "host shader allocation failed");
        GuestAllocations::Mutation mutation;
        mutation.Add(memory, codeBytes + 4096, true, true, true);
        code = memory + 256;
    } else {
        auto* block = static_cast<std::byte*>(GuestArena::GuestArenaAllocate_nid_postfix(2 * Block, Block));
        check(block != nullptr, "guest reservation failed");
        GuestArena::GuestArenaRelease_nid_postfix(block, 2 * Block);
        auto* piece = block + Block / 2;
        GuestArena::GuestArenaCommit_nid_postfix(piece, PieceBytes, 0x04, PieceBytes);
#ifdef _WIN32
        AgcDriver::GuestMemory::Unwatch(address(piece), PieceBytes);
#endif
        check(!AgcDriver::GuestMemory::Watched(address(piece), PieceBytes), "the unaligned shader range is write-watched");
        GuestAllocations::Mutation mutation;
        mutation.Add(piece, PieceBytes, true, true, false);
        shader = reinterpret_cast<Shader*>(piece);
        code = piece + 256;
    }
    *shader = {};
    shader->file_header = 0x34333231u;
    shader->version = 0x18u;
    shader->header_size = sizeof(Shader);
    shader->shader_size = codeBytes;
    shader->code = code;
    auto* recorder = AgcDriver::FrameRecorder::Active();
    check(recorder != nullptr, "frame recorder is disabled");
    recorder->FrameBoundary();
    const auto store = [&](unsigned seed) {
        std::vector<std::byte> bytes(codeBytes);
        for (std::size_t i = 0; i < bytes.size(); ++i) bytes[i] = static_cast<std::byte>(i * 31 + seed);
        std::memcpy(code, bytes.data(), bytes.size());
        return bytes;
    };
    const auto checked = rewritten ? FrameCallKind::RegisterShader : FrameCallKind::Flip;
    const auto call = [&](FrameCallKind kind) {
        if (kind == FrameCallKind::Flip) recorder->Flip(AgcDriver::FlipInfo{}, {});
        else recorder->RegisterShader(shader);
    };
    const auto expected = store(17);
    call(checked);
    store(29);
    call(rewritten ? FrameCallKind::Flip : FrameCallKind::RegisterShader);
    store(17);
    call(checked);
    recorder->FrameBoundary();
    const FrameCaptureReader reader(directory);
    CapturedMemory memory(reader);
    std::map<std::uint64_t, std::vector<const FrameMemoryChunk*>> groups;
    for (const auto& chunk : reader.Chunks()) {
        if (chunk.kind == FrameMemoryKind::Delta) groups[chunk.group].push_back(&chunk);
    }
    std::size_t seen = 0;
    std::optional<std::vector<std::byte>> replayed;
    for (const auto& captured : reader.Calls()) {
        if (captured.kind == checked && ++seen == 2) {
            replayed = memory.Read(address(code), codeBytes);
            break;
        }
        if (captured.kind != FrameCallKind::Memory) continue;
        if (const auto found = groups.find(captured.values.at(0)); found != groups.end()) memory.Apply(found->second);
    }
    check(seen == 2, "the capture lost a call of the test");
    check(replayed && *replayed == expected, rewritten ? "the second registration replays the host code a flip's delta wrote, not the code the title registered again" :
        host ? "after the second flip the replay keeps the host code a shader delta wrote, not the code the title restored" :
        "after the second flip the replay keeps the code a shader delta wrote into an unaligned unwatched range, not the code the title restored");
}

void testRemappedRange(const std::filesystem::path& directory) {
    constexpr std::size_t Block = FrameCaptureWriter::BlockBytes;
    auto* recorder = AgcDriver::FrameRecorder::Active();
    check(recorder != nullptr, "frame recorder is disabled");
    recorder->FrameBoundary();
    auto* piece = static_cast<std::byte*>(GuestArena::GuestArenaAllocate_nid_postfix(Block, Block));
    check(piece != nullptr, "guest reservation failed");
    GuestArena::GuestArenaCommit_nid_postfix(piece, Block, 0x04, Block);
#ifdef _WIN32
    AgcDriver::GuestMemory::Unwatch(address(piece), Block);
#endif
    check(!AgcDriver::GuestMemory::Watched(address(piece), Block), "the remapped range is write-watched");
    const auto map = [&] {
        GuestAllocations::Mutation mutation;
        mutation.Add(piece, Block, true, true, false);
    };
    const std::vector<std::byte> first(Block, std::byte{0x3a});
    const std::vector<std::byte> second(Block, std::byte{0xc5});
    std::memcpy(piece, first.data(), Block);
    map();
    recorder->Flip(AgcDriver::FlipInfo{}, {});
    recorder->Flip(AgcDriver::FlipInfo{}, {});
    {
        GuestAllocations::Mutation mutation;
        mutation.Remove(piece);
    }
    map();
    std::memcpy(piece, second.data(), Block);
    recorder->Flip(AgcDriver::FlipInfo{}, {});
    std::memcpy(piece, first.data(), Block);
    recorder->Flip(AgcDriver::FlipInfo{}, {});
    recorder->FrameBoundary();
    const FrameCaptureReader reader(directory);
    CapturedMemory memory(reader);
    std::map<std::uint64_t, std::vector<const FrameMemoryChunk*>> groups;
    for (const auto& chunk : reader.Chunks()) {
        if (chunk.kind == FrameMemoryKind::Delta) groups[chunk.group].push_back(&chunk);
    }
    std::vector<std::optional<std::vector<std::byte>>> replayed;
    for (const auto& call : reader.Calls()) {
        if (call.kind == FrameCallKind::Flip) replayed.push_back(memory.Read(address(piece), Block));
        if (call.kind != FrameCallKind::Memory) continue;
        if (const auto found = groups.find(call.values.at(0)); found != groups.end()) memory.Apply(found->second);
    }
    check(replayed.size() == 4, "the capture lost a flip of the test");
    check(replayed[2] == second, "the replay does not see the bytes the title wrote into the range mapped again at the same address");
    check(replayed[3] == first, "after the title restored the bytes sampled before the range was mapped again, the replay keeps the bytes written after the remap");
}

void testHostShaderPageGpuStore(const std::filesystem::path& directory) {
    constexpr std::size_t Page = AgcDriver::FrameRecorder::HostPageBytes;
    constexpr std::size_t CodeBytes = 256;
    constexpr std::uint32_t Stored = 0x600dcafeu;
    auto* block = allocate(1u << 20);
    auto* shader = reinterpret_cast<Shader*>(block);
    auto* commands = reinterpret_cast<std::uint32_t*>(block + Page);
#ifdef _WIN32
    auto* host = static_cast<std::byte*>(VirtualAlloc(nullptr, Page, MEM_RESERVE | MEM_COMMIT, PAGE_READWRITE));
#else
    void* mapped = mmap(nullptr, Page, PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANONYMOUS, -1, 0);
    auto* host = mapped != MAP_FAILED ? static_cast<std::byte*>(mapped) : nullptr;
#endif
    check(host != nullptr, "host shader allocation failed");
    {
        GuestAllocations::Mutation mutation;
        mutation.Add(host, Page, true, true, true);
    }
    auto* code = host + 256;
    auto* label = reinterpret_cast<std::uint32_t*>(host + 2048);
    *shader = {};
    shader->file_header = 0x34333231u;
    shader->version = 0x18u;
    shader->header_size = sizeof(Shader);
    shader->shader_size = CodeBytes;
    shader->code = code;
    auto* recorder = AgcDriver::FrameRecorder::Active();
    check(recorder != nullptr, "frame recorder is disabled");
    recorder->FrameBoundary();
    const auto store = [&](unsigned seed) {
        std::vector<std::byte> bytes(CodeBytes);
        for (std::size_t i = 0; i < bytes.size(); ++i) bytes[i] = static_cast<std::byte>(i * 31 + seed);
        std::memcpy(code, bytes.data(), bytes.size());
        return bytes;
    };
    store(17);
    recorder->RegisterShader(shader);
    const std::array<std::uint32_t, 5> write{0xc0033700u, 0x00100200u, static_cast<std::uint32_t>(address(label)), static_cast<std::uint32_t>(address(label) >> 32u), Stored};
    std::memcpy(commands, write.data(), sizeof(write));
    Packet packet{commands, static_cast<std::uint32_t>(write.size()), 0, {}};
    check(sceAgcDriverSubmitDcb(&packet) == 0, "the label write was not submitted");
    AgcDriverWaitIdle_nid_postfix();
    check(std::atomic_ref<std::uint32_t>(*label).load(std::memory_order_acquire) == Stored, "the queue did not write the label");
    const auto expected = store(29);
    recorder->RegisterShader(shader);
    recorder->FrameBoundary();
    const FrameCaptureReader reader(directory);
    CapturedMemory memory(reader);
    std::map<std::uint64_t, std::vector<const FrameMemoryChunk*>> groups;
    for (const auto& chunk : reader.Chunks()) {
        if (chunk.kind == FrameMemoryKind::Delta) groups[chunk.group].push_back(&chunk);
    }
    std::size_t registrations = 0;
    std::optional<std::vector<std::byte>> replayedCode;
    std::optional<std::vector<std::byte>> replayedLabel;
    for (const auto& call : reader.Calls()) {
        if (call.kind == FrameCallKind::RegisterShader && ++registrations == 2) {
            replayedCode = memory.Read(address(code), CodeBytes);
            replayedLabel = memory.Read(address(label), sizeof(std::uint32_t));
            break;
        }
        if (call.kind != FrameCallKind::Memory) continue;
        if (const auto found = groups.find(call.values.at(0)); found != groups.end()) memory.Apply(found->second);
    }
    check(registrations == 2, "the capture lost a registration of the test");
    check(replayedCode && *replayedCode == expected, "the shader delta of a host page did not hold the code the title stored before the second registration");
    std::uint32_t value = 0;
    std::memcpy(&value, replayedLabel->data(), sizeof(value));
    check(value != Stored, "the shader delta of a host page carried a label the GPU stored there, so a replay would see it before the work that writes it");
}

bool insideRanges(const FrameCaptureReader& reader, const FrameMemoryChunk& chunk) {
    std::map<std::uint64_t, std::uint64_t> ranges;
    for (const auto& range : reader.Chunks()) {
        if (range.kind == FrameMemoryKind::Range) ranges[range.address] = std::max(ranges[range.address], range.address + range.bytes);
    }
    auto cursor = chunk.address;
    for (const auto& [begin, end] : ranges) {
        if (begin <= cursor && cursor < end) cursor = end;
    }
    return cursor >= chunk.address + chunk.bytes;
}

void testShaderBlockHole(const std::filesystem::path& directory) {
    constexpr std::size_t Block = FrameCaptureWriter::BlockBytes;
    constexpr std::size_t Page = 4096;
    auto* block = static_cast<std::byte*>(GuestArena::GuestArenaAllocate_nid_postfix(2 * Block, Block));
    check(block != nullptr, "guest reservation failed");
    GuestArena::GuestArenaRelease_nid_postfix(block, 2 * Block);
    auto* tail = block + 8 * Page;
    for (const auto& [piece, bytes] : {std::pair{block, 7 * Page}, std::pair{tail, Block - 8 * Page}}) {
        GuestArena::GuestArenaCommit_nid_postfix(piece, bytes, 0x04, bytes);
#ifdef _WIN32
        AgcDriver::GuestMemory::Unwatch(address(piece), bytes);
#endif
        GuestAllocations::Mutation mutation;
        mutation.Add(piece, bytes, true, true, false);
    }
    auto* recorder = AgcDriver::FrameRecorder::Active();
    check(recorder != nullptr, "frame recorder is disabled");
    recorder->FrameBoundary();
    auto* shader = reinterpret_cast<Shader*>(tail + 0x2b0);
    *shader = {};
    shader->file_header = 0x34333231u;
    shader->version = 0x18u;
    shader->header_size = sizeof(Shader);
    recorder->RegisterShader(shader);
    recorder->FrameBoundary();
    const FrameCaptureReader reader(directory);
    bool shaderDelta = false;
    for (const auto& chunk : reader.Chunks()) {
        if (chunk.kind != FrameMemoryKind::Delta) continue;
        check(insideRanges(reader, chunk), "a memory delta of the shader's block reaches a page that no range of the capture holds");
        shaderDelta = shaderDelta || (chunk.address <= address(shader) && address(shader) + sizeof(Shader) <= chunk.address + chunk.bytes);
    }
    check(shaderDelta, "the capture holds no memory delta with the registered shader");
}

void testDeltaOutsideRanges(const std::filesystem::path& directory) {
    constexpr std::size_t Block = FrameCaptureWriter::BlockBytes;
    constexpr std::size_t Page = 4096;
    auto* block = static_cast<std::byte*>(GuestArena::GuestArenaAllocate_nid_postfix(Block, Block));
    check(block != nullptr, "guest reservation failed");
    GuestArena::GuestArenaRelease_nid_postfix(block, Block);
    std::uintptr_t base = 0;
    std::size_t arenaSize = 0;
    GuestArena::GuestArenaRange_nid_postfix(&base, &arenaSize);
    const std::vector<std::byte> delta(Block, std::byte{0x5a});
    FrameCaptureWriter writer(directory);
    writer.WriteRange(address(block), 7 * Page, FrameRangeKind::Section, ReadWrite, FrameRangeAccess::Readable | FrameRangeAccess::Writable);
    writer.WriteRange(address(block) + 8 * Page, Block - 8 * Page, FrameRangeKind::Section, ReadWrite, FrameRangeAccess::Readable | FrameRangeAccess::Writable);
    writer.WriteDelta(2, 0, address(block), delta);
    writer.WriteCall(memoryCall(2, 1));
    writer.Finish("{\"arena_base\":" + std::to_string(base) + "}");
    const FrameCaptureReader reader(directory);
    std::string message;
    try {
        restoreMemory(reader);
    } catch (const std::exception& error) {
        message = error.what();
    }
    char hole[48];
    std::snprintf(hole, sizeof(hole), "reaches 0x%llx", static_cast<unsigned long long>(address(block) + 7 * Page));
    check(message.find(hole) != std::string::npos, ("the replay accepted a memory delta across a page that no range of the capture maps: " + message).c_str());
}

void writeInspectionCapture(const std::filesystem::path& directory) {
    constexpr std::uint64_t Commands = 0x1000000001ull;
    constexpr std::uint64_t Header = 0x2000000000ull;
    constexpr std::uint64_t Code = 0x2000010000ull;
    const std::array<std::uint32_t, 27> commands{
        0x00010000u, 0xc0053c00u, 0xc0064900u, 0x80000000u, 0xffff1000u,
        0xc0053c00u, 0x13u, 0x12345678u, 0x9abcdef0u, 0x10203040u, 0xf0f0f0f0u, 4u,
        0xc0064900u, 1u, 2u, 3u, 4u, 5u, 6u, 7u,
        0xc0033700u, 0x500u, 0xdeadbeefu, 0x12u, 0x1337u,
        0x00030000u, 0xc0053c00u};
    std::array<std::uint8_t, 16> code{0, 1, 2, 3, 4, 5, 6, 7, 255, 128, 13, 10, 39, 36, 38, 0};
    Shader shader{};
    shader.code = reinterpret_cast<const void*>(static_cast<std::uintptr_t>(Code));
    shader.shader_size = code.size();
    FrameCaptureWriter writer(directory);
    writer.WriteRange(Commands, 6, FrameRangeKind::Host, ReadWrite, FrameRangeAccess::Readable);
    writer.WriteRange(Commands + 6, sizeof(commands) - 6, FrameRangeKind::Host, ReadWrite, FrameRangeAccess::Readable);
    writer.WriteRange(Header, sizeof(shader), FrameRangeKind::Host, ReadWrite, FrameRangeAccess::Readable);
    writer.WriteRange(Code, code.size(), FrameRangeKind::Host, ReadWrite, FrameRangeAccess::Readable);
    writer.WriteSnapshot(Header, std::as_bytes(std::span(&shader, 1)));
    writer.WriteSnapshot(Code, std::as_bytes(std::span(code)));
    writer.WriteDelta(1, 0, Commands, std::as_bytes(std::span(commands)));
    const std::uint32_t reference = 0x55667788u;
    writer.WriteDelta(2, 0, Commands + 9 * sizeof(std::uint32_t), std::as_bytes(std::span(&reference, 1)));
    code[0] = 0x42;
    writer.WriteDelta(3, 0, Code, std::as_bytes(std::span(code)));
    FrameCall call;
    const auto write = [&](FrameCallKind kind, std::uint64_t location, std::uint64_t size, std::vector<std::uint64_t> values = {}) {
        call.kind = kind;
        ++call.ordinal;
        call.address = location;
        call.size = size;
        call.values = std::move(values);
        call.thread = 7;
        call.queue = 0x42;
        call.accepted = 12;
        call.completed = 9;
        writer.WriteCall(call);
    };
    write(FrameCallKind::Submit, Commands, commands.size());
    write(FrameCallKind::Memory, 0, 0, {1});
    write(FrameCallKind::RegisterShader, Header, 0);
    write(FrameCallKind::FrameStart, 0, 0);
    write(FrameCallKind::Submit, Commands, commands.size());
    write(FrameCallKind::Memory, 0, 0, {2});
    write(FrameCallKind::Submit, Commands, commands.size());
    write(FrameCallKind::RegisterShader, Header, 0);
    write(FrameCallKind::Memory, 0, 0, {3});
    write(FrameCallKind::RegisterShader, Header, 0);
    write(FrameCallKind::Flip, 0, 0);
    write(FrameCallKind::ReserveEopFlip, 0, 0);
    write(FrameCallKind::Submit, 0x3000000000ull, 1);
    write(FrameCallKind::Submit, Commands, std::numeric_limits<std::uint64_t>::max());
    write(FrameCallKind::Submit, std::numeric_limits<std::uint64_t>::max() - 1, 1);
    write(FrameCallKind::Submit, Commands, 0);
    writer.Finish("{}");
}

void testColdPipelines() {
    const auto* inherited = std::getenv("APS5_HEADLESS_PIPELINE_CACHE");
    check(inherited != nullptr && std::string_view(inherited) == "1", "pipeline cache setting was not inherited");
    Options options;
    options.coldPipelines = true;
    ColdDriverCacheGuard firstColdCache;
    configureEnvironment(options, firstColdCache);
    check(std::getenv("APS5_HEADLESS_PIPELINE_CACHE") == nullptr, "cold replay kept the inherited pipeline cache setting");
    check(std::getenv("APS5_FRAME_CAPTURE") == nullptr, "replay kept the capture setting");
    const auto* diskCache = std::getenv("__GL_SHADER_DISK_CACHE");
    check(diskCache != nullptr && std::string_view(diskCache) == "0", "cold replay did not disable the driver shader disk cache");
    const auto* diskCachePath = std::getenv("__GL_SHADER_DISK_CACHE_PATH");
    check(!firstColdCache.dir.empty() && std::filesystem::exists(firstColdCache.dir), "cold replay did not create a temporary driver shader cache directory");
    check(diskCachePath != nullptr && std::filesystem::path(diskCachePath) == firstColdCache.dir, "cold replay did not point the driver shader cache at its temporary directory");
    const auto firstColdDir = firstColdCache.dir;
    firstColdCache.Cleanup();
    check(firstColdCache.dir.empty() && !std::filesystem::exists(firstColdDir), "cold replay cache cleanup did not remove the temporary directory");
    options.coldPipelines = false;
    ColdDriverCacheGuard warmCache;
    configureEnvironment(options, warmCache);
    const auto* warm = std::getenv("APS5_HEADLESS_PIPELINE_CACHE");
    check(warm != nullptr && std::string_view(warm) == "1", "warm replay did not enable the pipeline cache");
    check(warmCache.dir.empty(), "warm replay created a temporary driver shader cache directory");
#ifdef _WIN32
    _putenv_s("APS5_HEADLESS_PIPELINE_CACHE", "0");
#else
    setenv("APS5_HEADLESS_PIPELINE_CACHE", "0", 1);
#endif
    options.coldPipelines = true;
    ColdDriverCacheGuard secondColdCache;
    configureEnvironment(options, secondColdCache);
    check(std::getenv("APS5_HEADLESS_PIPELINE_CACHE") == nullptr, "cold replay kept a present zero pipeline cache setting");
    check(!secondColdCache.dir.empty() && std::filesystem::exists(secondColdCache.dir), "second cold replay did not create a temporary driver shader cache directory");
    const auto secondColdDir = secondColdCache.dir;
    secondColdCache.Cleanup();
    check(secondColdCache.dir.empty() && !std::filesystem::exists(secondColdDir), "second cold replay cache cleanup did not remove the temporary directory");
}

std::optional<std::pair<std::uint64_t, std::byte>> lastRecorded(const FrameCaptureReader& reader, const std::byte* at) {
    std::optional<std::pair<std::uint64_t, std::byte>> last;
    for (const auto& chunk : reader.Chunks()) {
        if ((chunk.kind != FrameMemoryKind::Delta && chunk.kind != FrameMemoryKind::Snapshot) || chunk.address > address(at) || address(at) >= chunk.address + chunk.bytes) continue;
        const std::uint64_t group = chunk.kind == FrameMemoryKind::Delta ? chunk.group : 0;
        if (last && group < last->first) continue;
        last = std::pair{group, reader.Read(chunk)[address(at) - chunk.address]};
    }
    return last;
}

std::string describeRecorded(const std::optional<std::pair<std::uint64_t, std::byte>>& last) {
    if (!last) return "in no memory delta and not in the snapshot";
    const auto where = last->first == 0 ? std::string("last recorded by the snapshot") : "last recorded in memory delta group " + std::to_string(last->first);
    return where + " with byte " + std::to_string(static_cast<int>(last->second));
}

std::atomic<std::byte*> trappedImage{nullptr};
std::atomic<bool> trappedStoreDeferred{false};

void storeTrappedImage(std::uint64_t begin, std::size_t bytes) {
    auto* const image = trappedImage.load();
    if (trappedStoreDeferred || image == nullptr || begin >= address(image) + FrameCaptureWriter::BlockBytes || address(image) >= begin + bytes) return;
    trappedImage = nullptr;
    GuestWriteWatch::GuestWriteWatchReleaseReads_nid_postfix(address(image), FrameCaptureWriter::BlockBytes);
    GuestArena::HostWrite write(image, FrameCaptureWriter::BlockBytes);
    std::fill_n(image, FrameCaptureWriter::BlockBytes, std::byte{0xa5});
}

bool testReadTrappedPages(const std::filesystem::path& directory, bool deferred) {
#if defined(__linux__) || defined(__APPLE__)
    if (!GuestWriteWatch::GuestWriteWatchAvailable_nid_postfix()) return false;
#endif
    constexpr std::size_t Size = FrameCaptureWriter::BlockBytes;
    auto* bytes = allocate(Size);
    std::fill_n(bytes, Size, std::byte{0x5a});
    check(GuestWriteWatch::GuestWriteWatchSetReadTrapResolver_nid_postfix([](std::uintptr_t begin, std::uintptr_t end) { AgcDriver::GuestMemory::FlushGpuWrites(begin, end - begin); }), "the write watch has no read trap resolver");
    struct FlushHookReset {
        std::byte* image = nullptr;
        ~FlushHookReset() {
            AgcDriver::GuestMemory::SetFlushHook(nullptr);
            trappedImage = nullptr;
            trappedStoreDeferred = false;
            GuestWriteWatch::GuestWriteWatchReleaseReads_nid_postfix(address(image), FrameCaptureWriter::BlockBytes);
        }
    } reset{bytes};
    AgcDriver::GuestMemory::SetFlushHook(&storeTrappedImage);
    trappedImage = bytes;
    trappedStoreDeferred = deferred;
    check(GuestWriteWatch::GuestWriteWatchTrapReads_nid_postfix(address(bytes), Size), "the guest pages could not be read-trapped");
    auto* recorder = AgcDriver::FrameRecorder::Active();
    check(recorder != nullptr, "frame recorder is disabled");
    recorder->FrameBoundary();
    recorder->FrameBoundary();
    const FrameCaptureReader reader(directory);
    const bool covered = std::any_of(reader.Chunks().begin(), reader.Chunks().end(), [&](const FrameMemoryChunk& chunk) {
        return chunk.kind == FrameMemoryKind::Range && chunk.address <= address(bytes) && address(bytes) + Size <= chunk.address + chunk.bytes && (chunk.access & FrameRangeAccess::Gpu) != 0;
    });
    check(covered, "read-trapped guest pages were left out of the capture's ranges");
    if (deferred) {
        for (const auto* at : {bytes, bytes + Size - 1}) {
            const auto last = lastRecorded(reader, at);
            if (last) throw std::runtime_error("a read-trapped byte whose store was deferred is " + describeRecorded(last) + ", not left unreadable");
        }
        const auto contents = unreadContents(reader, {});
        if (contents.unread != Size) throw std::runtime_error("a replay counts " + std::to_string(contents.unread) + " bytes that could not be read at the start, not the " + std::to_string(Size) + " whose store was deferred");
        if (reader.Header().find("\"unreadable_bytes\":" + std::to_string(Size)) == std::string::npos) throw std::runtime_error("the capture header does not count the read-trapped pages whose store was deferred as unreadable: " + reader.Header());
        return true;
    }
    for (const auto* at : {bytes, bytes + Size - 1}) {
        const auto last = lastRecorded(reader, at);
        if (!last || last->second != std::byte{0xa5}) throw std::runtime_error("a read-trapped byte is " + describeRecorded(last) + ", not the 165 the store at its trap left");
    }
    return true;
}

bool testReadTrappedAlias(const std::filesystem::path& directory, bool both) {
#if defined(__linux__) || defined(__APPLE__)
    if (!GuestWriteWatch::GuestWriteWatchAvailable_nid_postfix()) return false;
#endif
    const auto [first, second] = [&] {
        DirectViews views;
        views.Map();
        const auto first = std::min(address(views.first), address(views.second));
        const auto second = std::max(address(views.first), address(views.second));
        *reinterpret_cast<std::byte*>(first) = std::byte{0x42};
        check(GuestWriteWatch::GuestWriteWatchSetReadTrapResolver_nid_postfix([](std::uintptr_t begin, std::uintptr_t end) { AgcDriver::GuestMemory::FlushGpuWrites(begin, end - begin); }), "the write watch has no read trap resolver");
        bool peerReadable = !both;
        struct ResetHooks {
            std::uint64_t first;
            std::uint64_t second;
            ~ResetHooks() {
                AgcDriver::FrameRecorder::SetAliasReadableForTest({});
                AgcDriver::GuestMemory::SetFlushHook(nullptr);
                GuestWriteWatch::GuestWriteWatchReleaseReads_nid_postfix(first, DirectViews::Bytes);
                GuestWriteWatch::GuestWriteWatchReleaseReads_nid_postfix(second, DirectViews::Bytes);
            }
        } reset{first, second};
        AgcDriver::GuestMemory::SetFlushHook([](std::uint64_t, std::size_t) {});
        GuestWriteWatch::GuestWriteWatchTrapReads_nid_postfix(first, DirectViews::Bytes);
        if (both) GuestWriteWatch::GuestWriteWatchTrapReads_nid_postfix(second, DirectViews::Bytes);
        AgcDriver::FrameRecorder::SetAliasReadableForTest([&](std::uint64_t address, std::uint64_t) {
            return address >= second && address < second + DirectViews::Bytes && peerReadable;
        });
        auto* const recorder = AgcDriver::FrameRecorder::Active();
        check(recorder != nullptr, "frame recorder is disabled");
        recorder->FrameBoundary();
        if (both) {
            GuestWriteWatch::GuestWriteWatchReleaseReads_nid_postfix(second, DirectViews::Bytes);
            peerReadable = true;
            *reinterpret_cast<std::byte*>(second) = std::byte{0x65};
        }
        recorder->FrameBoundary();
        return std::pair{first, second};
    }();
    const FrameCaptureReader reader(directory);
    for (const auto view : {first, second}) {
        const auto snapshot = [&](std::uint64_t address) -> std::optional<std::byte> {
            for (const auto& chunk : reader.Chunks()) {
                if (chunk.kind == FrameMemoryKind::Snapshot && chunk.address <= address && address - chunk.address < chunk.bytes) {
                    return reader.Read(chunk)[address - chunk.address];
                }
            }
            return std::nullopt;
        };
        check(both ? !snapshot(view) : snapshot(view) == std::byte{0x42}, "the snapshot did not use the accessible view of the shared page");
    }
    const auto unread = unreadContents(reader, {});
    check(unread.unread == (both ? DirectViews::Bytes : 0), "the capture did not mark the shared view's unread state");
    if (both) {
        const auto skipped = restoreMemory(reader);
        for (const auto view : {first, second}) {
            check(*reinterpret_cast<const std::byte*>(view) == std::byte{0x65},
                "initial replay did not restore the first later bytes through both alias views");
        }
        const auto plan = planReset(reader, skipped);
        Staged staged;
        std::vector<std::byte> desired;
        for (const auto view : {first, second}) {
            desiredBytes(reader, plan.start, view, view + 1, desired, staged);
            check(desired == std::vector{std::byte{0x65}}, "the first later delta did not seed both views at reset");
        }
    }
    return true;
}

void testStoreWindow(const std::filesystem::path& directory) {
    constexpr std::size_t Size = 1u << 20;
    constexpr std::size_t Page = 4096;
    auto* bytes = allocate(Size);
    std::fill_n(bytes, Size, std::byte{0});
    auto* page = bytes + 2 * FrameCaptureWriter::BlockBytes;
    auto* label = reinterpret_cast<std::uint32_t*>(page + 0x100);
    auto* title = page + 0x800;
    auto* own = bytes + 4 * FrameCaptureWriter::BlockBytes;
    own[4 * Page + 0x123] = std::byte{0x6d};
    auto* recorder = AgcDriver::FrameRecorder::Active();
    check(recorder != nullptr, "frame recorder is disabled");
    recorder->FrameBoundary();
    AgcDriver::GuestMemory::StoreOwnBytes(address(label), sizeof(*label), [&] {
        *label = 1;
        std::thread([&] { std::fill_n(title, 64, std::byte{0x7e}); }).join();
    });
    const std::array<std::byte, 8> eight{std::byte{1}, std::byte{2}, std::byte{3}, std::byte{4}, std::byte{5}, std::byte{6}, std::byte{7}, std::byte{8}};
    AgcDriver::GuestMemory::StoreOwnBytes(address(own + Page + 0x40), eight);
    AgcDriver::GuestMemory::Write(address(own + 2 * Page + 0x80), eight, 4);
    AgcDriverStoreGuestLabel_nid_postfix(reinterpret_cast<std::uint64_t*>(own + 3 * Page + 0x10), 7);
    const std::vector<std::byte> original(Page, std::byte{0});
    auto current = original;
    current[0x10] = std::byte{0x5c};
    AgcDriver::GuestMemory::WriteChanged(address(own + 4 * Page), current, original);
    recorder->Suspend([] {});
    recorder->FrameBoundary();
    const FrameCaptureReader reader(directory);
    check(reader.Header().find("stopped") == std::string::npos, ("the capture stopped: " + reader.Header()).c_str());
    std::string failures;
    const auto last = lastRecorded(reader, title);
    if (!last || last->first == 0 || last->second != std::byte{0x7e}) failures = "the store another thread made in the page of a driver store during the store is " + describeRecorded(last) + ", not 126";
    const std::array<const char*, 4> stores{"StoreOwnBytes with given bytes", "Write", "AgcDriverStoreGuestLabel", "WriteChanged"};
    for (std::size_t index = 0; index < stores.size(); ++index) {
        const auto groups = deltaGroupsHolding(reader, own + (index + 1) * Page);
        if (groups.empty()) continue;
        failures += std::string(failures.empty() ? "" : "; ") + "the page " + stores[index] + " stored into with no other store in it is in memory delta groups";
        for (const auto held : groups) failures += " " + std::to_string(held);
    }
    auto* after = bytes + 6 * FrameCaptureWriter::BlockBytes;
    std::vector<std::pair<std::uint64_t, std::uint64_t>> written;
    const auto since = AgcDriver::GuestMemory::CollectWrittenBlocks(address(after), Page, std::numeric_limits<std::uint64_t>::max(), written);
    AgcDriver::GuestMemory::StoreOwnBytes(address(after + 0x100), 8, [&] { after[0x100] = std::byte{1}; });
    AgcDriver::GuestMemory::CollectWrittenBlocks(address(after), Page, since, written);
    if (!written.empty()) failures += std::string(failures.empty() ? "" : "; ") + "a driver store made after the capture finished was listed as a CPU write";
    if (!failures.empty()) throw std::runtime_error(failures);
}

void testStoreWindowUnwritten(const std::filesystem::path& directory) {
    constexpr std::size_t Size = 1u << 20;
    auto* bytes = allocate(Size);
    auto* page = bytes + 2 * FrameCaptureWriter::BlockBytes;
    const std::array<std::byte, 16> zero{};
    AgcDriver::GuestMemory::Write(address(page + 0x100), zero);
    auto* recorder = AgcDriver::FrameRecorder::Active();
    check(recorder != nullptr, "frame recorder is disabled");
    recorder->FrameBoundary();
    recorder->Suspend([] {});
    auto* label = reinterpret_cast<std::uint32_t*>(page + 0x100);
    auto* title = page + 0x800;
    AgcDriver::GuestMemory::StoreOwnBytes(address(label), sizeof(*label), [&] {
        *label = 1;
        std::thread([&] { std::fill_n(title, 64, std::byte{0x7e}); }).join();
    });
    recorder->Suspend([] {});
    recorder->Suspend([] {});
    recorder->FrameBoundary();
    const FrameCaptureReader reader(directory);
    check(reader.Header().find("stopped") == std::string::npos, ("the capture stopped: " + reader.Header()).c_str());
    const auto last = lastRecorded(reader, title);
    if (!last || last->first == 0 || last->second != std::byte{0x7e}) throw std::runtime_error("the store another thread made during a driver store into a page the CPU has not written is " + describeRecorded(last) + ", not 126");
}

void testStoreWindowStopped(const std::filesystem::path& directory) {
    constexpr std::size_t Page = 4096;
    auto* bytes = allocate(FrameCaptureWriter::BlockBytes);
    std::fill_n(bytes, FrameCaptureWriter::BlockBytes, std::byte{0});
    auto* recorder = AgcDriver::FrameRecorder::Active();
    check(recorder != nullptr, "frame recorder is disabled");
    recorder->FrameBoundary();
    const FrameCaptureReader reader(directory);
    check(reader.Header().find("stopped: less than 4 GiB free on the capture volume") != std::string::npos, "the capture did not stop when it started");
    std::vector<std::pair<std::uint64_t, std::uint64_t>> written;
    const auto since = AgcDriver::GuestMemory::CollectWrittenBlocks(address(bytes), Page, std::numeric_limits<std::uint64_t>::max(), written);
    AgcDriver::GuestMemory::StoreOwnBytes(address(bytes + 0x100), 8, [&] { bytes[0x100] = std::byte{1}; });
    AgcDriver::GuestMemory::CollectWrittenBlocks(address(bytes), Page, since, written);
    if (!written.empty()) throw std::runtime_error("a driver store made after the capture stopped was listed as a CPU write");
}

}

int main(int argc, char** argv) {
    try {
        check(argc == 3, "expected a test name and capture directory");
        const std::string mode = argv[1];
        const std::filesystem::path directory = argv[2];
        if (mode == "inspect_capture") {
            writeInspectionCapture(directory);
            return 0;
        }
        if (mode == "gpu_write_header") testGpuWriteHeader();
        else if (mode == "overlapping_range_access" || mode == "overlapping_range_access_reverse") testOverlappingRangeAccess(directory, mode.ends_with("_reverse"));
        else if (mode == "order") testMemoryOrder(directory);
        else if (mode == "zero") testReusedMemory(directory);
        else if (mode == "unread_range") testUnreadRange(directory);
        else if (mode == "shader_host_cache_hit" || mode.starts_with("shader_prologue_")) testShaderCode(directory, true, mode);
        else if (mode == "shared_page") testSharedPage(directory);
        else if (mode == "watched_existing") testWatchedExisting(directory);
        else if (mode == "sub_page_resets") testSubPageResets(directory);
        else if (mode == "partial_walk") testPartialWalk(directory);
        else if (mode == "single_page_cut") testSinglePageCut(directory);
        else if (mode == "large_range") testLargeRange(directory);
        else if (mode == "flushed_owner") {
            if (!testFlushedOwner(directory)) return 77;
        }
        else if (mode == "untouched_gpu_owner") {
            if (!testUntouchedGpuOwner(directory)) return 77;
        }
        else if (mode == "host_neighbors") testHostNeighbors(directory);
        else if (mode == "watched_restore") testWatchedRestore(directory);
        else if (mode == "mapper_host_range") testMapperHostRange(directory);
        else if (mode == "host_owner") testHostOwner(directory);
        else if (mode == "unsorted_host_ranges") testUnsortedHostRanges(directory);
        else if (mode == "gpu_only_range" || mode == "gpu_read_only_range" || mode == "legacy_gpu_range") testGpuWriteAccess(directory, mode);
        else if (mode == "recorded_gpu_write_access") testRecordedGpuWriteAccess(directory);
        else if (mode == "recorded_access_upgrade") testRecordedAccessUpgrade(directory);
        else if (mode == "unregistered_range") testUnregisteredRange(directory);
        else if (mode == "registered_range_access") testRegisteredRangeAccess(directory);
        else if (mode == "mapper_window_deltas" || mode == "mapper_window_deltas_watched") {
            if (!testMapperWindowDeltas(directory, mode == "mapper_window_deltas_watched")) return 77;
        }
        else if (mode == "mapper_window_access_upgrade") testMapperWindowAccessUpgrade(directory);
        else if (mode == "mapper_window_trapped_stall") {
            if (!testMapperWindowTrappedStall(directory)) return 77;
        }
        else if (mode == "mapper_window_page_settlement") testMapperWindowPageSettlement(directory);
        else if (mode == "mapper_window_edge_settlement") testMapperWindowEdgeSettlement(directory);
        else if (mode == "unwatched") testUnwatched();
        else if (mode == "once") testPagesCollectedOnce(directory);
        else if (mode == "pending_result") testPendingResultRead(directory);
        else if (mode == "partly_covered") testPartlyCoveredBlock(directory);
        else if (mode == "late_clear") testLateClear(directory);
        else if (mode == "store_between_walks") testStoreBetweenWalks(directory);
        else if (mode == "store_after_unwatch") testStoreAfterUnwatch(directory);
        else if (mode == "compared_unwatch_race") testComparedUnwatchRace();
        else if (mode == "compared_shared_page") testComparedSharedPage();
        else if (mode == "gpu_store_restored") testGpuStoreRestoredUnwatched(directory);
        else if (mode == "unaligned_unwatched") testUnalignedUnwatchedRange(directory);
        else if (mode == "store_window") testStoreWindow(directory);
        else if (mode == "store_window_unwritten") testStoreWindowUnwritten(directory);
        else if (mode == "store_window_stopped") testStoreWindowStopped(directory);
#ifdef _WIN32
        else if (mode == "fresh_note") testFreshNote(directory);
        else if (mode == "host_order") testHostOrder(directory);
#endif
        else if (mode == "gpu_write_before_delta") testGpuWriteBeforeDelta(directory, false, false);
        else if (mode == "direct_memory_alias_gpu_write" || mode == "direct_memory_alias_gpu_write_no_pace") testGpuWriteBeforeDelta(directory, true, !mode.ends_with("_no_pace"));
        else if (mode == "direct_memory_alias_snapshots") testDirectMemoryAliasSnapshots(directory);
        else if (mode == "direct_memory_alias_inspection") testDirectMemoryAliasInspection(directory);
        else if (mode == "direct_memory_alias_delta_order") testDirectMemoryAliasDeltaOrder(directory);
        else if (mode == "unwritten_delta") testUnwrittenDeltaBesideBusyQueue(directory);
        else if (mode == "calls_older") testOlderVersionsRefused(directory);
        else if (mode == "trace_window") testTraceWindow(directory);
        else if (mode == "tokens") testEopTokens();
        else if (mode == "merge_blocks") testMergedBlocks();
        else if (mode == "unaligned_gpu_fill") testUnalignedGpuFill();
        else if (mode == "captured_spans") testCapturedSpans();
        else if (mode == "remapped_range") testRemappedRange(directory);
        else if (mode == "pass_draw_profile") testPassDrawProfile();
        else if (mode == "pass_work") {
            if (!testPassWork()) return 77;
        }
        else if (mode == "reservations" || mode == "reservation_failure") testRepeatedReservations(directory, mode == "reservation_failure");
        else if (mode == "blocking") testBlockingSubmission(directory);
        else if (mode == "awaited_label_split_dword") testAwaitedLabelAcrossChunks(directory, sizeof(std::uint32_t));
        else if (mode == "awaited_label_split_halfword") testAwaitedLabelAcrossChunks(directory, sizeof(std::uint16_t));
        else if (mode == "rewind_control_split") testRewindControlAcrossChunks(directory);
        else if (mode == "held_label_overlapped") testHeldLabelOverlappedByLaterChunk(directory);
        else if (mode == "held_waits_overlapping") testHeldWaitsOverlapping(directory);
        else if (mode == "held_label_later_bytes") testStagedWordKeepsLaterBytes(directory);
        else if (mode == "late_release_partial" || mode == "late_release_split") testLateReleaseFromChunks(directory, mode == "late_release_split");
        else if (mode == "held_label_pending_write") testHeldLabelSeededAfterPendingWrite(directory);
        else if (mode == "read_trapped" || mode == "read_trapped_deferred") {
            if (!testReadTrappedPages(directory, mode == "read_trapped_deferred")) return 77;
        }
        else if (mode == "read_trapped_alias" || mode == "read_trapped_alias_both") {
            if (!testReadTrappedAlias(directory, mode == "read_trapped_alias_both")) return 77;
        }
        else if (mode == "environment") testColdPipelines();
        else if (mode == "shader" || mode == "shader_host") testShaderCode(directory, mode == "shader_host");
        else if (mode == "shader_host_clipped") testClippedHostShader(directory);
        else if (mode == "shader_host_rewritten" || mode == "shader_host_restored" || mode == "shader_unaligned_restored") testDeltaPaths(directory, mode);
        else if (mode == "shader_host_gpu_store") testHostShaderPageGpuStore(directory);
        else if (mode == "shader_hole") testShaderBlockHole(directory);
        else if (mode == "delta_hole") testDeltaOutsideRanges(directory);
        else throw std::runtime_error("unknown test");
        if (mode != "reservation_failure") AgcDriverShutdown_nid_postfix();
        std::puts("frame replay state test passed");
        return 0;
    } catch (const std::exception& error) {
        std::fprintf(stderr, "%s\n", error.what());
        try { AgcDriverShutdown_nid_postfix(); } catch (...) {}
        return 1;
    }
}
