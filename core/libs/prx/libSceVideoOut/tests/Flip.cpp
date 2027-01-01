#include "prx/libkernel/include/Api.hpp"
#include "prx/libSceVideoOut/include/VideoOutDriver.hpp"
#include "prx/libSceVideoOut/include/Buffer.hpp"
#include "prx/libSceVideoOut/include/Output.hpp"
#include "prx/libSceVideoOut/include/VideoOut.hpp"
#include "prx/libSceVideoOut/include/Event.hpp"
#include "prx/libSceVideoOut/include/InventoryExports.hpp"
#include "prx/libkernel/Equeue/Equeue.hpp"
#include "prx/libSceAgcDriver/Execution/include/Driver.hpp"
#include "prx/libSceAgcDriver/Execution/include/GuestMemory.hpp"
#include "prx/libSceAgcDriver/Execution/include/VulkanDevice.hpp"
#include "prx/libSceAgcDriver/Execution/include/PadStatusOverlay.hpp"
#include "prx/libSceAgcDriver/Execution/include/PerformanceOverlay.hpp"
#include "prx/libSceAgcDriver/Execution/include/Presentation.hpp"
#include "prx/libSceIme/include/ImeKeyboardView.hpp"
#include "prx/libSceAgcDriver/Submit/include/Dcb.hpp"
#include "prx/libc/include/Shutdown.hpp"
#include "prx/libSceAudioOut/include/HostPause.hpp"
#include "tests/VideoOutTestEnvironment.hpp"
#include <algorithm>
#include <array>
#include <atomic>
#include <chrono>
#include <condition_variable>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <exception>
#include <fstream>
#include <future>
#include <initializer_list>
#include <iterator>
#include <string>
#include <limits>
#include <mutex>
#include <thread>
#include <utility>
#include <vector>
#ifdef _WIN32
#include <SDL.h>
#endif
#ifdef __APPLE__
#include <crt_externs.h>
#endif

#undef main

namespace {

void check(bool condition, const char* reason) {
    if (!condition) throw std::runtime_error(reason);
}

template<typename TAction>
std::string expectFailure(TAction action) {
    try { action(); }
    catch (const std::runtime_error& error) { return error.what(); }
    throw std::runtime_error("expected an exception");
}

class Gate final : public AgcDriver::IVideoOutput, public AgcDriver::IFlipRequest, public std::enable_shared_from_this<Gate> {
public:
    std::mutex mutex;
    std::condition_variable changed;
    bool entered = false;
    bool released = false;
    std::shared_ptr<AgcDriver::IFlipRequest> Reserve(const AgcDriver::FlipInfo&) override { return shared_from_this(); }
    void GpuReady(const std::shared_ptr<AgcDriver::FrameTiming>&) override {
        std::unique_lock lock(mutex);
        entered = true;
        changed.notify_all();
        if (!changed.wait_for(lock, std::chrono::seconds(10), [&] { return released; })) throw std::runtime_error("test gate timed out");
    }
    void Fail(std::exception_ptr error) noexcept override { if (!error) std::terminate(); }
    bool WaitForEntry() {
        std::unique_lock lock(mutex);
        return changed.wait_for(lock, std::chrono::seconds(3), [&] { return entered; });
    }
    void Release() {
        std::lock_guard lock(mutex);
        released = true;
        changed.notify_all();
    }
};

std::span<std::byte> alignedBuffer(std::vector<std::byte>& allocation) {
    const auto address = reinterpret_cast<uintptr_t>(allocation.data());
    const auto offset = (65536u - (address & 65535u)) & 65535u;
    return {allocation.data() + offset, allocation.size() - 65535u};
}

void testLifetime(bool reopen) {
    const int handle = sceVideoOutOpen(255, 0, 0, nullptr);
    auto cfg = VideoOutDriver::Get().GetConfig(handle);
    auto gate = std::make_shared<Gate>();
    AgcDriverRegisterVideoOutput_nid_postfix(7, gate);
    std::array<uint32_t, 6> words{0xc004105c, 7, 0xfffffffeu, 1, 0, 0};
    Packet packet{words.data(), 6, 0, {}};
    sceAgcDriverSubmitDcb(&packet);
    std::vector<std::byte> allocation(65536 + 65535);
    const auto storage = alignedBuffer(allocation);
    VideoOutBuffers buffer{storage.data(), nullptr, {nullptr, nullptr}};
    VideoOutBufferAttribute2 attribute{};
    attribute.width = 64;
    attribute.height = 64;
    attribute.pixel_format = 0x8000000000000000ull;
    sceVideoOutRegisterBuffers2(handle, 0, 0, &buffer, 1, &attribute, 0, nullptr);
    sceVideoOutSubmitFlip(handle, 0, 1, -9);
    {
        std::lock_guard lock(cfg->mutex);
        check(cfg->flipStatus.flipPendingNum == 1 && cfg->flipStatus.count == 0, "reservation status is wrong");
    }
    auto smaller = attribute;
    smaller.width = 32;
    smaller.height = 32;
    check(sceVideoOutSubmitChangeBufferAttribute2(handle, 0, &smaller, nullptr) == 0, "attributes of a buffer with a pending flip could not be changed");
    {
        std::lock_guard lock(cfg->mutex);
        check(cfg->groups[0].attribute.width == 32 && cfg->groups[0].attribute.height == 32 && cfg->flipStatus.flipPendingNum == 1, "the attribute change did not reach later flips or dropped the pending one");
    }
    attribute.dcc_control = 1;
    check(expectFailure([&] { sceVideoOutSubmitChangeBufferAttribute2(handle, 0, &attribute, nullptr); }).find("DCC") != std::string::npos, "an invalid attribute change was accepted");
    check(expectFailure([&] { sceVideoOutUnregisterBuffers(handle, 0); }).find("pending flip") != std::string::npos, "pending buffer was unregistered");
    check(sceVideoOutWaitVblank(handle) == 0 && sceVideoOutWaitVblank(handle) == 0, "vblank stalled behind the GPU queue");
    std::shared_ptr<VideoOutConfig> replacement;
    if (reopen) {
        const auto label = reinterpret_cast<std::uintptr_t>(&cfg->bufferLabels[1]);
        std::array<uint32_t, 5> store{0xc0033700u, 0x00100200u, static_cast<uint32_t>(label), static_cast<uint32_t>(static_cast<std::uint64_t>(label) >> 32u), 1u};
        Packet storePacket{store.data(), static_cast<uint32_t>(store.size()), 0, {}};
        sceAgcDriverSubmitDcb(&storePacket);
    }
    sceVideoOutClose(handle);
    if (reopen) {
        std::atomic<bool> returned{false};
        int reopened = -1;
        std::exception_ptr openFailure;
        std::thread opener([&] {
            try {
                reopened = sceVideoOutOpen(255, 0, 0, nullptr);
            } catch (...) {
                openFailure = std::current_exception();
            }
            returned.store(true, std::memory_order_release);
        });
        std::this_thread::sleep_for(std::chrono::milliseconds(500));
        const bool early = returned.load(std::memory_order_acquire);
        gate->Release();
        opener.join();
        if (openFailure) std::rethrow_exception(openFailure);
        check(!early, "reopen replaced the port's configuration while a flip and a label store of the previous one were in flight");
        check(reopened == handle, "reopen changed handle");
        check(std::atomic_ref(cfg->bufferLabels[1]).load(std::memory_order_acquire) == 1, "reopen returned before the label store into the previous configuration landed");
        replacement = VideoOutDriver::Get().GetConfig(handle);
        check(replacement != cfg && replacement->generation > cfg->generation, "reopen reused old port state");
    }
    gate->Release();
    {
        std::unique_lock lock(cfg->mutex);
        check(cfg->vblankCond.wait_for(lock, std::chrono::seconds(10), [&] { return cfg->flipStatus.flipPendingNum == 0; }), "closed port kept its pending flip");
        check(cfg->failure == nullptr, "closing a port failed the driver");
        check(cfg->flipStatus.count == 0, "cancelled flip has successful status");
    }
    if (replacement) {
        std::lock_guard lock(replacement->mutex);
        check(replacement->flipStatus.flipPendingNum == 0 && replacement->flipStatus.count == 0, "old request changed new port counters");
    } else {
        check(sceVideoOutWaitVblank(handle) == VIDEO_OUT_ERROR_INVALID_HANDLE, "closed port accepted a vblank wait");
    }
    if (reopen) sceVideoOutClose(handle);
    LibcRunShutdown_nid_postfix();
}

void testReopenUnrelated() {
    const int handle = sceVideoOutOpen(255, 0, 0, nullptr);
    auto oldConfig = VideoOutDriver::Get().GetConfig(handle);
    std::uintptr_t oldLabels = 0;
    check(sceVideoOutGetBufferLabelAddress(handle, &oldLabels) == VIDEO_OUT_BUFFER_NUM_MAX && oldLabels != 0, "could not expose the old buffer labels");
    sceVideoOutClose(handle);

    auto gate = std::make_shared<Gate>();
    AgcDriverRegisterVideoOutput_nid_postfix(7, gate);
    std::array<std::uint32_t, 6> words{0xc004105c, 7, 0xfffffffeu, 1, 0, 0};
    Packet packet{words.data(), static_cast<std::uint32_t>(words.size()), 0, {}};
    check(sceAgcDriverSubmitDcb(&packet) == 0, "unrelated gated submission was not queued");
    if (!gate->WaitForEntry()) {
        gate->Release();
        throw std::runtime_error("unrelated submission did not reach its gate");
    }

    std::packaged_task<int()> open([] { return sceVideoOutOpen(255, 0, 0, nullptr); });
    auto result = open.get_future();
    std::thread opener(std::move(open));
    const bool returnedBeforeRelease = result.wait_for(std::chrono::seconds(2)) == std::future_status::ready;
    gate->Release();
    opener.join();
    const int reopened = result.get();
    check(reopened == handle, "reopen changed handle");
    auto newConfig = VideoOutDriver::Get().GetConfig(reopened);
    check(newConfig != oldConfig && newConfig->generation > oldConfig->generation, "reopen reused old port state");
    sceVideoOutClose(reopened);
    check(returnedBeforeRelease, "reopen waited for an unrelated GPU submission");
    LibcRunShutdown_nid_postfix();
}

void testReopenMemoryWait(bool overlaps, bool chained = false) {
    const int handle = sceVideoOutOpen(255, 0, 0, nullptr);
    const auto oldConfig = VideoOutDriver::Get().GetConfig(handle);
    std::uintptr_t oldLabels = 0;
    check(sceVideoOutGetBufferLabelAddress(handle, &oldLabels) == VIDEO_OUT_BUFFER_NUM_MAX && oldLabels != 0, "could not expose the old buffer labels");
    sceVideoOutClose(handle);

    alignas(std::atomic_ref<std::uint32_t>::required_alignment) std::uint32_t unrelated = 0;
    const auto address = overlaps ? static_cast<std::uint64_t>(oldLabels) : reinterpret_cast<std::uint64_t>(&unrelated);
    const auto low = static_cast<std::uint32_t>(address);
    const auto high = static_cast<std::uint32_t>(address >> 32u);
    std::array<std::uint32_t, 9> wait64{0xc0079300u, 0x13u, low, high, 1u, 0u, 0xffffffffu, 0xffffffffu, 0x19u};
    std::array<std::uint32_t, 7> wait32{0xc0053c00u, 0x13u, low, high, 1u, 0xffffffffu, 0x19u};
    const auto target = reinterpret_cast<std::uint64_t>(wait32.data());
    std::array<std::uint32_t, 4> chain{0xc0023f00u, static_cast<std::uint32_t>(target), static_cast<std::uint32_t>(target >> 32u), 7u | 1u << 20u};
    Packet packet{chained ? chain.data() : overlaps ? wait64.data() : wait32.data(), chained ? 4u : overlaps ? 9u : 7u, 0, {}};
    check(sceAgcDriverSubmitDcb(&packet) == 0, "memory wait was not submitted");

    const auto release = [&] {
        if (overlaps) std::atomic_ref(oldConfig->bufferLabels.front()).store(1, std::memory_order_release);
        else std::atomic_ref(unrelated).store(1, std::memory_order_release);
    };
    const auto deadline = std::chrono::steady_clock::now() + std::chrono::seconds(2);
    bool waiting = false;
    do {
        AgcDriver::AwaitedWait wait{};
        waiting = AgcDriverAwaitedWaits_nid_postfix(&wait, 1) == 1 && wait.address == address;
        if (!waiting) std::this_thread::sleep_for(std::chrono::milliseconds(1));
    } while (!waiting && std::chrono::steady_clock::now() < deadline);
    if (!waiting) {
        release();
        AgcDriverWaitIdle_nid_postfix();
        throw std::runtime_error("graphics worker did not reach the submitted memory wait");
    }

    std::packaged_task<int()> open([] { return sceVideoOutOpen(255, 0, 0, nullptr); });
    auto result = open.get_future();
    std::thread opener(std::move(open));
    const auto timeout = overlaps ? std::chrono::milliseconds(500) : std::chrono::milliseconds(2000);
    const bool returnedBeforeRelease = result.wait_for(timeout) == std::future_status::ready;
    release();
    opener.join();
    AgcDriverWaitIdle_nid_postfix();

    const int reopened = result.get();
    check(reopened == handle, "reopen changed handle");
    const auto newConfig = VideoOutDriver::Get().GetConfig(reopened);
    check(newConfig != oldConfig && newConfig->generation > oldConfig->generation, "reopen reused old port state");
    sceVideoOutClose(reopened);
    if (overlaps) check(!returnedBeforeRelease, "reopen skipped a memory wait reading an old buffer label");
    else check(returnedBeforeRelease, "reopen waited for an unrelated memory wait");
    LibcRunShutdown_nid_postfix();
}

void checkFlipTimes(int handle, std::uint64_t beforeSubmit, std::uint64_t afterSubmit) {
    std::uint64_t submitted = 0;
    std::uint64_t flipped = 0;
    alignas(VideoOutFlipStatus) std::array<std::uint8_t, sizeof(VideoOutFlipStatus)> raw{};
    check(sceVideoOutGetFlipStatus(handle, reinterpret_cast<VideoOutFlipStatus*>(raw.data())) == 0, "reading the flip status failed");
    const auto afterFlip = sceKernelReadTsc();
    std::memcpy(&flipped, raw.data() + 16, sizeof(flipped));
    std::memcpy(&submitted, raw.data() + 32, sizeof(submitted));
    check(beforeSubmit <= submitted && submitted <= afterSubmit, "the flip status does not hold the time counter of the submission");
    check(submitted < flipped && flipped <= afterFlip, "the flip status does not hold the time counter of the flip");
}

void checkPs4FlipStatus(int handle) {
    alignas(VideoOutFlipStatus) std::array<std::uint8_t, sizeof(VideoOutFlipStatus)> raw{};
    raw.fill(0xaa);
    check(sceVideoOutGetFlipStatus(handle, reinterpret_cast<VideoOutFlipStatus*>(raw.data())) == 0, "the PS4 flip status failed");
    check(std::all_of(raw.begin() + sizeof(VideoOutFlipStatusPs4), raw.end(), [](std::uint8_t value) { return value == 0xaa; }), "the PS4 flip status overflowed its 64 bytes");
    VideoOutFlipStatusPs4 flip;
    std::memcpy(&flip, raw.data(), sizeof(flip));
    check(flip.count == 0 && flip.flipArg == -1 && flip.currentBuffer == -1 && flip.flipPendingNum == 0, "the PS4 flip status fields are wrong");
}

void checkPs4VblankStatus(int handle) {
    alignas(VideoOutVblankStatus) std::array<std::uint8_t, sizeof(VideoOutVblankStatus)> raw{};
    raw.fill(0xaa);
    check(sceVideoOutGetVblankStatus(handle, reinterpret_cast<VideoOutVblankStatus*>(raw.data())) == 0, "the PS4 vblank status failed");
    check(std::all_of(raw.begin() + sizeof(VideoOutVblankStatusPs4), raw.end(), [](std::uint8_t value) { return value == 0xaa; }), "the PS4 vblank status overflowed its 32 bytes");
}

void testPs4InitialStatus() {
    const int handle = sceVideoOutOpen(255, 0, 0, nullptr);
    checkPs4FlipStatus(handle);
    checkPs4VblankStatus(handle);
    for (const int rate : {0, 1, 2}) {
        check(sceVideoOutSetFlipRate(handle, rate) == 0, "a PS4 flip rate within 0..2 was refused");
    }
    check(sceVideoOutSetFlipRate(handle, 3) == VIDEO_OUT_ERROR_INVALID_VALUE, "a PS4 flip rate outside 0..2 was accepted");
    check(sceVideoOutClose(handle) == 0, "closing the PS4 video out handle failed");
    LibcRunShutdown_nid_postfix();
}

void testPs4Buffers() {
    const int handle = sceVideoOutOpen(255, 0, 0, nullptr);
    std::vector<std::byte> allocation(2 * 65536 + 65535);
    const auto storage = alignedBuffer(allocation);
    VideoOutBufferAttribute attribute{};
    sceVideoOutSetBufferAttribute(&attribute, 0x80000000u, 1, 0, 64, 64, 64);
    check(attribute.pixel_format == 0x80000000u && attribute.tiling_mode == 1 && attribute.aspect_ratio == 0 && attribute.width == 64 && attribute.height == 64 && attribute.pitch_in_pixel == 64 && attribute.option == 0 && attribute.reserved0 == 0 && attribute.reserved1 == 0, "PS4 buffer attribute fields are wrong");
    void* const pair[2] = {storage.data(), storage.data() + 20480};
    VideoOutBuffers second{pair[1], nullptr, {nullptr, nullptr}};
    VideoOutBufferAttribute2 ps5{};
    ps5.width = 64;
    ps5.height = 64;
    ps5.tiling_mode = 1;
    ps5.pitch_in_pixel = 64;
    ps5.pixel_format = 0x8000000000000000ull;
    check(expectFailure([&] { sceVideoOutRegisterBuffers2(handle, 3, 5, &second, 1, &ps5, 0, nullptr); }).find("64 KiB alignment") != std::string::npos, "a PS5 buffer was accepted at 4 KiB alignment");
    check(sceVideoOutSetFlipRate(handle, 3) == 0, "flip rate 3 was refused before PS4 buffers were registered");
    check(sceVideoOutRegisterBuffers(handle, 0, pair, 2, &attribute) == 0, "the first PS4 set index is not 0");
    check(sceVideoOutSetFlipRate(handle, 3) == 0, "registering PS4 buffers changed the range of the flip rate");
    check(sceVideoOutSetFlipRate(handle, 0) == 0, "flip rate 0 was refused after PS4 buffers were registered");
    void* const third[1] = {storage.data() + 49152};
    auto neighbour = attribute;
    neighbour.width = 48;
    neighbour.height = 32;
    neighbour.pitch_in_pixel = 80;
    check(sceVideoOutRegisterBuffers(handle, 2, third, 1, &neighbour) == 1, "the second PS4 set index is not 1");
    {
        const auto cfg = VideoOutDriver::Get().GetConfig(handle);
        std::lock_guard lock(cfg->mutex);
        check(cfg->groups[0].attribute.pixel_format == 0x8000000000000000ull && cfg->buffers[1].dataAddress == reinterpret_cast<uint64_t>(pair[1]) && cfg->buffers[2].groupIndex == 1, "PS4 buffers were registered wrongly");
    }
    VideoOutBufferAttribute2 tiledChange{};
    tiledChange.width = 64;
    tiledChange.height = 64;
    tiledChange.pixel_format = 0x8000000000000000ull;
    check(sceVideoOutSubmitChangeBufferAttribute2(handle, 0, &tiledChange, nullptr) == 0, "a PS4 buffer set was not changed to tiled");
    {
        const auto cfg = VideoOutDriver::Get().GetConfig(handle);
        std::lock_guard lock(cfg->mutex);
        const auto display = DescribeVideoOutBuffer(cfg->buffers[1], cfg->groups[0]);
        check(display.tilingMode == AgcDriver::DisplayTilingGcn && display.pitchInPixel == 128 && display.alignment == 4096, "the PS4 buffer set changed to tiled is not a GCN display buffer padded to 128 pixels");
    }
    auto linearChange = tiledChange;
    linearChange.tiling_mode = 1;
    linearChange.pitch_in_pixel = 64;
    check(sceVideoOutSubmitChangeBufferAttribute2(handle, 0, &linearChange, nullptr) == 0, "a PS4 buffer set was not changed back to linear");
    void* const odd[1] = {storage.data() + 65536 + 256};
    check(expectFailure([&] { sceVideoOutRegisterBuffers(handle, 3, odd, 1, &attribute); }).find("4 KiB alignment") != std::string::npos, "a PS4 buffer was accepted below 4 KiB alignment");
    void* const fourth[1] = {storage.data() + 65536};
    auto tenBit = attribute;
    tenBit.pixel_format = 0x88060000u;
    check(expectFailure([&] { sceVideoOutRegisterBuffers(handle, 3, fourth, 1, &tenBit); }).find("unsupported PS4 pixel format 0x88060000") != std::string::npos, "an unknown PS4 pixel format was accepted");
    auto withOption = attribute;
    withOption.option = 1;
    check(expectFailure([&] { sceVideoOutRegisterBuffers(handle, 3, fourth, 1, &withOption); }).find("VIDEO_OUT_ERROR_INVALID_OPTION") != std::string::npos, "a PS4 buffer option was accepted");
    auto unknownTiling = attribute;
    unknownTiling.tiling_mode = 2;
    check(expectFailure([&] { sceVideoOutRegisterBuffers(handle, 3, fourth, 1, &unknownTiling); }).find("VIDEO_OUT_ERROR_INVALID_TILING_MODE") != std::string::npos, "a PS4 buffer with tiling mode 2 was accepted");
    auto tiled = attribute;
    tiled.tiling_mode = 0;
    tiled.pitch_in_pixel = 0;
    check(sceVideoOutRegisterBuffers(handle, 3, fourth, 1, &tiled) == 2, "the PS4 tiled buffer set index is not 2");
    {
        const auto cfg = VideoOutDriver::Get().GetConfig(handle);
        std::lock_guard lock(cfg->mutex);
        const auto display = DescribeVideoOutBuffer(cfg->buffers[3], cfg->groups[2]);
        check(cfg->groups[2].attribute.tiling_mode == 0 && display.tilingMode == AgcDriver::DisplayTilingGcn && display.pitchInPixel == 128, "the PS4 tiled buffer is not a GCN display buffer padded to 128 pixels");
    }
    checkPs4FlipStatus(handle);
    checkPs4VblankStatus(handle);
    {
        const auto cfg = VideoOutDriver::Get().GetConfig(handle);
        const auto beforeSubmit = sceKernelReadTsc();
        check(sceVideoOutSubmitFlip(handle, 1, 1, 7) == 0, "the PS4 flip was not accepted");
        const auto afterSubmit = sceKernelReadTsc();
        std::unique_lock lock(cfg->mutex);
        check(cfg->vblankCond.wait_for(lock, std::chrono::seconds(15), [&] { return (cfg->failure && cfg->flipStatus.flipPendingNum == 0) || cfg->flipStatus.count == 1; }), "the PS4 flip did not complete");
        if (cfg->failure) std::rethrow_exception(cfg->failure);
        check(cfg->flipStatus.flipArg == 7 && cfg->flipStatus.currentBuffer == 1, "the PS4 flip status is wrong");
        lock.unlock();
        checkFlipTimes(handle, beforeSubmit, afterSubmit);
        check(sceVideoOutWaitVblank(handle) == 0, "waiting for the PS4 vblank failed");
        VideoOutVblankStatusPs4 vblank;
        check(sceVideoOutGetVblankStatus(handle, reinterpret_cast<VideoOutVblankStatus*>(&vblank)) == 0 && vblank.count > 0 && vblank.tsc > 0 && vblank.tsc <= sceKernelReadTsc(), "the PS4 vblank status does not hold the time counter of the vblank");
    }
    const auto cfg = VideoOutDriver::Get().GetConfig(handle);
    auto changed = attribute;
    changed.pixel_format = 0x80002200u;
    changed.width = 40;
    changed.height = 24;
    changed.pitch_in_pixel = 72;
    check(sceVideoOutSubmitChangeBufferAttribute(handle, 0, &changed) == 0, "the legacy attribute change failed");
    const auto unchanged = [&] {
        std::lock_guard lock(cfg->mutex);
        const auto& group = cfg->groups[0];
        const auto& value = group.attribute;
        check(group.ps4 && group.occupied && group.category == VIDEO_OUT_BUFFER_ATTRIBUTE_CATEGORY_UNCOMPRESSED && group.ps4Pitch == 0, "the changed group lost its legacy flags");
        check(value.pixel_format == 0x8000000022000000ull && value.width == 40 && value.height == 24 && value.pitch_in_pixel == 72 && value.tiling_mode == 1 && value.aspect_ratio == 0 && value.option == 0 && value.reserved0 == 0 && value.pad0 == 0 && value.reserved1[0] == 0 && value.reserved1[1] == 0 && value.reserved1[2] == 0 && value.dcc_control == 0 && value.dcc_cb_register_clear_color == 0, "the legacy change converted fields wrongly");
        const auto& other = cfg->groups[1];
        check(other.ps4 && other.occupied && other.category == VIDEO_OUT_BUFFER_ATTRIBUTE_CATEGORY_UNCOMPRESSED && other.attribute.pixel_format == 0x8000000000000000ull && other.attribute.width == 48 && other.attribute.height == 32 && other.attribute.pitch_in_pixel == 80 && other.attribute.tiling_mode == 1 && other.attribute.aspect_ratio == 0 && other.attribute.option == 0, "the legacy change modified its neighbouring group");
        check(cfg->buffers[0].groupIndex == 0 && cfg->buffers[0].dataAddress == reinterpret_cast<uint64_t>(pair[0]) && cfg->buffers[0].metadataAddress == 0 && cfg->buffers[1].groupIndex == 0 && cfg->buffers[1].dataAddress == reinterpret_cast<uint64_t>(pair[1]) && cfg->buffers[1].metadataAddress == 0 && cfg->buffers[2].groupIndex == 1 && cfg->buffers[2].dataAddress == reinterpret_cast<uint64_t>(third[0]) && cfg->buffers[2].metadataAddress == 0, "the legacy change modified buffer addresses or group indices");
    };
    unchanged();
    const auto rejected = [&](auto action, const char* message) {
        check(expectFailure(action).find(message) != std::string::npos, "the legacy change threw the wrong error");
        unchanged();
    };
    for (int index : {-1, VIDEO_OUT_BUFFER_ATTRIBUTE_NUM_MAX, std::numeric_limits<int>::max()}) {
        rejected([&] { sceVideoOutSubmitChangeBufferAttribute(handle, index, &changed); }, "VIDEO_OUT_ERROR_INVALID_INDEX");
    }
    rejected([&] { sceVideoOutSubmitChangeBufferAttribute(handle, 3, &changed); }, "VIDEO_OUT_ERROR_INVALID_INDEX");
    for (int index : {0, 1, 3, -1, VIDEO_OUT_BUFFER_ATTRIBUTE_NUM_MAX}) {
        check(sceVideoOutSubmitChangeBufferAttribute(handle, index, nullptr) == VIDEO_OUT_ERROR_INVALID_ADDRESS, "the legacy change checked its index before a null attribute");
        unchanged();
    }
    for (int invalid : {-1, 0, VIDEO_OUT_NUM_MAX}) {
        check(sceVideoOutSubmitChangeBufferAttribute(invalid, -1, &changed) == VIDEO_OUT_ERROR_INVALID_HANDLE, "the legacy change checked arguments before its handle");
        unchanged();
        check(sceVideoOutSubmitChangeBufferAttribute(invalid, 0, nullptr) == VIDEO_OUT_ERROR_INVALID_ADDRESS, "the legacy change checked its handle before a null attribute");
        unchanged();
    }
    for (int field = 0; field < 3; ++field) {
        auto invalid = changed;
        if (field == 0) invalid.reserved0 = 1;
        if (field == 1) invalid.reserved1 = 1;
        if (field == 2) invalid.option = 1;
        rejected([&] { sceVideoOutSubmitChangeBufferAttribute(handle, 0, &invalid); }, "VIDEO_OUT_ERROR_INVALID_OPTION");
    }
    auto strictColorimetry = changed;
    strictColorimetry.option = 8;
    check(sceVideoOutSubmitChangeBufferAttribute(handle, 0, &strictColorimetry) == 0, "the legacy change with option 8 (strict colorimetry) failed");
    {
        std::lock_guard lock(cfg->mutex);
        check(cfg->groups[0].attribute.option == 8, "the legacy change did not store option 8");
    }
    check(sceVideoOutSubmitChangeBufferAttribute(handle, 0, &changed) == 0, "the legacy change back to option 0 failed");
    unchanged();
    for (int field = 0; field < 3; ++field) {
        auto invalid = changed;
        const int error = field == 0 ? VIDEO_OUT_ERROR_INVALID_ASPECT_RATIO : field == 1 ? VIDEO_OUT_ERROR_INVALID_PITCH : VIDEO_OUT_ERROR_INVALID_TILING_MODE;
        if (field == 0) invalid.aspect_ratio = 1;
        if (field == 1) invalid.pitch_in_pixel = invalid.width - 1;
        if (field == 2) invalid.tiling_mode = 2;
        check(sceVideoOutSubmitChangeBufferAttribute(handle, 0, &invalid) == error, "the legacy change returned the wrong validation error");
        unchanged();
    }
    auto legacyTiled = changed;
    legacyTiled.tiling_mode = 0;
    legacyTiled.pitch_in_pixel = 0;
    check(sceVideoOutSubmitChangeBufferAttribute(handle, 0, &legacyTiled) == VIDEO_OUT_ERROR_INVALID_PITCH, "the legacy change accepted a tiled pitch below its width");
    unchanged();
    for (uint32_t pitch : {128u, 256u}) {
        legacyTiled.pitch_in_pixel = pitch;
        check(sceVideoOutSubmitChangeBufferAttribute(handle, 0, &legacyTiled) == 0, "the legacy change to a tiled buffer failed");
        std::lock_guard lock(cfg->mutex);
        const auto& group = cfg->groups[0];
        const auto display = DescribeVideoOutBuffer(cfg->buffers[1], group);
        check(group.ps4 && group.attribute.tiling_mode == 0 && group.attribute.pitch_in_pixel == 0 && group.attribute.width == 40 && group.attribute.height == 24 && group.attribute.pixel_format == 0x8000000022000000ull && group.ps4Pitch == pitch && display.tilingMode == AgcDriver::DisplayTilingGcn && display.pitchInPixel == pitch && display.alignment == 4096 && display.address == reinterpret_cast<uint64_t>(pair[1]), "the legacy change to a tiled buffer is not a GCN display buffer with its pitch");
        const auto& other = cfg->groups[1];
        check(other.attribute.tiling_mode == 1 && other.attribute.pitch_in_pixel == 80 && other.ps4Pitch == 0, "the legacy change to a tiled buffer modified its neighbouring group");
    }
    check(sceVideoOutSubmitChangeBufferAttribute(handle, 0, &changed) == 0, "the legacy change back to a linear buffer failed");
    unchanged();
    auto invalid = changed;
    invalid.width = 0;
    rejected([&] { sceVideoOutSubmitChangeBufferAttribute(handle, 0, &invalid); }, "dimensions");
    auto gate = std::make_shared<Gate>();
    AgcDriverRegisterVideoOutput_nid_postfix(7, gate);
    std::array<uint32_t, 6> held{0xc004105c, 7, 0xfffffffeu, 1, 0, 0};
    Packet heldPacket{held.data(), 6, 0, {}};
    check(sceAgcDriverSubmitDcb(&heldPacket) == 0, "the legacy change gate was not accepted");
    check(sceVideoOutSubmitFlip(handle, 0, 1, 8) == 0, "the changed legacy buffer flip was not accepted");
    check(sceVideoOutSubmitChangeBufferAttribute(handle, 0, &changed) == 0, "a pending legacy flip prevented the attribute change");
    {
        std::lock_guard lock(cfg->mutex);
        check(cfg->flipStatus.flipPendingNum == 1 && cfg->flipStatus.count == 1, "the legacy change consumed a pending flip");
    }
    unchanged();
    gate->Release();
    {
        std::unique_lock lock(cfg->mutex);
        check(cfg->vblankCond.wait_for(lock, std::chrono::seconds(15), [&] { return cfg->failure || cfg->flipStatus.count == 2; }), "the changed legacy flip did not complete");
        if (cfg->failure) std::rethrow_exception(cfg->failure);
        check(cfg->flipStatus.currentBuffer == 0 && cfg->flipStatus.flipArg == 8 && cfg->flipStatus.flipPendingNum == 0, "the changed legacy flip status is wrong");
    }
    AgcDriverUnregisterVideoOutput_nid_postfix(7, gate);
    void* const fifth[1] = {storage.data() + 98304};
    auto strictTiled = tiled;
    strictTiled.option = 8;
    check(sceVideoOutRegisterBuffers(handle, 4, fifth, 1, &strictTiled) == 3, "the PS4 tiled buffer with option 8 (strict colorimetry) was not registered as set 3");
    {
        std::lock_guard lock(cfg->mutex);
        check(cfg->groups[3].attribute.option == 8, "the PS4 buffer option 8 was not stored");
        auto plain = cfg->groups[3];
        plain.attribute.option = 0;
        const auto strict = DescribeVideoOutBuffer(cfg->buffers[4], cfg->groups[3]);
        const auto same = DescribeVideoOutBuffer(cfg->buffers[4], plain);
        check(strict.address == same.address && strict.pixelFormat == same.pixelFormat && strict.width == same.width && strict.height == same.height && strict.tilingMode == same.tilingMode && strict.pitchInPixel == same.pitchInPixel && strict.dccAddress == same.dccAddress && strict.dccClearColor == same.dccClearColor && strict.alignment == same.alignment && strict.tilingMode == AgcDriver::DisplayTilingGcn, "the PS4 buffer with option 8 is not described as the same buffer with option 0");
    }
    sceVideoOutClose(handle);
    const int ps5Handle = sceVideoOutOpen(255, 0, 0, nullptr);
    alignas(VideoOutFlipStatus) std::array<std::uint8_t, sizeof(VideoOutFlipStatus)> raw{};
    raw.fill(0xaa);
    check(sceVideoOutGetFlipStatus(ps5Handle, reinterpret_cast<VideoOutFlipStatus*>(raw.data())) == 0, "the PS5 flip status failed");
    check(std::all_of(raw.begin() + sizeof(VideoOutFlipStatusPs4), raw.end(), [](std::uint8_t value) { return value == 0; }), "the PS5 flip status did not fill its 128 bytes");
    VideoOutBuffers ps5Buffer{storage.data(), nullptr, {nullptr, nullptr}};
    check(sceVideoOutRegisterBuffers2(ps5Handle, 0, 0, &ps5Buffer, 1, &ps5, 0, nullptr) == 0, "the PS5 group was not registered");
    sceVideoOutClose(ps5Handle);
    const int vrHandle = sceVideoOutOpen(255, 0, 0, nullptr);
    void* const plainBuffer[1] = {storage.data()};
    void* const vrBuffer[1] = {storage.data() + 32768};
    void* const vrStrictBuffer[1] = {storage.data() + 65536};
    auto vr = tiled;
    vr.option = 7;
    auto vrStrict = tiled;
    vrStrict.option = 15;
    check(sceVideoOutRegisterBuffers(vrHandle, 0, plainBuffer, 1, &tiled) == 0, "the PS4 buffer without an option was not registered as set 0");
    check(sceVideoOutRegisterBuffers(vrHandle, 1, vrBuffer, 1, &vr) == 1, "the PS4 buffer with option 7 (VR) was not registered as set 1");
    check(sceVideoOutRegisterBuffers(vrHandle, 2, vrStrictBuffer, 1, &vrStrict) == 2, "the PS4 buffer with options 7 and 8 was not registered as set 2");
    auto vrChange = vrStrict;
    vrChange.pitch_in_pixel = 128;
    check(sceVideoOutSubmitChangeBufferAttribute(vrHandle, 0, &vrChange) == 0, "the PS4 change to options 7 and 8 failed");
    for (const std::uint32_t option : {3u, 6u, 0x17u}) {
        auto partial = tiled;
        partial.option = option;
        check(expectFailure([&] { sceVideoOutRegisterBuffers(vrHandle, 3, vrStrictBuffer, 1, &partial); }).find("VIDEO_OUT_ERROR_INVALID_OPTION") != std::string::npos, "a PS4 buffer option without all VR bits or with bit 0x10 was accepted");
        auto partialChange = vrChange;
        partialChange.option = option;
        check(expectFailure([&] { sceVideoOutSubmitChangeBufferAttribute(vrHandle, 0, &partialChange); }).find("VIDEO_OUT_ERROR_INVALID_OPTION") != std::string::npos, "a PS4 change to an option without all VR bits or with bit 0x10 was accepted");
    }
    {
        const auto cfg = VideoOutDriver::Get().GetConfig(vrHandle);
        std::lock_guard lock(cfg->mutex);
        check(cfg->groups[0].attribute.option == 15 && cfg->groups[0].ps4Pitch == 128 && cfg->groups[1].attribute.option == 7 && cfg->groups[2].attribute.option == 15, "the PS4 VR buffer options were not stored");
        check(expectFailure([&] { DescribeVideoOutBuffer(cfg->buffers[0], cfg->groups[0]); }).find("buffer option 15") != std::string::npos, "a PS4 buffer changed to the VR option can be shown");
        check(expectFailure([&] { DescribeVideoOutBuffer(cfg->buffers[1], cfg->groups[1]); }).find("buffer option 7") != std::string::npos, "a PS4 buffer with the VR option can be shown");
        check(expectFailure([&] { DescribeVideoOutBuffer(cfg->buffers[2], cfg->groups[2]); }).find("buffer option 15") != std::string::npos, "a PS4 buffer with the VR and strict colorimetry options can be shown");
    }
    sceVideoOutClose(vrHandle);
    LibcRunShutdown_nid_postfix();
}

void testDeferredBuffer() {
    const int handle = sceVideoOutOpen(255, 0, 0, nullptr);
    auto cfg = VideoOutDriver::Get().GetConfig(handle);
    alignas(8) static std::uint32_t reached = 0;
    reached = 0;
    const auto label = reinterpret_cast<std::uintptr_t>(&reached);
    std::array<uint32_t, 13> flip{0xc0053c00u, 0x13u, static_cast<uint32_t>(label), static_cast<uint32_t>(label >> 32u), 1u, 0xffffffffu, 0u,
                                  0xc004105c, static_cast<uint32_t>(handle), 0, 1, 3, 0};
    Packet flipPacket{flip.data(), 13, 0, {}};
    check(sceAgcDriverSubmitDcb(&flipPacket) == 0, "a GPU flip of a buffer registered before the GPU reaches it was rejected at submit");
    std::vector<std::byte> allocation(65536 + 65535);
    const auto storage = alignedBuffer(allocation);
    VideoOutBuffers buffer{storage.data(), nullptr, {nullptr, nullptr}};
    VideoOutBufferAttribute2 attribute{};
    sceVideoOutSetBufferAttribute2(&attribute, 0x8000000000000000ull, 0, 64, 64, 0, 0, 0);
    check(sceVideoOutRegisterBuffers2(handle, 0, 0, &buffer, 1, &attribute, 0, nullptr) == 0, "buffer registration failed");
    std::atomic_ref<std::uint32_t>(reached).store(1u, std::memory_order_release);
    {
        std::unique_lock lock(cfg->mutex);
        const bool done = cfg->vblankCond.wait_for(lock, std::chrono::seconds(30), [&] { return cfg->failure || cfg->flipStatus.count == 1; });
        if (cfg->failure) std::rethrow_exception(cfg->failure);
        check(done, "the deferred flip did not complete");
        check(cfg->flipStatus.flipArg == 3 && cfg->flipStatus.currentBuffer == 0, "the deferred flip presented the wrong request");
    }
    AgcDriverWaitIdle_nid_postfix();
    sceVideoOutUnregisterBuffers(handle, 0);
    sceVideoOutClose(handle);
    LibcRunShutdown_nid_postfix();
}

bool cpuFlipsQueue() {
    return APS5_ENABLE_TIMING_LOG || std::getenv("APS5_CPU_FLIP_IN_ORDER") != nullptr || std::getenv("APS5_SYNC_FLIP") != nullptr;
}

void testCpuFlipOrder() {
    const bool inOrder = cpuFlipsQueue();
    const int handle = sceVideoOutOpen(255, 0, 0, nullptr);
    auto cfg = VideoOutDriver::Get().GetConfig(handle);
    std::vector<std::byte> allocation(65536 + 65535);
    const auto storage = alignedBuffer(allocation);
    VideoOutBuffers buffer{storage.data(), nullptr, {nullptr, nullptr}};
    VideoOutBufferAttribute2 attribute{};
    sceVideoOutSetBufferAttribute2(&attribute, 0x8000000000000000ull, 0, 64, 64, 0, 0, 0);
    check(sceVideoOutRegisterBuffers2(handle, 0, 0, &buffer, 1, &attribute, 0, nullptr) == 0, "buffer registration failed");
    const auto flipsWithin = [&](int count, std::chrono::milliseconds limit) {
        std::unique_lock lock(cfg->mutex);
        const bool done = cfg->vblankCond.wait_for(lock, limit, [&] { return cfg->failure || cfg->flipStatus.count == count; });
        if (cfg->failure) std::rethrow_exception(cfg->failure);
        return done;
    };
    const auto shownArgument = [&] {
        std::lock_guard lock(cfg->mutex);
        return cfg->flipStatus.flipArg;
    };
    auto first = std::make_shared<Gate>();
    AgcDriverRegisterVideoOutput_nid_postfix(7, first);
    std::array<uint32_t, 6> firstHeld{0xc004105c, 7, 0xfffffffeu, 1, 0, 0};
    Packet firstPacket{firstHeld.data(), 6, 0, {}};
    check(sceAgcDriverSubmitDcb(&firstPacket) == 0, "the first gated submission was not accepted");
    std::thread flipThread([&] { check(sceVideoOutSubmitFlip(handle, 0, 1, 5) == 0, "the flip thread's flip was not accepted"); });
    flipThread.join();
    const bool ahead = flipsWithin(1, std::chrono::milliseconds(inOrder ? 1000 : 8000));
    if (inOrder) check(!ahead, "with CPU flips in order a flip completed while a queue-0 submission ahead of it was held");
    else check(ahead, "a flip from a thread that never submitted queue-0 work waited for a held queue-0 submission");
    first->Release();
    check(flipsWithin(1, std::chrono::seconds(30)), "the flip thread's flip did not complete");
    check(shownArgument() == 5, "the flip thread's flip presented the wrong request");
    auto second = std::make_shared<Gate>();
    AgcDriverRegisterVideoOutput_nid_postfix(8, second);
    std::array<uint32_t, 6> secondHeld{0xc004105c, 8, 0xfffffffeu, 1, 0, 0};
    Packet secondPacket{secondHeld.data(), 6, 0, {}};
    check(sceAgcDriverSubmitDcb(&secondPacket) == 0, "the second gated submission was not accepted");
    check(sceVideoOutSubmitFlip(handle, 0, 1, 6) == 0, "the submitting thread's flip was not accepted");
    check(!flipsWithin(2, std::chrono::milliseconds(1000)), "a flip from the thread that submitted queue-0 work completed ahead of that work");
    second->Release();
    check(flipsWithin(2, std::chrono::seconds(30)), "the submitting thread's flip did not complete");
    check(shownArgument() == 6, "the submitting thread's flip presented the wrong request");
    AgcDriverWaitIdle_nid_postfix();
    constexpr int resourceBusy = static_cast<int>(0x80290009u);
    check(sceVideoOutUnregisterBuffers(handle, 0) == resourceBusy, "the set on screen was unregistered");
    {
        std::lock_guard lock(cfg->mutex);
        check(cfg->groups[0].occupied && cfg->buffers[0].groupIndex == 0, "a refused unregistration released the set on screen");
    }
    sceVideoOutClose(handle);
    AgcDriverUnregisterVideoOutput_nid_postfix(7, first);
    AgcDriverUnregisterVideoOutput_nid_postfix(8, second);
    LibcRunShutdown_nid_postfix();
}

void testUnregisteredBuffer() {
    const int handle = sceVideoOutOpen(255, 0, 0, nullptr);
    auto cfg = VideoOutDriver::Get().GetConfig(handle);
    std::vector<std::byte> allocation(65536 + 65535);
    const auto storage = alignedBuffer(allocation);
    VideoOutBuffers buffer{storage.data(), nullptr, {nullptr, nullptr}};
    VideoOutBufferAttribute2 attribute{};
    sceVideoOutSetBufferAttribute2(&attribute, 0x8000000000000000ull, 0, 64, 64, 0, 0, 0);
    check(sceVideoOutRegisterBuffers2(-1, 0, 0, &buffer, 1, &attribute, 0, nullptr) == VIDEO_OUT_ERROR_INVALID_HANDLE, "registration on an invalid handle was accepted");
    check(sceVideoOutRegisterBuffers2(handle, 0, 0, &buffer, 1, &attribute, 0, nullptr) == 0, "buffer registration failed");
    check(sceVideoOutUnregisterBuffers(-1, 0) == VIDEO_OUT_ERROR_INVALID_HANDLE, "unregistration on an invalid handle was accepted");
    check(sceVideoOutUnregisterBuffers(handle, -1) == VIDEO_OUT_ERROR_INVALID_VALUE, "a negative set was unregistered");
    check(sceVideoOutUnregisterBuffers(handle, 1) == VIDEO_OUT_ERROR_INVALID_VALUE, "an unused set was unregistered");
    check(sceVideoOutUnregisterBuffers(handle, 0) == 0, "buffer unregistration failed");
    ReachedFlipsWait_nid_no_patch(cfg, 0)->Wait();
    check(expectFailure([&] { static_cast<void>(ReachedFlipsWait_nid_no_patch(cfg, 1)); }).find("never registered") != std::string::npos, "a wait for the reached flips of a buffer that was never registered was accepted");
    VideoOutBufferAttribute2 changed = attribute;
    changed.width = 32;
    for (const int set : {0, 3, 4, 100, -1}) {
        check(sceVideoOutSubmitChangeBufferAttribute2(handle, set, &changed, nullptr) == VIDEO_OUT_ERROR_INVALID_INDEX, "an attribute change of an unregistered or out of range set did not return its invalid index error");
    }
    int option = 0;
    check(sceVideoOutSubmitChangeBufferAttribute2(handle, 0, &changed, &option) == VIDEO_OUT_ERROR_INVALID_OPTION, "an attribute change with an option did not return its invalid option error before the registration check");
    std::array<uint32_t, 6> flip{0xc004105c, static_cast<uint32_t>(handle), 0, 1, 7, 0};
    Packet flipPacket{flip.data(), 6, 0, {}};
    check(sceAgcDriverSubmitDcb(&flipPacket) == 0, "a GPU flip of an unregistered buffer was rejected at submit");
    {
        std::unique_lock lock(cfg->mutex);
        const bool done = cfg->vblankCond.wait_for(lock, std::chrono::seconds(30), [&] { return cfg->failure || cfg->flipStatus.count == 1; });
        if (cfg->failure) std::rethrow_exception(cfg->failure);
        check(done, "a GPU flip of an unregistered buffer did not complete");
        check(cfg->flipStatus.flipPendingNum == 0 && cfg->flipStatus.flipArg == 7 && cfg->bufferPending[0] == 0, "a GPU flip of an unregistered buffer left pending state");
    }
    AgcDriverWaitIdle_nid_postfix();
    sceVideoOutClose(handle);
    check(sceVideoOutSubmitChangeBufferAttribute2(handle, 0, &changed, nullptr) == VIDEO_OUT_ERROR_INVALID_HANDLE, "an attribute change on a closed handle did not return its invalid handle error");
    LibcRunShutdown_nid_postfix();
}

std::size_t tiledOffset(uint32_t x, uint32_t y, uint32_t width) {
    constexpr std::array<uint32_t, 7> xMasks{4, 8, 128, 256, 0x2200, 0x800, 0x8400};
    constexpr std::array<uint32_t, 7> yMasks{16, 32, 64, 0x1100, 0x200, 0x400, 0x4800};
    uint32_t offset = 0;
    for (uint32_t bit = 0; bit < 7; ++bit) {
        if ((x & (1u << bit)) != 0) offset ^= xMasks[bit];
        if ((y & (1u << bit)) != 0) offset ^= yMasks[bit];
    }
    return (static_cast<std::size_t>(y / 128u) * ((width + 127u) / 128u) + x / 128u) * 65536u + offset;
}

void fillBuffer(std::span<std::byte> bytes, uint32_t width, uint32_t height) {
    for (uint32_t y = 0; y < height; ++y) {
        for (uint32_t x = 0; x < width; ++x) {
            const auto offset = tiledOffset(x, y, width);
            bytes[offset] = static_cast<std::byte>(x & 255u);
            bytes[offset + 1] = static_cast<std::byte>(y & 255u);
            bytes[offset + 2] = static_cast<std::byte>((x ^ y) & 255u);
            bytes[offset + 3] = std::byte{255};
        }
    }
}

void testDecode() {
    std::vector<std::byte> allocation(6 * 65536 + 65535);
    const auto tiled = alignedBuffer(allocation);
    AgcDriver::DisplayBuffer buffer{reinterpret_cast<uint64_t>(tiled.data()), 0x8000000000000000ull, 259, 137};
    check(AgcDriver::DisplayBufferSize(buffer) == tiled.size(), "incorrect padded display footprint");
    fillBuffer(tiled, buffer.width, buffer.height);
    for (const auto format : {0x8000000000000000ull, 0x8000000022000000ull}) {
        buffer.pixelFormat = format;
        const auto pixels = AgcDriver::ReadDisplayBuffer(buffer);
        for (uint32_t y = 0; y < buffer.height; ++y) {
            for (uint32_t x = 0; x < buffer.width; ++x) {
                const auto offset = (static_cast<std::size_t>(y) * buffer.width + x) * 4;
                const auto blue = format == 0x8000000000000000ull ? x : x ^ y;
                const auto red = format == 0x8000000000000000ull ? x ^ y : x;
                check(pixels[offset] == static_cast<std::byte>(blue & 255u) && pixels[offset + 1] == static_cast<std::byte>(y & 255u) && pixels[offset + 2] == static_cast<std::byte>(red & 255u) && pixels[offset + 3] == std::byte{255}, "detiled pixel or channel order mismatch");
            }
        }
    }
    expectFailure([&] { AgcDriver::DecodeDisplayBuffer(buffer, std::span(tiled).first(tiled.size() - 1)); });
    buffer.pixelFormat = 0;
    expectFailure([&] { AgcDriver::DisplayBufferSize(buffer); });
    buffer.pixelFormat = 0x8000000000000000ull;
    ++buffer.address;
    expectFailure([&] { AgcDriver::ReadDisplayBuffer(buffer); });
    buffer.address = std::numeric_limits<uint64_t>::max() & ~uint64_t{65535};
    expectFailure([&] { AgcDriver::DisplayBufferSize(buffer); });
    const VideoOutBuffer registered{0, reinterpret_cast<uint64_t>(tiled.data()), 0};
    BufferAttributeGroup group{};
    sceVideoOutSetBufferAttribute2(&group.attribute, 0x8000000000000000ull, 0, 259, 137, VIDEO_OUT_BUFFER_ATTRIBUTE_OPTION_NONE, 0, 0);
    group.occupied = true;
    const auto plain = DescribeVideoOutBuffer(registered, group);
    group.attribute.option = VIDEO_OUT_BUFFER_ATTRIBUTE_OPTION_STRICT_COLORIMETRY;
    const auto strict = DescribeVideoOutBuffer(registered, group);
    check(strict.address == plain.address && strict.pixelFormat == plain.pixelFormat && strict.width == plain.width && strict.height == plain.height && strict.tilingMode == plain.tilingMode && strict.pitchInPixel == plain.pitchInPixel, "the STRICT_COLORIMETRY option changed the described buffer");
    for (const uint64_t option : {1ull, 32ull, 40ull}) {
        group.attribute.option = option;
        check(expectFailure([&] { DescribeVideoOutBuffer(registered, group); }).find("buffer option " + std::to_string(option)) != std::string::npos, "an unsupported buffer option was accepted");
    }
    sceVideoOutSetBufferAttribute2(&group.attribute, 0x8000000000000000ull, 0, 259, 137, VIDEO_OUT_BUFFER_ATTRIBUTE_OPTION_NONE, 0, 0);
    sceVideoOutAddBufferAttributeOption(&group.attribute, VIDEO_OUT_BUFFER_ATTRIBUTE_OPTION_STRICT_COLORIMETRY);
    check(group.attribute.option == VIDEO_OUT_BUFFER_ATTRIBUTE_OPTION_STRICT_COLORIMETRY && group.attribute.width == 259 && group.attribute.height == 137, "an added buffer option was not stored");
    sceVideoOutAddBufferAttributeOption(&group.attribute, VIDEO_OUT_BUFFER_ATTRIBUTE_OPTION_STRICT_COLORIMETRY);
    check(group.attribute.option == VIDEO_OUT_BUFFER_ATTRIBUTE_OPTION_STRICT_COLORIMETRY, "adding a buffer option twice changed it");
    check(DescribeVideoOutBuffer(registered, group).address == plain.address, "a buffer with an added supported option was rejected");
    sceVideoOutAddBufferAttributeOption(&group.attribute, 0x20);
    check(group.attribute.option == 0x28, "an added buffer option did not keep the existing bits");
    check(expectFailure([&] { DescribeVideoOutBuffer(registered, group); }).find("buffer option 40") != std::string::npos, "an unsupported added buffer option was accepted");
    check(expectFailure([&] { sceVideoOutAddBufferAttributeOption(nullptr, 0x20); }).find("faults on") != std::string::npos, "a null attribute was accepted");
    sceVideoOutRemoveBufferAttributeOption(&group.attribute, 0x21);
    check(group.attribute.option == VIDEO_OUT_BUFFER_ATTRIBUTE_OPTION_STRICT_COLORIMETRY && group.attribute.width == 259 && group.attribute.height == 137, "a removed buffer option was not cleared alone");
    check(DescribeVideoOutBuffer(registered, group).address == plain.address, "a buffer whose unsupported option was removed was rejected");
    sceVideoOutRemoveBufferAttributeOption(&group.attribute, VIDEO_OUT_BUFFER_ATTRIBUTE_OPTION_STRICT_COLORIMETRY);
    check(group.attribute.option == VIDEO_OUT_BUFFER_ATTRIBUTE_OPTION_NONE, "removing the last buffer option did not clear it");
    check(expectFailure([&] { sceVideoOutRemoveBufferAttributeOption(nullptr, 0x20); }).find("faults on") != std::string::npos, "a null attribute was accepted for removal");
    check(expectFailure([&] { sceVideoOutSetBufferAttribute(nullptr, 0x80000000u, 0, 0, 1920, 1080, 0); }).find("faults on") != std::string::npos, "a null attribute was accepted");
    check(expectFailure([&] { sceVideoOutSetBufferAttribute2(nullptr, 0x8000000000000000ull, 0, 1920, 1080, 0, 0, 0); }).find("faults on") != std::string::npos, "a null attribute was accepted");
    VideoOutBuffer dccBuffer{0, reinterpret_cast<uint64_t>(tiled.data()), 0x7f0000};
    sceVideoOutSetBufferAttribute2(&group.attribute, 0x8000000000000000ull, 0, 259, 137, VIDEO_OUT_BUFFER_ATTRIBUTE_OPTION_NONE, 0x208, 0x11223344);
    group.category = VIDEO_OUT_BUFFER_ATTRIBUTE_CATEGORY_COMPRESSED;
    const auto compressed = DescribeVideoOutBuffer(dccBuffer, group);
    check(compressed.address == dccBuffer.dataAddress && compressed.dccAddress == 0x7f0000 && compressed.dccClearColor == 0x11223344, "DCC metadata or clear color was not described");
    group.attribute.dcc_control = 0x100024;
    check(DescribeVideoOutBuffer(dccBuffer, group).dccAddress == 0x7f0000, "independent 128-byte DCC blocks were rejected");
    group.attribute.dcc_control = 0x209;
    check(expectFailure([&] { DescribeVideoOutBuffer(dccBuffer, group); }).find("DCC control 0x209") != std::string::npos, "an unknown DCC control bit was accepted");
    group.attribute.dcc_control = 0x208;
    group.attribute.tiling_mode = 1;
    check(expectFailure([&] { DescribeVideoOutBuffer(dccBuffer, group); }).find("linear") != std::string::npos, "a linear DCC buffer was accepted");
    group.attribute.tiling_mode = 0;
    dccBuffer.metadataAddress = 0;
    check(expectFailure([&] { DescribeVideoOutBuffer(dccBuffer, group); }).find("without DCC metadata") != std::string::npos, "a compressed buffer without metadata was accepted");
    dccBuffer.metadataAddress = 0x7f0000;
    group.category = VIDEO_OUT_BUFFER_ATTRIBUTE_CATEGORY_UNCOMPRESSED;
    check(expectFailure([&] { DescribeVideoOutBuffer(dccBuffer, group); }).find("DCC metadata 0x7f0000") != std::string::npos, "an uncompressed buffer with DCC metadata was accepted");
    group.category = 2;
    check(expectFailure([&] { DescribeVideoOutBuffer(dccBuffer, group); }).find("category 2") != std::string::npos, "an unknown buffer category was accepted");
}

void testOpenParam() {
    using Words = std::array<std::uint32_t, 6>;
    constexpr auto first = VIDEO_OUT_OPEN_PARAM_FIRST_WORD;
    for (const Words& rejected : {
             Words{24, 0, 0, 0, 0, 0},
             Words{first, 2, 0, 0, 0, 0},
             Words{first, 0, 0, 0x101, 0, 0},
             Words{first, 1, 255, 0, 0, 0},
             Words{first, 1, 768, 0, 0, 0},
             Words{first, 0, 0, 1, 0, 0},
             Words{first, 0, 0, 1, 0x2000, 0},
             Words{first, 0, 0, 1, 0, 1},
         }) {
        expectFailure([&] { sceVideoOutOpen(255, 0, 0, rejected.data()); });
    }
    std::array<std::uint32_t, 4> zeroed{first, 0, 0, 0};
    const auto zeroedHandle = sceVideoOutOpen(255, 0, 0, zeroed.data());
    check(zeroedHandle >= 0, "open with a zeroed param failed");
    sceVideoOutClose(zeroedHandle);
    for (const Words& accepted : {Words{first, 1, 767, 0, 0, 0}, Words{first, 0, 0, 1, 1, 0}}) {
        const auto handle = sceVideoOutOpen(255, 0, 0, accepted.data());
        check(handle >= 0, "open with a valid service thread setting failed");
        sceVideoOutClose(handle);
    }
}

void testControls() {
    testOpenParam();
    const std::array<std::uint32_t, 22> openParam{VIDEO_OUT_OPEN_PARAM_FIRST_WORD, 1, 0x100, 1, 0x1FFF};
    const auto handle = sceVideoOutOpen(255, 0, 0, openParam.data());
    check(handle >= 0, "open with the highest priority on every CPU failed");
    const auto cfg = VideoOutDriver::Get().GetConfig(handle);
    check(sceVideoOutIsOutputSupported(handle, VIDEO_OUT_OUTPUT_MODE_DEFAULT, nullptr, nullptr, 0) == 1, "default output mode is unsupported");
    const int highFrameRate = sceVideoOutIsOutputSupported(handle, VIDEO_OUT_OUTPUT_MODE_119_88HZ, nullptr, nullptr, 0);
    check(highFrameRate == 1 || highFrameRate == 0, "unexpected high-frame-rate support result");
    check(sceVideoOutConfigureOutput(handle, VIDEO_OUT_OUTPUT_MODE_119_88HZ, nullptr, nullptr, 0) == VIDEO_OUT_ERROR_UNSUPPORTED_OUTPUT_MODE, "unavailable output mode was configured");
    check(sceVideoOutIsOutputSupported(handle, 0xd000000aull, nullptr, nullptr, 0) == VIDEO_OUT_ERROR_UNKNOWN_OUTPUT_MODE, "unknown output mode is supported");
    check(sceVideoOutConfigureOutput(handle, 0xd000000aull, nullptr, nullptr, 0) == VIDEO_OUT_ERROR_UNKNOWN_OUTPUT_MODE, "unknown output mode was configured");
    check(sceVideoOutConfigureOutput(handle, VIDEO_OUT_OUTPUT_MODE_DEFAULT, nullptr, nullptr, 0) == 0, "default output mode was rejected");
#ifdef _WIN32
    check(_putenv_s("APS5_FLIP_RATE", "") == 0, "APS5_FLIP_RATE was not cleared");
#else
    check(unsetenv("APS5_FLIP_RATE") == 0 || std::getenv("APS5_FLIP_RATE") == nullptr, "APS5_FLIP_RATE was not cleared");
#endif
    for (const int unopened : {-1, 99}) {
        check(sceVideoOutSetWindowModeMargins(unopened, 0, 0) == VIDEO_OUT_ERROR_INVALID_HANDLE, "window mode margins on an invalid handle were not refused");
    }
    for (const std::pair<int, int> margins : {std::pair{0, 0}, std::pair{100, 100}, std::pair{2000, 2000}, std::pair{2160, 2160}, std::pair{4095, 0}, std::pair{0, 4095}}) {
        check(sceVideoOutSetWindowModeMargins(handle, margins.first, margins.second) == 0, "window mode margins within the measured range were refused");
    }
    for (const std::pair<int, int> margins : {std::pair{-1, -1}, std::pair{4096, 0}, std::pair{0, 4096}, std::pair{65536, 0}, std::pair{0, 65536}, std::pair{100000, 0}, std::pair{0, 100000}}) {
        check(sceVideoOutSetWindowModeMargins(handle, margins.first, margins.second) == VIDEO_OUT_ERROR_INVALID_VALUE, "window mode margins outside the measured range were accepted");
    }
    for (int rate = 0; rate <= 3; ++rate) {
        check(sceVideoOutSetFlipRate(handle, rate) == 0 && cfg->flipRate == rate, "flip rate was not applied");
    }
    for (const int rate : {30, 60, -1, std::numeric_limits<int>::max()}) {
        check(sceVideoOutSetFlipRate(handle, rate) == VIDEO_OUT_ERROR_INVALID_VALUE, "flip rate outside 0..3 was accepted");
        check(cfg->flipRate == 3, "a rejected flip rate changed the stored rate");
    }
    VideoOutColorSettings settings{};
    expectFailure([&] { sceVideoOutColorSettingsSetGamma(&settings, std::numeric_limits<float>::quiet_NaN()); });
    expectFailure([&] { sceVideoOutColorSettingsSetGamma_(&settings, 1.0f, sizeof(VideoOutColorSettings) - 1); });
    check(sceVideoOutColorSettingsSetGamma_(&settings, 1.2f, sizeof(VideoOutColorSettings)) == 0, "gamma wrapper rejected valid size");
    check(settings.gamma == 1.2f, "gamma wrapper failed to forward value");

    expectFailure([&] { sceVideoOutAdjustColor_(handle, &settings, sizeof(VideoOutColorSettings) - 1); });
    check(sceVideoOutAdjustColor_(handle, &settings, sizeof(VideoOutColorSettings)) == 0, "adjust color wrapper rejected valid size");

    VideoOutColorSpaceConversionSettings cscSettings{};
    expectFailure([&] { sceVideoOutColorSpaceConversionSettingsSetDefaultSdrToHdrConversion_(&cscSettings, sizeof(VideoOutColorSpaceConversionSettings) - 1); });
    check(sceVideoOutColorSpaceConversionSettingsSetDefaultSdrToHdrConversion_(&cscSettings, sizeof(VideoOutColorSpaceConversionSettings)) == 0, "default SDR to HDR wrapper rejected valid size");

    expectFailure([&] { sceVideoOutColorSpaceConversionSettingsSetSdrToHdrConversion_(&cscSettings, 1.0f, 0, sizeof(VideoOutColorSpaceConversionSettings) - 1); });
    check(sceVideoOutColorSpaceConversionSettingsSetSdrToHdrConversion_(&cscSettings, 1.0f, 0, sizeof(VideoOutColorSpaceConversionSettings)) == 0, "SDR to HDR conversion wrapper rejected valid size");

    expectFailure([&] { sceVideoOutAdjustColorSpaceConversion_(handle, &cscSettings, sizeof(VideoOutColorSpaceConversionSettings) - 1); });
    check(sceVideoOutAdjustColorSpaceConversion_(handle, &cscSettings, sizeof(VideoOutColorSpaceConversionSettings)) == 0, "adjust color space conversion wrapper rejected valid size");
    KernelEqueue queue = 0;
    check(sceKernelCreateEqueue(&queue, "VideoOut test") == 0, "event queue creation failed");
    auto owner = EqueuePin_nid_postfix(queue);
    check(sceVideoOutAddOutputModeEvent(queue, handle, nullptr) == 0, "output mode subscription failed");
    KernelEvent event{};
    check(owner->GetTriggeredEvents(&event, 1) == 1, "initial output mode event missing");
    int64_t mode = 0;
    check(sceVideoOutGetEventData(&event, &mode) == 0 && mode == VIDEO_OUT_OUTPUT_MODE_DEFAULT && sceVideoOutGetEventCount(&event) == 1, "initial output mode event encoding is wrong");
    check(sceVideoOutDeleteOutputModeEvent(queue, handle) == 0, "output mode unsubscription failed");
    {
        std::lock_guard lock(cfg->mutex);
        check(cfg->outputModeEvents.empty(), "output mode unsubscription did not clear registration");
    }
    check(sceVideoOutDeleteOutputModeEvent(queue, handle) == VIDEO_OUT_ERROR_INVALID_EVENT, "duplicate output mode unsubscription did not return INVALID_EVENT");
    check(sceVideoOutDeleteOutputModeEvent(0, handle) == VIDEO_OUT_ERROR_INVALID_EVENT_QUEUE, "output mode unsubscription from queue 0 did not return INVALID_EVENT_QUEUE");
    check(sceVideoOutDeleteOutputModeEvent(queue, -1) == VIDEO_OUT_ERROR_INVALID_HANDLE, "output mode unsubscription on an invalid handle was accepted");
    check(sceVideoOutSysGetBus(handle) == VIDEO_OUT_BUS_TYPE_MAIN, "the main port's bus is not main");
    check(sceVideoOutSysGetBus(0) == VIDEO_OUT_ERROR_INVALID_HANDLE, "a bus was reported for a null handle");
    check(sceVideoOutSysGetBus(handle + 1) == VIDEO_OUT_ERROR_INVALID_HANDLE, "a bus was reported for a port that is not open");
    check(sceVideoOutSysGetBus(-1) == VIDEO_OUT_ERROR_INVALID_HANDLE, "a bus was reported for a negative handle");
    check(sceVideoOutSysGetBus(6) == VIDEO_OUT_ERROR_INVALID_HANDLE, "a bus was reported past the last port");
    constexpr int invalidIndex = static_cast<int>(0x80290001u);
    check(sceVideoOutSysAddSetModeEvent2(queue, 2, nullptr) == invalidIndex, "set mode subscription on index 2 was accepted");
    check(sceVideoOutSysAddSetModeEvent2(queue, -1, nullptr) == invalidIndex, "set mode subscription on a negative index was accepted");
    check(sceVideoOutSysAddSetModeEvent2(queue, 1, nullptr) == VIDEO_OUT_ERROR_INVALID_HANDLE, "set mode subscription on an unopened port was accepted");
    check(sceVideoOutSysAddSetModeEvent2(queue, 0, &mode) == 0, "set mode subscription on the main port failed");
    check(owner->GetTriggeredEvents(&event, 1) == 1 && event.udata == &mode && sceVideoOutGetEventId(&event) == VIDEO_OUT_EVENT_SET_MODE, "set mode event missing");
    {
        std::lock_guard lock(cfg->mutex);
        check(cfg->outputModeEvents.size() == 1, "set mode subscription was not recorded");
    }
    check(sceVideoOutDeleteOutputModeEvent(queue, handle) == 0, "set mode unsubscription failed");
    std::uint32_t pipeline[8];
    std::fill_n(pipeline, 8, 0xdeadbeefu);
    check(sceVideoOutGetPipelineStatus(nullptr, 0) == static_cast<int>(0x80290002u), "a null pipeline status was accepted");
    check(sceVideoOutGetPipelineStatus(pipeline, 1) == static_cast<int>(0x80290002u), "a nonzero pipeline reservation was accepted");
    check(sceVideoOutGetPipelineStatus(pipeline, 0) == static_cast<int>(0x802900FFu), "the pipeline query did not report the device error");
    check(pipeline[0] == 0xdeadbeefu && pipeline[7] == 0xdeadbeefu, "the pipeline status wrote on failure");
    check(sceVideoOutAddVblankEvent(queue, handle, nullptr) == 0 && sceVideoOutAddVblankEvent(queue, handle, &settings) == 0, "vblank subscription failed");
    {
        std::lock_guard lock(cfg->mutex);
        check(cfg->vblankEvents.size() == 1, "duplicate vblank subscription");
    }
    check(sceVideoOutAddVrrActiveStatusEvent(queue, handle, &settings) == 0, "VRR status subscription failed");
    {
        std::lock_guard lock(cfg->mutex);
        check(cfg->vrrStatusEvents.size() == 1, "VRR status subscription was not recorded");
    }
    check(sceVideoOutWaitVblank(handle) == 0, "vblank wait failed");
    check(owner->GetTriggeredEvents(&event, 1) == 1 && event.udata == &settings && sceVideoOutGetEventId(&event) == VIDEO_OUT_EVENT_VBLANK, "vblank event or updated user data missing");
    check(sceVideoOutAddPreVblankStartEvent(queue, handle, &mode) == 0, "pre-vblank subscription failed");
    check(sceVideoOutWaitVblank(handle) == 0, "vblank wait failed");
    std::array<KernelEvent, 8> events{};
    const int collected = owner->GetTriggeredEvents(events.data(), static_cast<int>(events.size()));
    check(collected >= 2, "pre-vblank or vblank event missing");
    const auto end = events.begin() + collected;
    check(std::any_of(events.begin(), end, [&](KernelEvent& item) { return sceVideoOutGetEventId(&item) == VIDEO_OUT_EVENT_VBLANK && item.udata == &settings; }), "vblank event missing");
    check(std::any_of(events.begin(), end, [&](KernelEvent& item) { return sceVideoOutGetEventId(&item) == VIDEO_OUT_EVENT_PRE_VBLANK_START && item.udata == &mode; }), "pre-vblank event missing");
    check(sceVideoOutDeletePreVblankStartEvent(queue, handle) == 0, "pre-vblank unsubscription failed");
    std::vector<std::byte> allocation(65536 + 65535);
    const auto storage = alignedBuffer(allocation);
    VideoOutBuffers buffer{storage.data(), nullptr, {allocation.data(), storage.data()}};
    VideoOutBufferAttribute2 attribute{};
    attribute.width = 64;
    attribute.height = 64;
    attribute.pixel_format = 0x8000000000000000ull;
    constexpr int invalidValue = static_cast<int>(0x80290001u);
    const std::array<VideoOutBuffers, 5> pastLast{buffer, buffer, buffer, buffer, buffer};
    check(sceVideoOutRegisterBuffers2(handle, 3, 15, pastLast.data(), 5, &attribute, 0, nullptr) == invalidValue, "buffers 15 to 19 were not refused with INVALID_VALUE");
    {
        std::lock_guard lock(cfg->mutex);
        check(!cfg->groups[3].occupied && !cfg->buffers[15].Occupied(), "a refused registration past the last buffer registered something");
    }
    check(sceVideoOutRegisterBuffers2(handle, 0, 0, &buffer, 1, &attribute, 0, nullptr) == 0, "buffers with set reserved pointers were rejected");
    check(sceVideoOutAddFlipEvent(queue, handle, &settings) == 0, "flip event subscription failed");
    {
        std::lock_guard lock(cfg->mutex);
        check(cfg->flipEvents.size() == 1, "flip event subscription was not recorded");
    }
    check(sceVideoOutDeleteFlipEvent(queue, handle) == 0, "flip event unsubscription failed");
    {
        std::lock_guard lock(cfg->mutex);
        check(cfg->flipEvents.empty(), "flip event unsubscription did not clear registration");
    }
    check(sceVideoOutDeleteFlipEvent(queue, handle) == VIDEO_OUT_ERROR_INVALID_EVENT, "duplicate flip event unsubscription did not return INVALID_EVENT");
    check(sceVideoOutDeleteFlipEvent(0, handle) == VIDEO_OUT_ERROR_INVALID_EVENT_QUEUE, "flip event unsubscription from queue 0 did not return INVALID_EVENT_QUEUE");
    check(sceVideoOutDeleteFlipEvent(queue, -1) == VIDEO_OUT_ERROR_INVALID_HANDLE, "flip event unsubscription on an invalid handle was accepted");
    constexpr int slotOccupied = static_cast<int>(0x80290010u);
    VideoOutBuffers again{storage.data(), nullptr, {nullptr, nullptr}};
    check(sceVideoOutRegisterBuffers2(handle, 0, 0, &again, 1, &attribute, 0, nullptr) == slotOccupied, "a registration over a registered set and its buffers did not fail with SLOT_OCCUPIED");
    {
        std::lock_guard lock(cfg->mutex);
        check(cfg->buffers[0].groupIndex == 0 && cfg->groups[0].occupied, "a refused registration released the registered set");
    }
    check(sceVideoOutUnregisterBuffers(handle, 0) == 0, "buffer unregistration failed");
    check(owner->GetTriggeredEvents(&event, 1) == 0, "VRR status event triggered without a VRR change");
    KernelEvent vrrStatus{};
    vrrStatus.ident = VideoOutEventIdent(VIDEO_OUT_EVENT_VRR_STATUS, handle);
    vrrStatus.filter = EVFILT_VIDEO_OUT;
    check(sceVideoOutGetEventId(&vrrStatus) == VIDEO_OUT_EVENT_VRR_STATUS, "VRR status event id rejected");
    check(sceVideoOutVrrPegToFixedRate(handle, 0, 0) == 0, "VRR peg on an open handle failed");
    check(sceVideoOutVrrUnpegFromFixedRate(handle) == 0, "VRR unpeg on an open handle failed");
    check(sceVideoOutDeleteVrrActiveStatusEvent(queue, handle) == 0, "VRR status unsubscription failed");
    {
        std::lock_guard lock(cfg->mutex);
        check(cfg->vrrStatusEvents.empty(), "VRR status unsubscription did not clear registration");
    }
    check(sceVideoOutDeleteVrrActiveStatusEvent(queue, handle) == VIDEO_OUT_ERROR_INVALID_EVENT, "duplicate VRR status unsubscription did not return INVALID_EVENT");
    check(sceVideoOutDeleteVrrActiveStatusEvent(0, handle) == VIDEO_OUT_ERROR_INVALID_EVENT_QUEUE, "VRR status unsubscription from queue 0 did not return INVALID_EVENT_QUEUE");
    check(sceVideoOutDeleteVrrActiveStatusEvent(queue, -1) == VIDEO_OUT_ERROR_INVALID_HANDLE, "VRR status unsubscription on an invalid handle was accepted");
    expectFailure([&] { sceVideoOutVrrPegToFixedRate(handle, 1, 0); });
    expectFailure([&] { sceVideoOutVrrPegToFixedRate(handle, 0, 1); });
    expectFailure([&] { sceVideoOutVrrPegToFixedRate(handle, 0x100000000ull, 0); });
    expectFailure([&] { sceVideoOutVrrPegToFixedRate(handle, 0, 0x100000000ull); });
    check(sceVideoOutVrrPegToFixedRate(-1, 0, 0) == VIDEO_OUT_ERROR_INVALID_HANDLE, "VRR peg on handle -1 was not refused");
    check(sceVideoOutVrrUnpegFromFixedRate(-1) == VIDEO_OUT_ERROR_INVALID_HANDLE, "VRR unpeg on handle -1 was not refused");
    sceVideoOutClose(handle);
    check(sceVideoOutVrrPegToFixedRate(handle, 0, 0) == VIDEO_OUT_ERROR_INVALID_HANDLE, "VRR peg on a closed handle was not refused");
    check(sceVideoOutVrrUnpegFromFixedRate(handle) == VIDEO_OUT_ERROR_INVALID_HANDLE, "VRR unpeg on a closed handle was not refused");
    check(sceVideoOutSetWindowModeMargins(handle, 0, 0) == VIDEO_OUT_ERROR_INVALID_HANDLE, "window mode margins on a closed handle were not refused");
    check(owner->GetTriggeredEvents(&event, 1) == 0, "closed port retained pending events");
    check(sceKernelDeleteEqueue(queue) == 0, "event queue deletion failed");
    LibcRunShutdown_nid_postfix();
}

void testPresentation() {
    const int handle = sceVideoOutOpen(255, 0, 0, nullptr);
    auto cfg = VideoOutDriver::Get().GetConfig(handle);
    std::vector<std::byte> allocation(6 * 65536 + 65535);
    const auto storage = alignedBuffer(allocation);
    fillBuffer(storage, 259, 137);
    VideoOutBuffers buffer{storage.data(), nullptr, {nullptr, nullptr}};
    VideoOutBufferAttribute2 attribute{};
    sceVideoOutSetBufferAttribute2(&attribute, 0x8000000000000000ull, 0, 259, 137, 0, 0, 0);
    auto invalid = attribute;
    invalid.dcc_control = 1;
    check(expectFailure([&] { sceVideoOutRegisterBuffers2(handle, 0, 0, &buffer, 1, &invalid, 0, nullptr); }).find("DCC") != std::string::npos, "DCC buffer was accepted");
    check(!cfg->groups[0].occupied, "rejected registration changed the buffer group");
    sceVideoOutRegisterBuffers2(handle, 0, 0, &buffer, 1, &attribute, 0, nullptr);
    sceVideoOutSetFlipRate(handle, 2);
    for (int index : {0, -2, -1, 0}) {
        uint64_t target;
        uint64_t previousVblank;
        {
            std::lock_guard lock(cfg->mutex);
            target = cfg->flipStatus.count + 1;
            previousVblank = cfg->lastFlipVblank;
        }
        const auto beforeSubmit = sceKernelReadTsc();
        sceVideoOutSubmitFlip(handle, index, 1, -123456789);
        const auto afterSubmit = sceKernelReadTsc();
        std::unique_lock lock(cfg->mutex);
        check(cfg->vblankCond.wait_for(lock, std::chrono::seconds(15), [&] { return (cfg->failure && cfg->flipStatus.flipPendingNum == 0) || cfg->flipStatus.count == target; }), "presentation did not complete");
        if (cfg->failure) std::rethrow_exception(cfg->failure);
        check(cfg->flipStatus.flipArg == -123456789 && cfg->flipStatus.currentBuffer == index && cfg->flipStatus.flipPendingNum == 0, "presentation status is wrong");
        check(cfg->vblankStatus.count >= previousVblank + 3, "flip rate did not wait for its interval");
        lock.unlock();
        checkFlipTimes(handle, beforeSubmit, afterSubmit);
        attribute.width = 65;
        attribute.height = 33;
        sceVideoOutSubmitChangeBufferAttribute2(handle, 0, &attribute, nullptr);
    }
    sceVideoOutUnregisterBuffers(handle, 0);
    sceVideoOutClose(handle);
    LibcRunShutdown_nid_postfix();
}

void testPadStatus() {
    const int mainHandle = sceVideoOutOpen(255, 0, 0, nullptr);
    auto mainCfg = VideoOutDriver::Get().GetConfig(mainHandle);
    std::vector<std::byte> mainAllocation(6 * 65536 + 65535);
    const auto mainStorage = alignedBuffer(mainAllocation);
    fillBuffer(mainStorage, 259, 137);
    VideoOutBuffers mainBuffer{mainStorage.data(), nullptr, {nullptr, nullptr}};
    VideoOutBufferAttribute2 attribute{};
    sceVideoOutSetBufferAttribute2(&attribute, 0x8000000000000000ull, 0, 259, 137, 0, 0, 0);
    check(sceVideoOutRegisterBuffers2(mainHandle, 0, 0, &mainBuffer, 1, &attribute, 0, nullptr) == 0, "main buffer registration failed");
    std::int64_t argument = 0;
    std::uint64_t presented = AgcDriver::VulkanDevice::PresentCounts().presents;
    const auto flipAndPresent = [&](const char* what) {
        ++argument;
        std::uint64_t target;
        {
            std::lock_guard lock(mainCfg->mutex);
            target = mainCfg->flipStatus.count + 1;
        }
        check(sceVideoOutSubmitFlip(mainHandle, 0, 1, argument) == 0, "the flip was not accepted");
        std::unique_lock lock(mainCfg->mutex);
        check(mainCfg->vblankCond.wait_for(lock, std::chrono::seconds(15), [&] { return (mainCfg->failure && mainCfg->flipStatus.flipPendingNum == 0) || mainCfg->flipStatus.count == target; }), "the flip did not complete");
        if (mainCfg->failure) std::rethrow_exception(mainCfg->failure);
        lock.unlock();
        const auto deadline = std::chrono::steady_clock::now() + std::chrono::seconds(5);
        while (AgcDriver::VulkanDevice::PresentCounts().presents == presented && std::chrono::steady_clock::now() < deadline) std::this_thread::sleep_for(std::chrono::milliseconds(10));
        const std::string reason = std::string("a flip was not presented ") + what;
        check(AgcDriver::VulkanDevice::PresentCounts().presents > presented, reason.c_str());
        presented = AgcDriver::VulkanDevice::PresentCounts().presents;
    };
    flipAndPresent("without the panel");
    check(!AgcDriver::PadStatusOverlayLines().has_value(), "the panel is shown before anything asked for it");
    AgcDriverPadStatusMouseMode_nid_postfix("F4", false);
    check(AgcDriver::PadStatusOverlayLines() == std::vector<std::string>{"MOUSE AS STICK OFF", "TOGGLE: F4"}, "the mouse mode notice did not reach the overlay");
    flipAndPresent("with a mouse mode notice");
    AgcDriverPadStatusMouseMode_nid_postfix(nullptr, false);
    AgcDriverPadStatusShow_nid_postfix();
    check(AgcDriver::PadStatusOverlayLines().has_value(), "a request does not show the panel");
    flipAndPresent("with the panel");
    AgcDriver::PerformanceOverlay::Toggle();
    flipAndPresent("with the panel and the performance overlay");
    AgcDriver::PerformanceOverlay::Toggle();
    flipAndPresent("with the panel and the detailed performance overlay");
    AgcDriver::PerformanceOverlay::Toggle();
    ImeKeyboardView keyboard;
    keyboard.rows = 1;
    keyboard.columns = 1;
    ImeKeyCell key;
    key.label = u"A";
    keyboard.keys.push_back(key);
    AgcDriverSetSystemOverlay_nid_postfix(&keyboard);
    AgcDriverPadStatusShow_nid_postfix();
    flipAndPresent("with the system keyboard over the panel");
    AgcDriverSetSystemOverlay_nid_postfix(nullptr);
    flipAndPresent("after the system keyboard closed");
    sceVideoOutUnregisterBuffers(mainHandle, 0);
    sceVideoOutClose(mainHandle);
    LibcRunShutdown_nid_postfix();
}

void testOverlay() {
    const int mainHandle = sceVideoOutOpen(255, 0, 0, nullptr);
    const int overlayHandle = sceVideoOutOpen(255, 1, 0, nullptr);
    check(mainHandle != overlayHandle, "the overlay bus shares the main port");
    auto mainCfg = VideoOutDriver::Get().GetConfig(mainHandle);
    auto overlayCfg = VideoOutDriver::Get().GetConfig(overlayHandle);
    std::vector<std::byte> mainAllocation(6 * 65536 + 65535);
    std::vector<std::byte> overlayAllocation(6 * 65536 + 65535);
    const auto mainStorage = alignedBuffer(mainAllocation);
    const auto overlayStorage = alignedBuffer(overlayAllocation);
    fillBuffer(mainStorage, 259, 137);
    fillBuffer(overlayStorage, 259, 137);
    VideoOutBuffers mainBuffer{mainStorage.data(), nullptr, {nullptr, nullptr}};
    VideoOutBuffers overlayBuffer{overlayStorage.data(), nullptr, {nullptr, nullptr}};
    VideoOutBufferAttribute2 attribute{};
    sceVideoOutSetBufferAttribute2(&attribute, 0x8000000000000000ull, 0, 259, 137, 0, 0, 0);
    check(sceVideoOutRegisterBuffers2(mainHandle, 0, 0, &mainBuffer, 1, &attribute, 0, nullptr) == 0, "main buffer registration failed");
    check(sceVideoOutRegisterBuffers2(overlayHandle, 0, 0, &overlayBuffer, 1, &attribute, 0, nullptr) == 0, "overlay buffer registration failed");
    const auto flip = [](int handle, const std::shared_ptr<VideoOutConfig>& cfg, std::int64_t argument, int index = 0) {
        std::uint64_t target;
        {
            std::lock_guard lock(cfg->mutex);
            target = cfg->flipStatus.count + 1;
        }
        check(sceVideoOutSubmitFlip(handle, index, 1, argument) == 0, "the flip was not accepted");
        std::unique_lock lock(cfg->mutex);
        check(cfg->vblankCond.wait_for(lock, std::chrono::seconds(15), [&] { return (cfg->failure && cfg->flipStatus.flipPendingNum == 0) || cfg->flipStatus.count == target; }), "the flip did not complete");
        if (cfg->failure) std::rethrow_exception(cfg->failure);
        check(cfg->flipStatus.flipArg == argument && cfg->flipStatus.currentBuffer == index && cfg->flipStatus.flipPendingNum == 0, "flip status is wrong");
    };
    const auto presentsAfter = [](std::uint64_t previous) {
        const auto deadline = std::chrono::steady_clock::now() + std::chrono::seconds(5);
        while (AgcDriver::VulkanDevice::PresentCounts().presents == previous && std::chrono::steady_clock::now() < deadline) std::this_thread::sleep_for(std::chrono::milliseconds(10));
        return AgcDriver::VulkanDevice::PresentCounts().presents;
    };
    const auto planes = [] { return AgcDriver::VulkanDevice::PresentCounts().planes; };
    const auto start = AgcDriver::VulkanDevice::PresentCounts().presents;
    const auto planesAtStart = planes();
    flip(mainHandle, mainCfg, 1);
    const auto afterMain = presentsAfter(start);
    check(afterMain > start, "a main-bus flip was not presented");
    check(planes() == planesAtStart, "a main-bus flip composited an overlay that never flipped");
    flip(overlayHandle, overlayCfg, 2);
    flip(overlayHandle, overlayCfg, 3);
    std::this_thread::sleep_for(std::chrono::milliseconds(500));
    check(AgcDriver::VulkanDevice::PresentCounts().presents == afterMain, "an overlay-bus flip replaced the main output");
    flip(mainHandle, mainCfg, 4);
    const auto afterOverlay = presentsAfter(afterMain);
    check(afterOverlay > afterMain, "a main-bus flip after overlay flips was not presented");
    check(planes() == planesAtStart + 1, "the overlay bus's displayed buffer was not composited over the main output");
    flip(overlayHandle, overlayCfg, 5, VIDEO_OUT_BUFFER_INDEX_BLACK);
    flip(mainHandle, mainCfg, 6);
    const auto afterBlack = presentsAfter(afterOverlay);
    check(afterBlack > afterOverlay && planes() == planesAtStart + 1, "an overlay flipped to black was composited");
    flip(overlayHandle, overlayCfg, 7);
    sceVideoOutUnregisterBuffers(overlayHandle, 0);
    flip(mainHandle, mainCfg, 8);
    const auto afterUnregister = presentsAfter(afterBlack);
    check(afterUnregister > afterBlack && planes() == planesAtStart + 1, "an unregistered overlay buffer was composited");
    check(sceVideoOutRegisterBuffers2(overlayHandle, 0, 0, &overlayBuffer, 1, &attribute, 0, nullptr) == 0, "overlay buffer re-registration failed");
    flip(mainHandle, mainCfg, 9);
    const auto afterReregister = presentsAfter(afterUnregister);
    check(afterReregister > afterUnregister && planes() == planesAtStart + 1, "a re-registered overlay buffer that never flipped was composited");
    flip(overlayHandle, overlayCfg, 10);
    flip(mainHandle, mainCfg, 11);
    const auto afterReflip = presentsAfter(afterReregister);
    check(afterReflip > afterReregister && planes() == planesAtStart + 2, "a re-registered overlay buffer was not composited after its flip");
    sceVideoOutClose(overlayHandle);
    flip(mainHandle, mainCfg, 12);
    check(presentsAfter(afterReflip) > afterReflip && planes() == planesAtStart + 2, "a closed overlay port was composited");
    sceVideoOutUnregisterBuffers(mainHandle, 0);
    sceVideoOutClose(mainHandle);
    LibcRunShutdown_nid_postfix();
}

void testUnavailable() {
    check(sceVideoOutVrrPegToFixedRate(-1, 0, 0) == VIDEO_OUT_ERROR_INVALID_HANDLE, "VRR peg on handle -1 needs a display");
    check(sceVideoOutVrrUnpegFromFixedRate(-1) == VIDEO_OUT_ERROR_INVALID_HANDLE, "VRR unpeg on handle -1 needs a display");
    const auto message = expectFailure([] { sceVideoOutOpen(255, 0, 0, nullptr); });
    check(expectFailure([] { sceVideoOutOpen(255, 0, 0, nullptr); }) == message, "a second open lost the presentation failure");
    std::printf("presentation unavailable: %s\n", message.c_str());
    LibcRunShutdown_nid_postfix();
}

void testCompressedPresentation() {
    const int handle = sceVideoOutOpen(255, 0, 0, nullptr);
    auto cfg = VideoOutDriver::Get().GetConfig(handle);
    std::vector<std::byte> allocation(6 * 65536 + 65535);
    const auto storage = alignedBuffer(allocation);
    fillBuffer(storage, 259, 137);
    std::vector<std::uint8_t> keys(4096);
    VideoOutBuffers buffer{storage.data(), keys.data(), {nullptr, nullptr}};
    VideoOutBufferAttribute2 attribute{};
    sceVideoOutSetBufferAttribute2(&attribute, 0x8000000000000000ull, 0, 259, 137, 0, 0x208, 0xff102030);
    sceVideoOutRegisterBuffers2(handle, 0, 0, &buffer, 1, &attribute, VIDEO_OUT_BUFFER_ATTRIBUTE_CATEGORY_COMPRESSED, nullptr);
    int64_t argument = 2000;
    for (std::uint8_t key : {0x00, 0xff, 0x20, 0xc0}) {
        std::fill(keys.begin(), keys.end(), key);
        uint64_t target;
        {
            std::lock_guard lock(cfg->mutex);
            target = cfg->flipStatus.count + 1;
        }
        sceVideoOutSubmitFlip(handle, 0, 1, ++argument);
        std::unique_lock lock(cfg->mutex);
        check(cfg->vblankCond.wait_for(lock, std::chrono::seconds(15), [&] { return cfg->failure || cfg->flipStatus.count == target; }), "DCC presentation did not complete");
        if (cfg->failure) std::rethrow_exception(cfg->failure);
        check(cfg->flipStatus.flipArg == argument && cfg->flipStatus.flipPendingNum == 0, "DCC flip status is wrong");
    }
    sceVideoOutUnregisterBuffers(handle, 0);
    sceVideoOutClose(handle);
    LibcRunShutdown_nid_postfix();
}

// Flips of two buffers submitted without waiting for each other: every one completes in order
// (presentations trail on the GPU, APS5_FLIP_INFLIGHT), and the shutdown retires the ones in flight.
void testBackToBack() {
    const int handle = sceVideoOutOpen(255, 0, 0, nullptr);
    auto cfg = VideoOutDriver::Get().GetConfig(handle);
    std::array<std::vector<std::byte>, 2> allocations{std::vector<std::byte>(6 * 65536 + 65535), std::vector<std::byte>(6 * 65536 + 65535)};
    std::array<VideoOutBuffers, 2> buffers{};
    for (std::size_t i = 0; i < buffers.size(); ++i) {
        const auto storage = alignedBuffer(allocations[i]);
        fillBuffer(storage, 259, 137);
        buffers[i] = {storage.data(), nullptr, {nullptr, nullptr}};
    }
    VideoOutBufferAttribute2 attribute{};
    sceVideoOutSetBufferAttribute2(&attribute, 0x8000000000000000ull, 0, 259, 137, 0, 0, 0);
    sceVideoOutRegisterBuffers2(handle, 0, 0, buffers.data(), 2, &attribute, 0, nullptr);
    int64_t argument = 1000;
    for (int index : {0, 1, 0, 1}) sceVideoOutSubmitFlip(handle, index, 1, ++argument);
    std::unique_lock lock(cfg->mutex);
    check(cfg->vblankCond.wait_for(lock, std::chrono::seconds(15), [&] { return cfg->failure || cfg->flipStatus.count == 4; }), "back-to-back presentations did not complete");
    if (cfg->failure) std::rethrow_exception(cfg->failure);
    check(cfg->flipStatus.flipPendingNum == 0 && cfg->bufferPending[0] == 0 && cfg->bufferPending[1] == 0, "back-to-back flips left pending counts");
    check(cfg->flipStatus.flipArg == argument && cfg->flipStatus.currentBuffer == 1, "back-to-back flip status is wrong");
    lock.unlock();
    sceVideoOutUnregisterBuffers(handle, 0);
    sceVideoOutClose(handle);
    LibcRunShutdown_nid_postfix();
}

void testFrameLimit() {
    const char* limit = std::getenv("ANYPS5_FPS_LIMIT");
    check(limit != nullptr && std::string(limit) == "20", "the frame limit test runs with ANYPS5_FPS_LIMIT=20");
    const int handle = sceVideoOutOpen(255, 0, 0, nullptr);
    auto cfg = VideoOutDriver::Get().GetConfig(handle);
    std::array<std::vector<std::byte>, 2> allocations{std::vector<std::byte>(6 * 65536 + 65535), std::vector<std::byte>(6 * 65536 + 65535)};
    std::array<VideoOutBuffers, 2> buffers{};
    for (std::size_t i = 0; i < buffers.size(); ++i) {
        const auto storage = alignedBuffer(allocations[i]);
        fillBuffer(storage, 259, 137);
        buffers[i] = {storage.data(), nullptr, {nullptr, nullptr}};
    }
    VideoOutBufferAttribute2 attribute{};
    sceVideoOutSetBufferAttribute2(&attribute, 0x8000000000000000ull, 0, 259, 137, 0, 0, 0);
    sceVideoOutRegisterBuffers2(handle, 0, 0, buffers.data(), 2, &attribute, 0, nullptr);
    constexpr int flips = 6;
    int64_t argument = 1000;
    const auto begin = std::chrono::steady_clock::now();
    for (int index = 0; index < flips; ++index) sceVideoOutSubmitFlip(handle, index % 2, 1, ++argument);
    std::unique_lock lock(cfg->mutex);
    check(cfg->vblankCond.wait_for(lock, std::chrono::seconds(15), [&] { return cfg->failure || cfg->flipStatus.count == flips; }), "the limited presentations did not complete");
    if (cfg->failure) std::rethrow_exception(cfg->failure);
    const auto elapsed = std::chrono::steady_clock::now() - begin;
    lock.unlock();
    check(elapsed >= std::chrono::milliseconds(245), "six flips under ANYPS5_FPS_LIMIT=20 completed in under five periods of 50 ms");
    sceVideoOutUnregisterBuffers(handle, 0);
    sceVideoOutClose(handle);
    LibcRunShutdown_nid_postfix();
}

unsigned displayWindowId() {
    for (unsigned id = 1; id < 64; ++id) {
        if (SDL_GetWindowFromID(id) != nullptr) return id;
    }
    throw std::runtime_error("the display window was not found");
}

void pushKey(unsigned windowId, SDL_Scancode key) {
    SDL_Event event{};
    event.type = SDL_KEYDOWN;
    event.key.windowID = windowId;
    event.key.keysym.scancode = key;
    check(SDL_PushEvent(&event) == 1, "the key event was not queued");
}

bool waitForAudioPause(bool paused) {
    for (int i = 0; i < 500; ++i) {
        if (AudioOutHostPaused_nid_no_patch() == paused) return true;
        std::this_thread::sleep_for(std::chrono::milliseconds(10));
    }
    return false;
}

void testHostPause() {
    const int handle = sceVideoOutOpen(255, 0, 0, nullptr);
    auto cfg = VideoOutDriver::Get().GetConfig(handle);
    std::vector<std::byte> allocation(6 * 65536 + 65535);
    const auto storage = alignedBuffer(allocation);
    fillBuffer(storage, 259, 137);
    VideoOutBuffers buffer{storage.data(), nullptr, {nullptr, nullptr}};
    VideoOutBufferAttribute2 attribute{};
    sceVideoOutSetBufferAttribute2(&attribute, 0x8000000000000000ull, 0, 259, 137, 0, 0, 0);
    sceVideoOutRegisterBuffers2(handle, 0, 0, &buffer, 1, &attribute, 0, nullptr);
    const auto flipCount = [&] {
        std::lock_guard lock(cfg->mutex);
        return cfg->flipStatus.count;
    };
    const auto waitForCount = [&](std::uint64_t target) {
        std::unique_lock lock(cfg->mutex);
        const bool reached = cfg->vblankCond.wait_for(lock, std::chrono::seconds(15), [&] { return cfg->failure || cfg->flipStatus.count == target; });
        if (cfg->failure) std::rethrow_exception(cfg->failure);
        return reached;
    };
    check(sceVideoOutSubmitFlip(handle, 0, 1, 1) == 0, "the first flip was refused");
    check(waitForCount(1), "the first flip did not present");
    const unsigned windowId = displayWindowId();
    check(!AudioOutHostPaused_nid_no_patch(), "the audio is paused before any key");

    pushKey(windowId, SDL_SCANCODE_F7);
    std::this_thread::sleep_for(std::chrono::milliseconds(200));
    check(!AudioOutHostPaused_nid_no_patch(), "a key other than the pause key paused the audio");
    check(sceVideoOutSubmitFlip(handle, 0, 1, 2) == 0 && waitForCount(2), "a flip did not present after an unrelated key");

    pushKey(windowId, SDL_SCANCODE_F9);
    check(waitForAudioPause(true), "the pause key did not pause the audio");
    const auto held = flipCount();
    std::uint64_t submitted = 0;
    for (int i = 0; i < static_cast<int>(VIDEO_OUT_FLIP_QUEUE_CAPACITY); ++i) {
        check(sceVideoOutSubmitFlip(handle, 0, 1, 100 + i) == 0, "a flip within the queue capacity was refused during the pause");
        ++submitted;
    }
    check(submitted == VIDEO_OUT_FLIP_QUEUE_CAPACITY, "the flip queue did not fill to its capacity during the pause");
    std::this_thread::sleep_for(std::chrono::milliseconds(500));
    check(flipCount() == held, "a flip presented during the pause");
    {
        std::lock_guard lock(cfg->mutex);
        check(cfg->flipStatus.flipPendingNum == static_cast<int>(submitted), "the queued flips are not all pending during the pause");
    }
    std::atomic<int> waitingResult{-1};
    std::thread waiting([&] { waitingResult.store(sceVideoOutSubmitFlip(handle, 0, 1, 100 + static_cast<int>(submitted))); });
    std::this_thread::sleep_for(std::chrono::milliseconds(500));
    check(waitingResult.load() == -1, "a flip past the queue capacity returned during the pause");

    pushKey(windowId, SDL_SCANCODE_F9);
    check(waitForAudioPause(false), "the pause key did not resume the audio");
    waiting.join();
    check(waitingResult.load() == 0, "the flip that waited for room during the pause was refused after the resume");
    ++submitted;
    check(waitForCount(held + submitted), "the queued flips did not present after the resume");
    {
        std::lock_guard lock(cfg->mutex);
        check(cfg->flipStatus.flipPendingNum == 0 && cfg->flipStatus.flipArg == static_cast<std::int64_t>(100 + submitted - 1), "the resumed flips left the wrong status");
    }
    check(sceVideoOutSubmitFlip(handle, 0, 1, 3) == 0 && waitForCount(held + submitted + 1), "a flip did not present after the resume");
    sceVideoOutUnregisterBuffers(handle, 0);
    sceVideoOutClose(handle);
    LibcRunShutdown_nid_postfix();
}

void testFlipBacklog() {
    const char* limit = std::getenv("ANYPS5_FPS_LIMIT");
    check(limit != nullptr && std::string(limit) == "20", "the flip backlog test runs with ANYPS5_FPS_LIMIT=20");
    const int handle = sceVideoOutOpen(255, 0, 0, nullptr);
    auto cfg = VideoOutDriver::Get().GetConfig(handle);
    std::array<std::vector<std::byte>, 2> allocations{std::vector<std::byte>(6 * 65536 + 65535), std::vector<std::byte>(6 * 65536 + 65535)};
    std::array<VideoOutBuffers, 2> buffers{};
    for (std::size_t i = 0; i < buffers.size(); ++i) {
        const auto storage = alignedBuffer(allocations[i]);
        fillBuffer(storage, 259, 137);
        buffers[i] = {storage.data(), nullptr, {nullptr, nullptr}};
    }
    VideoOutBufferAttribute2 attribute{};
    sceVideoOutSetBufferAttribute2(&attribute, 0x8000000000000000ull, 0, 259, 137, 0, 0, 0);
    sceVideoOutRegisterBuffers2(handle, 0, 0, buffers.data(), 2, &attribute, 0, nullptr);
    constexpr int frames = 180;
    for (int frame = 0; frame < frames; ++frame) {
        const int result = sceVideoOutSubmitFlip(handle, frame % 2, 1, frame);
        check(result == 0, ("flip " + std::to_string(frame) + " returned " + std::to_string(result)).c_str());
        check(sceVideoOutWaitVblank(handle) == 0, "vblank failed");
    }
    {
        std::unique_lock lock(cfg->mutex);
        check(cfg->vblankCond.wait_for(lock, std::chrono::seconds(15), [&] { return cfg->failure || cfg->flipStatus.count == frames; }), "the backlog presentations did not complete");
        if (cfg->failure) std::rethrow_exception(cfg->failure);
    }
    sceVideoOutUnregisterBuffers(handle, 0);
    sceVideoOutClose(handle);
    LibcRunShutdown_nid_postfix();
}

std::uint32_t busyLoopResult(std::uint32_t iterations) {
    std::uint32_t value = 1;
    for (std::uint32_t i = 0; i < iterations; ++i) value = value * value + 1u;
    return value;
}

struct BusyLoop {
    volatile std::uint32_t* result;
    volatile std::uint32_t* label;
    std::vector<std::uint32_t> commands;
};

constexpr std::uint32_t busyLoopTotalIterations = 100000000u;
constexpr std::uint32_t busyLoopDispatchCount = 100u;
constexpr std::uint32_t busyLoopIterationsPerDispatch = busyLoopTotalIterations / busyLoopDispatchCount;
static_assert(busyLoopTotalIterations % busyLoopDispatchCount == 0);

BusyLoop prepareBusyLoop(std::uint32_t iterations, std::uint32_t dispatchCount = 1u) {
    alignas(256) static const std::array<std::uint32_t, 12> code{
        0xbe850380, 0x7e040281, 0xd5690002, 0x00020502, 0x4a040481, 0x80058105,
        0xbf070405, 0xbf85fffa, 0x7e020280, 0xe0701000, 0x80000201, 0xbf810000};
    static Shader shader{};
    shader.file_header = 0x34333231;
    shader.version = 0x18;
    shader.header_size = sizeof(Shader);
    shader.shader_size = sizeof(code);
    shader.code = code.data();
    AgcDriverRegisterShader_nid_postfix(&shader);
    std::int64_t physical = 0;
    void* mapped = nullptr;
    check(sceKernelAllocateDirectMemory(0, 0x7fffffffffll, 65536, 65536, 0, &physical) == 0, "direct memory allocation failed");
    check(sceKernelMapDirectMemory(&mapped, 65536, 0x33, 0, physical, 65536) == 0, "direct memory mapping failed");
    auto* result = &static_cast<volatile std::uint32_t*>(mapped)[0];
    auto* label = &static_cast<volatile std::uint32_t*>(mapped)[64];
    *result = 0;
    *label = 0;
    const auto program = reinterpret_cast<std::uintptr_t>(code.data());
    const auto output = reinterpret_cast<std::uintptr_t>(result);
    const auto target = reinterpret_cast<std::uintptr_t>(label);
    std::vector<std::uint32_t> commands{
        0xc0027600, 0x20c, static_cast<std::uint32_t>(program >> 8u), static_cast<std::uint32_t>(program >> 40u),
        0xc0017600, 0x213, 5u << 1u,
        0xc0037600, 0x207, 32, 1, 1,
        0xc0057600, 0x240, static_cast<std::uint32_t>(output), static_cast<std::uint32_t>(output >> 32u) & 0xffffu, 4, 0x31016fac, iterations,
    };
    for (std::uint32_t dispatch = 0; dispatch < dispatchCount; ++dispatch) {
        commands.insert(commands.end(), {0xc0031500, 1, 1, 1, 0x8041});
    }
    commands.insert(commands.end(), {0xc0064900, 0x514, 1u << 29u, static_cast<std::uint32_t>(target), static_cast<std::uint32_t>(target >> 32u), 1, 0, 0});
    return {result, label, std::move(commands)};
}

std::jthread holdPresenter(std::chrono::milliseconds time) {
    std::promise<void> held;
    auto holding = held.get_future();
    std::jthread holder([time, held = std::move(held)](std::stop_token stop) mutable {
        std::lock_guard lock(AgcDriver::GuestMemory::GpuMutex());
        held.set_value();
        std::mutex mutex;
        std::unique_lock waiting(mutex);
        std::condition_variable_any().wait_for(waiting, stop, time, [] { return false; });
    });
    holding.wait();
    return holder;
}

void finishBlankFlip(int handle, VideoOutConfig& cfg) {
    check(sceVideoOutSubmitFlip(handle, VIDEO_OUT_BUFFER_INDEX_BLANK, 1, 0) == 0, "the blank flip was not accepted");
    {
        std::unique_lock lock(cfg.mutex);
        check(cfg.vblankCond.wait_for(lock, std::chrono::seconds(15), [&] { return cfg.failure || cfg.flipStatus.count == 1; }), "the blank flip did not complete");
        if (cfg.failure) std::rethrow_exception(cfg.failure);
    }
    AgcDriverWaitIdle_nid_postfix();
}

std::array<std::uint32_t*, 2> registerLinearBuffers(int handle, std::array<std::vector<std::uint32_t>, 2>& allocations, std::uint32_t width, std::uint32_t height) {
    constexpr std::size_t alignmentWords = 16384;
    std::array<std::uint32_t*, 2> pictures{};
    std::array<VideoOutBuffers, 2> buffers{};
    for (std::size_t i = 0; i < buffers.size(); ++i) {
        allocations[i].resize(static_cast<std::size_t>(width) * height + alignmentWords);
        pictures[i] = reinterpret_cast<std::uint32_t*>((reinterpret_cast<std::uintptr_t>(allocations[i].data()) + 65535u) & ~std::uintptr_t{65535u});
        buffers[i] = {pictures[i], nullptr, {nullptr, nullptr}};
    }
    VideoOutBufferAttribute2 attribute{};
    sceVideoOutSetBufferAttribute2(&attribute, 0x8000000022000000ull, 1, width, height, 0, 0, 0);
    check(sceVideoOutRegisterBuffers2(handle, 0, 0, buffers.data(), 2, &attribute, 0, nullptr) == 0, "the linear buffers were not registered");
    return pictures;
}

void testLinearVblankPacing() {
    constexpr std::uint32_t width = 1920;
    constexpr std::uint32_t height = 1080;
    constexpr std::size_t words = static_cast<std::size_t>(width) * height;
    constexpr std::size_t bitmapHeaderBytes = 54;
    constexpr std::uint32_t greyStep = 0x0a0a0a;
    constexpr int frames = 24;
    constexpr int heldFrame = 6;
    const char* dumps = std::getenv("APS5_DUMP_FRAMES");
    check(dumps != nullptr && std::string(dumps) == std::to_string(frames), "the linear pacing test runs with APS5_DUMP_FRAMES=24");
    const int handle = sceVideoOutOpen(255, 0, 0, nullptr);
    auto cfg = VideoOutDriver::Get().GetConfig(handle);
    std::array<std::vector<std::uint32_t>, 2> allocations;
    const auto pictures = registerLinearBuffers(handle, allocations, width, height);
    finishBlankFlip(handle, *cfg);
    std::jthread holder;
    std::vector<int> presentedFrames;
    std::string late;
    auto counted = AgcDriver::VulkanDevice::PresentCounts();
    const auto newlyRead = [&counted] {
        const auto previous = std::exchange(counted, AgcDriver::VulkanDevice::PresentCounts());
        const auto presented = counted.presents - previous.presents;
        return std::pair{presented, presented + counted.acquireDrops - previous.acquireDrops};
    };
    for (int frame = 0; frame < frames; ++frame) {
        if (frame == heldFrame) holder = holdPresenter(std::chrono::milliseconds(120));
        std::fill_n(pictures[frame % 2], words, 0xff000000u | (static_cast<std::uint32_t>(frame + 1) * greyStep));
        check(sceVideoOutSubmitFlip(handle, frame % 2, 1, frame) == 0, "the flip was not accepted");
        check(sceVideoOutWaitVblank(handle) == 0, "the vblank wait failed");
        const auto [presented, read] = newlyRead();
        if (read > 1) late += " " + std::to_string(frame);
        if (presented != 0) presentedFrames.push_back(frame);
    }
    holder.join();
    {
        std::unique_lock lock(cfg->mutex);
        check(cfg->vblankCond.wait_for(lock, std::chrono::seconds(15), [&] { return cfg->failure || cfg->flipStatus.count == frames + 1; }), "the linear presentations did not complete");
        if (cfg->failure) std::rethrow_exception(cfg->failure);
    }
    if (newlyRead().second != 0) late += " " + std::to_string(frames);
    sceVideoOutUnregisterBuffers(handle, 0);
    sceVideoOutClose(handle);
    LibcRunShutdown_nid_postfix();
    std::vector<int> pictureFrames;
    for (;;) {
        char name[32];
        std::snprintf(name, sizeof(name), "frame_%03d.bmp", static_cast<int>(pictureFrames.size()));
        std::ifstream file(name, std::ios::binary);
        const std::vector<char> bytes{std::istreambuf_iterator<char>(file), std::istreambuf_iterator<char>()};
        if (bytes.size() <= bitmapHeaderBytes) break;
        std::vector<std::uint32_t> pixels((bytes.size() - bitmapHeaderBytes) / sizeof(std::uint32_t));
        std::memcpy(pixels.data(), bytes.data() + bitmapHeaderBytes, pixels.size() * sizeof(std::uint32_t));
        const auto colour = pixels.front() & 0xffffffu;
        const bool single = std::ranges::all_of(pixels, [colour](std::uint32_t pixel) { return (pixel & 0xffffffu) == colour; });
        pictureFrames.push_back(single && colour % greyStep == 0 ? static_cast<int>(colour / greyStep) - 1 : -1);
    }
    check(late.empty(), ("flips were still unread when their vblank wait returned, read by frame" + late).c_str());
    check(pictureFrames.size() == presentedFrames.size() && pictureFrames.size() > heldFrame, (std::to_string(pictureFrames.size()) + " pictures were dumped for " + std::to_string(presentedFrames.size()) + " presented flips").c_str());
    std::string wrong;
    for (std::size_t picture = 0; picture < pictureFrames.size(); ++picture) {
        if (pictureFrames[picture] != presentedFrames[picture]) wrong += " " + std::to_string(presentedFrames[picture]) + ":" + std::to_string(pictureFrames[picture]);
    }
    check(wrong.empty(), ("pictures were read after the title drew over their buffers, flip:frame" + wrong).c_str());
}

void testLinearOverlayWait() {
    constexpr int frames = 24;
    constexpr int heldFrame = 6;
    constexpr int blankFrame = 12;
    const int mainHandle = sceVideoOutOpen(255, 0, 0, nullptr);
    const int overlayHandle = sceVideoOutOpen(255, 1, 0, nullptr);
    auto mainCfg = VideoOutDriver::Get().GetConfig(mainHandle);
    auto overlayCfg = VideoOutDriver::Get().GetConfig(overlayHandle);
    std::array<std::vector<std::uint32_t>, 2> allocations;
    registerLinearBuffers(overlayHandle, allocations, 1280, 720);
    finishBlankFlip(mainHandle, *mainCfg);
    finishBlankFlip(overlayHandle, *overlayCfg);
    std::jthread holder;
    std::string early;
    for (int frame = 0; frame < frames; ++frame) {
        const int index = frame == blankFrame ? VIDEO_OUT_BUFFER_INDEX_BLANK : frame % 2;
        if (frame == heldFrame || frame == blankFrame) {
            holder = holdPresenter(std::chrono::milliseconds(120));
            check(sceVideoOutSubmitFlip(mainHandle, VIDEO_OUT_BUFFER_INDEX_BLANK, 1, 0) == 0, "the main flip was not accepted");
        }
        check(sceVideoOutSubmitFlip(overlayHandle, index, 1, frame) == 0, "the overlay flip was not accepted");
        check(sceVideoOutWaitVblank(overlayHandle) == 0, "the vblank wait failed");
        std::lock_guard lock(overlayCfg->mutex);
        if (overlayCfg->flipStatus.currentBuffer != index) early += " " + std::to_string(frame);
    }
    holder.join();
    sceVideoOutUnregisterBuffers(overlayHandle, 0);
    sceVideoOutClose(overlayHandle);
    sceVideoOutClose(mainHandle);
    LibcRunShutdown_nid_postfix();
    check(early.empty(), ("the vblank wait returned while the overlay still showed the previous buffer, at frame" + early).c_str());
}

void testLinearWaitAfterThreadEnd() {
    const int handle = sceVideoOutOpen(255, 0, 0, nullptr);
    auto cfg = VideoOutDriver::Get().GetConfig(handle);
    std::array<std::vector<std::uint32_t>, 2> allocations;
    registerLinearBuffers(handle, allocations, 1280, 720);
    finishBlankFlip(handle, *cfg);
    auto holder = holdPresenter(std::chrono::seconds(10));
    constexpr int attempts = 20;
    bool accepted = false;
    std::thread::id ended;
    std::thread([&] {
        ended = std::this_thread::get_id();
        accepted = sceVideoOutSubmitFlip(handle, 0, 1, 0) == 0;
    }).join();
    std::atomic<bool> sameId = false;
    bool returned = true;
    bool waited = true;
    for (int attempt = 0; attempt < attempts && returned && !sameId; ++attempt) {
        auto waiting = std::async(std::launch::async, [&] {
            sameId = std::this_thread::get_id() == ended;
            return sceVideoOutWaitVblank(handle) == 0;
        });
        returned = waiting.wait_for(std::chrono::seconds(5)) == std::future_status::ready;
        if (!returned) holder.request_stop();
        waited = waiting.get() && waited;
    }
    holder.request_stop();
    holder.join();
    {
        std::unique_lock lock(cfg->mutex);
        check(cfg->vblankCond.wait_for(lock, std::chrono::seconds(15), [&] { return cfg->failure || cfg->flipStatus.flipPendingNum == 0; }), "the flip did not complete");
        if (cfg->failure) std::rethrow_exception(cfg->failure);
    }
    sceVideoOutUnregisterBuffers(handle, 0);
    sceVideoOutClose(handle);
    LibcRunShutdown_nid_postfix();
    check(accepted && waited, "the flip or the vblank wait was refused");
    check(returned, "a vblank wait was held by the flip of a thread that had ended");
#ifdef __linux__
    check(sameId, "no later thread got the id of the thread that had ended");
#endif
}

void testLinearWaitBesideFlips() {
    const char* limit = std::getenv("ANYPS5_FPS_LIMIT");
    check(limit != nullptr && std::string(limit) == "20", "the linear wait test runs with ANYPS5_FPS_LIMIT=20");
    constexpr std::int32_t backlog = 4;
    constexpr int waits = 10;
    const int handle = sceVideoOutOpen(255, 0, 0, nullptr);
    auto cfg = VideoOutDriver::Get().GetConfig(handle);
    std::array<std::vector<std::uint32_t>, 2> allocations;
    registerLinearBuffers(handle, allocations, 1280, 720);
    std::atomic<int> refused = 0;
    std::jthread flipping([&](std::stop_token stop) {
        for (int frame = 0; !stop.stop_requested(); ++frame) {
            if (sceVideoOutSubmitFlip(handle, frame % 2, 1, frame) != 0) ++refused;
        }
    });
    {
        std::unique_lock lock(cfg->mutex);
        check(cfg->vblankCond.wait_for(lock, std::chrono::seconds(10), [&] { return cfg->failure || (cfg->flipStatus.count != 0 && cfg->flipStatus.flipPendingNum >= backlog); }), "the flips did not pile up");
        if (cfg->failure) std::rethrow_exception(cfg->failure);
    }
    auto waiting = std::async(std::launch::async, [handle] {
        int failed = 0;
        for (int i = 0; i < waits; ++i) failed += sceVideoOutWaitVblank(handle) != 0;
        return failed;
    });
    const bool returned = waiting.wait_for(std::chrono::seconds(2)) == std::future_status::ready;
    flipping.request_stop();
    flipping.join();
    const int failed = waiting.get();
    {
        std::unique_lock lock(cfg->mutex);
        check(cfg->vblankCond.wait_for(lock, std::chrono::seconds(10), [&] { return cfg->failure || cfg->flipStatus.flipPendingNum == 0; }), "the piled up flips did not complete");
        if (cfg->failure) std::rethrow_exception(cfg->failure);
    }
    sceVideoOutUnregisterBuffers(handle, 0);
    sceVideoOutClose(handle);
    LibcRunShutdown_nid_postfix();
    check(refused == 0 && failed == 0, "a flip or a vblank wait was refused");
    check(returned, "ten vblank waits did not return within two seconds while another thread flipped");
}

void testVblankPacedBacklog() {
    const int handle = sceVideoOutOpen(255, 0, 0, nullptr);
    auto cfg = VideoOutDriver::Get().GetConfig(handle);
    std::array<std::vector<std::byte>, 2> allocations{std::vector<std::byte>(6 * 65536 + 65535), std::vector<std::byte>(6 * 65536 + 65535)};
    std::array<VideoOutBuffers, 2> buffers{};
    for (std::size_t i = 0; i < buffers.size(); ++i) {
        const auto storage = alignedBuffer(allocations[i]);
        fillBuffer(storage, 259, 137);
        buffers[i] = {storage.data(), nullptr, {nullptr, nullptr}};
    }
    VideoOutBufferAttribute2 attribute{};
    sceVideoOutSetBufferAttribute2(&attribute, 0x8000000000000000ull, 0, 259, 137, 0, 0, 0);
    sceVideoOutRegisterBuffers2(handle, 0, 0, buffers.data(), 2, &attribute, 0, nullptr);
    constexpr int frames = 60;
    constexpr int heldFrame = 6;
    std::jthread holder;
    int least = frames;
    for (int frame = 0; frame < frames; ++frame) {
        if (frame == heldFrame) holder = holdPresenter(std::chrono::milliseconds(120));
        check(sceVideoOutSubmitFlip(handle, frame % 2, 1, frame) == 0, "the flip was not accepted");
        check(sceVideoOutWaitVblank(handle) == 0, "the vblank wait failed");
        if (frame < frames / 2) continue;
        std::lock_guard lock(cfg->mutex);
        least = std::min(least, static_cast<int>(cfg->flipStatus.flipPendingNum));
    }
    holder.join();
    {
        std::unique_lock lock(cfg->mutex);
        check(cfg->vblankCond.wait_for(lock, std::chrono::seconds(15), [&] { return cfg->failure || cfg->flipStatus.count == frames; }), "the paced presentations did not complete");
        if (cfg->failure) std::rethrow_exception(cfg->failure);
    }
    sceVideoOutUnregisterBuffers(handle, 0);
    sceVideoOutClose(handle);
    LibcRunShutdown_nid_postfix();
    check(least <= 1, ("one stall of the presenter left " + std::to_string(least) + " flips pending for good").c_str());
}

void testQueuedFlipInterval() {
    const int handle = sceVideoOutOpen(255, 0, 0, nullptr);
    auto cfg = VideoOutDriver::Get().GetConfig(handle);
    std::vector<std::byte> allocation(6 * 65536 + 65535);
    const auto storage = alignedBuffer(allocation);
    fillBuffer(storage, 259, 137);
    VideoOutBuffers buffer{storage.data(), nullptr, {nullptr, nullptr}};
    VideoOutBufferAttribute2 attribute{};
    sceVideoOutSetBufferAttribute2(&attribute, 0x8000000000000000ull, 0, 259, 137, 0, 0, 0);
    sceVideoOutRegisterBuffers2(handle, 0, 0, &buffer, 1, &attribute, 0, nullptr);
    check(sceVideoOutSetFlipRate(handle, 2) == 0, "flip rate was not applied");
    constexpr std::uint64_t interval = 3;
    constexpr std::uint64_t queuedFlips = 4;
    const auto submit = [&] { check(sceVideoOutSubmitFlip(handle, 0, 1, 0) == 0, "the flip was not accepted"); };
    const auto vblankWhenShown = [&](std::uint64_t flips) {
        std::unique_lock lock(cfg->mutex);
        check(cfg->vblankCond.wait_for(lock, std::chrono::seconds(15), [&] { return cfg->failure || cfg->flipStatus.count == flips; }), "the flip did not complete");
        if (cfg->failure) std::rethrow_exception(cfg->failure);
        return cfg->vblankStatus.count;
    };
    submit();
    const auto started = vblankWhenShown(1);
    std::uint64_t earliest;
    {
        std::lock_guard lock(cfg->mutex);
        earliest = std::max(cfg->lastFlipVblank + queuedFlips * interval, started + (queuedFlips - 1) * interval);
    }
    for (std::uint64_t flip = 1; flip < queuedFlips; ++flip) submit();
    vblankWhenShown(2);
    submit();
    const auto shown = vblankWhenShown(1 + queuedFlips);
    sceVideoOutUnregisterBuffers(handle, 0);
    sceVideoOutClose(handle);
    LibcRunShutdown_nid_postfix();
    check(shown >= earliest, "a flip that was submitted behind queued ones was shown before its interval");
}

void testReleaseVblank() {
    const int handle = sceVideoOutOpen(255, 0, 0, nullptr);
    auto cfg = VideoOutDriver::Get().GetConfig(handle);
    std::vector<std::byte> allocation(6 * 65536 + 65535);
    const auto storage = alignedBuffer(allocation);
    fillBuffer(storage, 259, 137);
    VideoOutBuffers buffer{storage.data(), nullptr, {nullptr, nullptr}};
    VideoOutBufferAttribute2 attribute{};
    sceVideoOutSetBufferAttribute2(&attribute, 0x8000000000000000ull, 0, 259, 137, 0, 0, 0);
    sceVideoOutRegisterBuffers2(handle, 0, 0, &buffer, 1, &attribute, 0, nullptr);
    check(sceVideoOutSetFlipRate(handle, 2) == 0, "flip rate was not applied");
    auto busy = prepareBusyLoop(busyLoopIterationsPerDispatch, busyLoopDispatchCount);
    Packet packet{busy.commands.data(), static_cast<std::uint32_t>(busy.commands.size()), 0, {}};
    check(sceAgcDriverSubmitDcb(&packet) == 0, "the GPU work was not accepted");
    sceVideoOutSubmitFlip(handle, 0, 1, 1);
    {
        std::unique_lock lock(cfg->mutex);
        const bool done = cfg->vblankCond.wait_for(lock, std::chrono::seconds(15), [&] { return cfg->failure || cfg->flipStatus.count == 1; });
        if (cfg->failure) std::rethrow_exception(cfg->failure);
        check(done, "the flip did not complete");
        check(cfg->vblankStatus.count >= 3, "the first flip was released before its configured interval");
    }
    sceVideoOutUnregisterBuffers(handle, 0);
    sceVideoOutClose(handle);
    LibcRunShutdown_nid_postfix();
}

void testFlipAfterGpuWork(bool eop = false) {
    const int handle = sceVideoOutOpen(255, 0, 0, nullptr);
    auto cfg = VideoOutDriver::Get().GetConfig(handle);
    std::vector<std::byte> allocation(6 * 65536 + 65535);
    const auto storage = alignedBuffer(allocation);
    fillBuffer(storage, 259, 137);
    VideoOutBuffers buffer{storage.data(), nullptr, {nullptr, nullptr}};
    VideoOutBufferAttribute2 attribute{};
    sceVideoOutSetBufferAttribute2(&attribute, 0x8000000000000000ull, 0, 259, 137, 0, 0, 0);
    sceVideoOutRegisterBuffers2(handle, 0, 0, &buffer, 1, &attribute, 0, nullptr);
    constexpr std::uint32_t iterations = busyLoopIterationsPerDispatch;
    auto busy = prepareBusyLoop(iterations, busyLoopDispatchCount);
    auto& result = *busy.result;
    auto& label = *busy.label;
    Packet packet{busy.commands.data(), static_cast<std::uint32_t>(busy.commands.size()), 0, {}};
    check(sceVideoOutSubmitFlip(handle, 0, 1, 4) == 0, "the first flip was not accepted");
    {
        std::unique_lock lock(cfg->mutex);
        const bool done = cfg->vblankCond.wait_for(lock, std::chrono::seconds(30), [&] { return cfg->failure || cfg->flipStatus.count == 1; });
        if (cfg->failure) std::rethrow_exception(cfg->failure);
        check(done, "the first flip did not complete");
    }
    if (eop) {
        std::uint32_t token = 0;
        check(sceVideoOutSubmitEopFlip(handle, 0, 1, 5, &token) == 0, "GPU-work EOP reservation failed");
        const auto target = reinterpret_cast<std::uintptr_t>(busy.label);
        const std::array<std::uint32_t, 8> release{0xc0064900u, 0x06200504u, 0x42010000u, static_cast<std::uint32_t>(target), static_cast<std::uint32_t>(target >> 32u), 1u, 0u, token};
        busy.commands.insert(busy.commands.end(), release.begin(), release.end());
        packet.addr = busy.commands.data();
        packet.dw_num = static_cast<std::uint32_t>(busy.commands.size());
    }
    std::atomic<std::int64_t> landed{0};
    const auto start = std::chrono::steady_clock::now();
    const auto since = [&] { return std::chrono::duration_cast<std::chrono::microseconds>(std::chrono::steady_clock::now() - start).count(); };
    std::thread poller([&] {
        while (label != 1 && since() < 30000000) std::this_thread::yield();
        if (label == 1) landed.store(since());
    });
    check(sceAgcDriverSubmitDcb(&packet) == 0, "the GPU work was not accepted");
    if (!eop) check(sceVideoOutSubmitFlip(handle, 0, 1, 5) == 0, "the flip was not accepted");
    std::int64_t flipped = 0;
    {
        std::unique_lock lock(cfg->mutex);
        const bool done = cfg->vblankCond.wait_for(lock, std::chrono::seconds(30), [&] { return cfg->failure || cfg->flipStatus.count == 2; });
        flipped = since();
        if (cfg->failure) std::rethrow_exception(cfg->failure);
        check(done, "the flip did not complete");
    }
    poller.join();
    AgcDriverWaitIdle_nid_postfix();
    std::printf("GPU work landed at %.1f ms, flip completed at %.1f ms\n", landed.load() / 1000.0, flipped / 1000.0);
    check(landed.load() >= 100000, "the GPU work did not land or was too short to order against the flip");
    check(result == busyLoopResult(iterations), "the GPU work stored the wrong result");
    check(flipped + 20000 >= landed.load(), "the flip completed before the GPU work submitted ahead of it");
    sceVideoOutUnregisterBuffers(handle, 0);
    sceVideoOutClose(handle);
    LibcRunShutdown_nid_postfix();
}

void testLabels(bool overlay) {
    std::uintptr_t address = 0x1234;
    for (const int invalid : {-1, 0, VIDEO_OUT_NUM_MAX, std::numeric_limits<int>::max()}) {
        check(sceVideoOutGetBufferLabelAddress(invalid, &address) == VIDEO_OUT_ERROR_INVALID_HANDLE && address == 0x1234, "invalid label query changed its output");
    }
    check(sceVideoOutGetBufferLabelAddress(1, nullptr) == VIDEO_OUT_ERROR_INVALID_ADDRESS, "null label output was accepted");
    check(sceVideoOutGetBufferLabelAddress(2, &address) == VIDEO_OUT_ERROR_INVALID_HANDLE && address == 0x1234, "unopened label query changed its output");
    const int bus = overlay ? VIDEO_OUT_BUS_TYPE_OVERLAY : VIDEO_OUT_BUS_TYPE_MAIN;
    const int handle = sceVideoOutOpen(255, bus, 0, nullptr);
    auto cfg = VideoOutDriver::Get().GetConfig(handle);
    check(sceVideoOutGetBufferLabelAddress(handle, &address) == VIDEO_OUT_BUFFER_NUM_MAX, "label query returned the wrong count");
    check(address != 0 && address % std::atomic_ref<std::uint64_t>::required_alignment == 0, "label array is absent or unaligned");
    auto* labels = reinterpret_cast<std::uint64_t*>(address);
    for (int i = 0; i < VIDEO_OUT_BUFFER_NUM_MAX; ++i) check(std::atomic_ref(labels[i]).load() == 0, "new port has a nonzero label");
    alignas(std::uintptr_t) std::array<std::byte, sizeof(address) + 2> unaligned;
    unaligned.fill(std::byte{0x5a});
    check(sceVideoOutGetBufferLabelAddress(handle, reinterpret_cast<std::uintptr_t*>(unaligned.data() + 1)) == VIDEO_OUT_BUFFER_NUM_MAX, "unaligned label-address output failed");
    std::uintptr_t repeated = 0;
    std::memcpy(&repeated, unaligned.data() + 1, sizeof(repeated));
    check(repeated == address && unaligned.front() == std::byte{0x5a} && unaligned.back() == std::byte{0x5a}, "label query changed its address or output canaries");
    for (int i : {0, 1, 15}) std::atomic_ref(labels[i]).store(55);
    std::vector<std::byte> allocation(2 * 65536 + 65535);
    const auto storage = alignedBuffer(allocation);
    std::array<VideoOutBuffers, 2> buffers{};
    buffers[0].data = storage.data();
    buffers[1].data = storage.data() + 65536;
    VideoOutBufferAttribute2 attribute{};
    attribute.width = 64;
    attribute.height = 64;
    attribute.pixel_format = 0x8000000000000000ull;
    check(sceVideoOutRegisterBuffers2(handle, 0, 0, buffers.data(), 2, &attribute, 0, nullptr) == 0, "label-test buffers failed to register");
    check(std::atomic_ref(labels[0]).load() == 0 && std::atomic_ref(labels[1]).load() == 0 && std::atomic_ref(labels[15]).load() == 55, "registration reset the wrong labels");
    std::atomic_ref(labels[0]).store(1);
    std::atomic_ref(labels[1]).store(1);
    const auto flip = [&](int index, std::uint64_t count) {
        check(sceVideoOutSubmitFlip(handle, index, VIDEO_OUT_FLIP_MODE_VSYNC, index) == 0, "label-test flip failed to submit");
        const auto deadline = std::chrono::steady_clock::now() + std::chrono::seconds(5);
        VideoOutFlipStatus status{};
        do {
            check(sceVideoOutGetFlipStatus(handle, &status) == 0, "label-test flip status failed");
            if (status.count >= count) return;
            std::this_thread::yield();
        } while (std::chrono::steady_clock::now() < deadline);
        throw std::runtime_error("label-test flip timed out");
    };
    flip(0, 1);
    check(std::atomic_ref(labels[0]).load() == 1 && std::atomic_ref(labels[1]).load() == 1, "first flip released a label before replacement");
    flip(1, 2);
    check(std::atomic_ref(labels[0]).load() == 0 && std::atomic_ref(labels[1]).load() == 1, "replacement flip released the wrong label");
    flip(VIDEO_OUT_BUFFER_INDEX_BLACK, 3);
    check(std::atomic_ref(labels[1]).load() == 0 && std::atomic_ref(labels[15]).load() == 55, "black flip did not release only the previous buffer");
    flip(VIDEO_OUT_BUFFER_INDEX_BLANK, 4);
    check(std::atomic_ref(labels[15]).load() == 55, "blank flip accessed a negative label index");
    const int otherHandle = sceVideoOutOpen(255, overlay ? VIDEO_OUT_BUS_TYPE_MAIN : VIDEO_OUT_BUS_TYPE_OVERLAY, 0, nullptr);
    std::uintptr_t other = 0;
    check(sceVideoOutGetBufferLabelAddress(otherHandle, &other) == VIDEO_OUT_BUFFER_NUM_MAX && other != address, "ports share their labels");
    sceVideoOutClose(otherHandle);
    sceVideoOutClose(handle);
    repeated = 0x1234;
    check(sceVideoOutGetBufferLabelAddress(handle, &repeated) == VIDEO_OUT_ERROR_INVALID_HANDLE && repeated == 0x1234, "closed label query changed its output");
    const int reopened = sceVideoOutOpen(255, bus, 0, nullptr);
    check(sceVideoOutGetBufferLabelAddress(reopened, &repeated) == VIDEO_OUT_BUFFER_NUM_MAX && repeated != address, "reopened port shares live old-generation labels");
    auto* fresh = reinterpret_cast<std::uint64_t*>(repeated);
    for (int i = 0; i < VIDEO_OUT_BUFFER_NUM_MAX; ++i) check(std::atomic_ref(fresh[i]).load() == 0, "reopened port retained an old label");
    check(std::atomic_ref(labels[15]).load() == 55, "reopening changed old-generation labels");
    sceVideoOutClose(reopened);
    LibcRunShutdown_nid_postfix();
}

void testEopRenderingWait() {
    const int handle = sceVideoOutOpen(255, VIDEO_OUT_BUS_TYPE_MAIN, 0, nullptr);
    auto cfg = VideoOutDriver::Get().GetConfig(handle);
    std::vector<std::byte> allocation(2 * 65536 + 65535);
    const auto storage = alignedBuffer(allocation);
    std::array<VideoOutBuffers, 2> buffers{};
    buffers[0].data = storage.data();
    buffers[1].data = storage.data() + 65536;
    VideoOutBufferAttribute2 attribute{};
    attribute.width = 64;
    attribute.height = 64;
    attribute.pixel_format = 0x8000000000000000ull;
    check(sceVideoOutRegisterBuffers2(handle, 0, 0, buffers.data(), 2, &attribute, 0, nullptr) == 0, "rendering-wait buffers failed to register");
    alignas(8) std::array<std::uint64_t, 2> labels{};
    const auto reserve = [&](int index) {
        std::uint32_t token = 0;
        check(sceVideoOutSubmitEopFlip(handle, index, 1, 0, &token) == 0, "rendering-wait EOP reservation failed");
        return token;
    };
    const auto wait = [&](std::vector<std::uint32_t>& commands, int index) {
        std::array<std::uint32_t, 4> packet{};
        auto* cursor = packet.data();
        check(sceAgcDriverWaitUntilSafeForRendering(&cursor, static_cast<std::uint32_t>(packet.size()), 0, handle, index) == 0, "the rendering wait was not built");
        commands.insert(commands.end(), packet.begin(), packet.end());
    };
    const auto release = [&](std::vector<std::uint32_t>& commands, std::size_t label, std::uint32_t value, std::uint32_t token) {
        const auto target = reinterpret_cast<std::uintptr_t>(&labels[label]);
        commands.insert(commands.end(), {0xc0064900u, 0x06200504u, 0x42010000u, static_cast<std::uint32_t>(target), static_cast<std::uint32_t>(target >> 32u), value, 0u, token});
    };
    const auto submit = [](std::vector<std::uint32_t>& commands) {
        Packet packet{commands.data(), static_cast<std::uint32_t>(commands.size()), 0, {}};
        check(sceAgcDriverSubmitDcb(&packet) == 0, "the rendering-wait commands were rejected");
    };
    const auto flipped = [&](std::uint64_t count) {
        std::unique_lock lock(cfg->mutex);
        const bool done = cfg->vblankCond.wait_for(lock, std::chrono::seconds(5), [&] { return cfg->failure || cfg->flipStatus.count == count; });
        if (cfg->failure) std::rethrow_exception(cfg->failure);
        return done;
    };
    std::vector<std::uint32_t> own;
    const auto ownToken = reserve(0);
    wait(own, 0);
    release(own, 0, 1, ownToken);
    submit(own);
    check(flipped(1), "a rendering wait waited for the EOP flip that its own submission releases");
    std::vector<std::uint32_t> first, second;
    const auto laterToken = reserve(1);
    wait(first, 1);
    submit(first);
    release(second, 0, 2, laterToken);
    submit(second);
    check(flipped(2), "a rendering wait waited for an EOP flip that a later submission releases");
    std::vector<std::uint32_t> between;
    const auto behind = reserve(0);
    const auto ahead = reserve(0);
    release(between, 0, 3, ahead);
    wait(between, 0);
    release(between, 1, 1, behind);
    submit(between);
    check(flipped(4), "a rendering wait between two EOP flips of its buffer did not end");
    AgcDriverWaitIdle_nid_postfix();
    check(std::atomic_ref(labels[0]).load() == 3 && std::atomic_ref(labels[1]).load() == 1, "a release around a rendering wait lost its label");
    std::vector<std::uint32_t> held;
    const auto heldToken = reserve(0);
    std::uint64_t ticket = 0;
    {
        std::lock_guard lock(cfg->mutex);
        ticket = cfg->bufferReuse[0].Reserve();
    }
    release(held, 1, 2, 0);
    wait(held, 0);
    release(held, 0, 4, heldToken);
    submit(held);
    const auto deadline = std::chrono::steady_clock::now() + std::chrono::seconds(5);
    while (std::atomic_ref(labels[1]).load() != 2 && std::chrono::steady_clock::now() < deadline) std::this_thread::sleep_for(std::chrono::milliseconds(1));
    check(std::atomic_ref(labels[1]).load() == 2, "the queue did not reach the rendering wait");
    std::this_thread::sleep_for(std::chrono::milliseconds(200));
    check(std::atomic_ref(labels[0]).load() == 3, "a rendering wait ignored an earlier flip of its buffer");
    {
        std::lock_guard lock(cfg->mutex);
        cfg->bufferReuse[0].Complete(ticket);
        cfg->vblankCond.notify_all();
    }
    check(flipped(5), "a rendering wait did not end with the earlier flip of its buffer");
    AgcDriverWaitIdle_nid_postfix();
    sceVideoOutUnregisterBuffers(handle, 0);
    sceVideoOutClose(handle);
    LibcRunShutdown_nid_postfix();
}

void testUnopenedEventRegistration() {
    KernelEqueue eq = 0;
    check(sceKernelCreateEqueue(&eq, "unopened") == 0, "the event queue was not created");
    for (int unopened : {-1, 0, 1, 2, 0x7FFFFFFF}) {
        check(sceVideoOutAddFlipEvent(eq, unopened, nullptr) == VIDEO_OUT_ERROR_INVALID_HANDLE, "flip event on an unopened port was accepted");
        check(sceVideoOutAddVblankEvent(eq, unopened, nullptr) == VIDEO_OUT_ERROR_INVALID_HANDLE, "vblank event on an unopened port was accepted");
        check(sceVideoOutAddPreVblankStartEvent(eq, unopened, nullptr) == VIDEO_OUT_ERROR_INVALID_HANDLE, "pre-vblank event on an unopened port was accepted");
        check(sceVideoOutAddOutputModeEvent(eq, unopened, nullptr) == VIDEO_OUT_ERROR_INVALID_HANDLE, "output mode event on an unopened port was accepted");
        check(sceVideoOutAddVrrActiveStatusEvent(eq, unopened, nullptr) == VIDEO_OUT_ERROR_INVALID_HANDLE, "vrr active status event on an unopened port was accepted");
        check(sceVideoOutDeleteFlipEvent(eq, unopened) == VIDEO_OUT_ERROR_INVALID_HANDLE, "flip event deletion on an unopened port was accepted");
        check(sceVideoOutDeleteVblankEvent(eq, unopened) == VIDEO_OUT_ERROR_INVALID_HANDLE, "vblank event deletion on an unopened port was accepted");
        check(sceVideoOutDeletePreVblankStartEvent(eq, unopened) == VIDEO_OUT_ERROR_INVALID_HANDLE, "pre-vblank event deletion on an unopened port was accepted");
        check(sceVideoOutDeleteOutputModeEvent(eq, unopened) == VIDEO_OUT_ERROR_INVALID_HANDLE, "output mode event deletion on an unopened port was accepted");
        check(sceVideoOutDeleteVrrActiveStatusEvent(eq, unopened) == VIDEO_OUT_ERROR_INVALID_HANDLE, "vrr active status event deletion on an unopened port was accepted");
        check(sceVideoOutAddFlipEvent(0, unopened, nullptr) == VIDEO_OUT_ERROR_INVALID_HANDLE, "unopened handle check did not take precedence over null event queue");
        check(sceVideoOutDeleteFlipEvent(0, unopened) == VIDEO_OUT_ERROR_INVALID_HANDLE, "unopened handle check did not take precedence on delete");
    }
    const int handle = sceVideoOutOpen(255, 0, 0, nullptr);
    check(sceVideoOutAddFlipEvent(0, handle, nullptr) == VIDEO_OUT_ERROR_INVALID_EVENT_QUEUE, "flip event on queue 0 did not return INVALID_EVENT_QUEUE");
    check(sceVideoOutDeleteFlipEvent(0, handle) == VIDEO_OUT_ERROR_INVALID_EVENT_QUEUE, "flip event deletion from queue 0 did not return INVALID_EVENT_QUEUE");
    check(sceVideoOutAddVblankEvent(0, handle, nullptr) == VIDEO_OUT_ERROR_INVALID_EVENT_QUEUE, "vblank event on queue 0 did not return INVALID_EVENT_QUEUE");
    check(sceVideoOutDeleteVblankEvent(0, handle) == VIDEO_OUT_ERROR_INVALID_EVENT_QUEUE, "vblank event deletion from queue 0 did not return INVALID_EVENT_QUEUE");
    check(sceVideoOutAddPreVblankStartEvent(0, handle, nullptr) == VIDEO_OUT_ERROR_INVALID_EVENT_QUEUE, "pre-vblank event on queue 0 did not return INVALID_EVENT_QUEUE");
    check(sceVideoOutDeletePreVblankStartEvent(0, handle) == VIDEO_OUT_ERROR_INVALID_EVENT_QUEUE, "pre-vblank event deletion from queue 0 did not return INVALID_EVENT_QUEUE");
    check(sceVideoOutAddOutputModeEvent(0, handle, nullptr) == VIDEO_OUT_ERROR_INVALID_EVENT_QUEUE, "output mode event on queue 0 did not return INVALID_EVENT_QUEUE");
    check(sceVideoOutDeleteOutputModeEvent(0, handle) == VIDEO_OUT_ERROR_INVALID_EVENT_QUEUE, "output mode event deletion from queue 0 did not return INVALID_EVENT_QUEUE");
    check(sceVideoOutAddVrrActiveStatusEvent(0, handle, nullptr) == VIDEO_OUT_ERROR_INVALID_EVENT_QUEUE, "vrr active status event on queue 0 did not return INVALID_EVENT_QUEUE");
    check(sceVideoOutDeleteVrrActiveStatusEvent(0, handle) == VIDEO_OUT_ERROR_INVALID_EVENT_QUEUE, "vrr active status event deletion from queue 0 did not return INVALID_EVENT_QUEUE");

    check(sceVideoOutAddFlipEvent(eq, handle, nullptr) == 0, "flip event on an open port was refused");
    check(sceVideoOutAddVblankEvent(eq, handle, nullptr) == 0, "vblank event on an open port was refused");
    check(sceVideoOutAddPreVblankStartEvent(eq, handle, nullptr) == 0, "pre-vblank event on an open port was refused");
    check(sceVideoOutAddOutputModeEvent(eq, handle, nullptr) == 0, "output mode event on an open port was refused");
    check(sceVideoOutAddVrrActiveStatusEvent(eq, handle, nullptr) == 0, "vrr active status event on an open port was refused");

    check(sceVideoOutDeleteFlipEvent(eq, handle) == 0, "registered flip event was not deleted");
    check(sceVideoOutDeleteVblankEvent(eq, handle) == 0, "registered vblank event was not deleted");
    check(sceVideoOutDeletePreVblankStartEvent(eq, handle) == 0, "registered pre-vblank event was not deleted");
    check(sceVideoOutDeleteOutputModeEvent(eq, handle) == 0, "registered output mode event was not deleted");
    check(sceVideoOutDeleteVrrActiveStatusEvent(eq, handle) == 0, "registered vrr active status event was not deleted");

    check(sceVideoOutDeleteFlipEvent(eq, handle) == VIDEO_OUT_ERROR_INVALID_EVENT, "duplicate flip event deletion on an open port did not return INVALID_EVENT");
    check(sceVideoOutDeleteVblankEvent(eq, handle) == VIDEO_OUT_ERROR_INVALID_EVENT, "duplicate vblank event deletion on an open port did not return INVALID_EVENT");
    check(sceVideoOutDeletePreVblankStartEvent(eq, handle) == VIDEO_OUT_ERROR_INVALID_EVENT, "duplicate pre-vblank event deletion on an open port did not return INVALID_EVENT");
    check(sceVideoOutDeleteOutputModeEvent(eq, handle) == VIDEO_OUT_ERROR_INVALID_EVENT, "duplicate output mode event deletion on an open port did not return INVALID_EVENT");
    check(sceVideoOutDeleteVrrActiveStatusEvent(eq, handle) == VIDEO_OUT_ERROR_INVALID_EVENT, "duplicate vrr active status event deletion on an open port did not return INVALID_EVENT");

    sceVideoOutClose(handle);
    check(sceVideoOutAddFlipEvent(eq, handle, nullptr) == VIDEO_OUT_ERROR_INVALID_HANDLE, "flip event on a closed port was accepted");
    check(sceVideoOutAddVblankEvent(eq, handle, nullptr) == VIDEO_OUT_ERROR_INVALID_HANDLE, "vblank event on a closed port was accepted");
    check(sceVideoOutAddPreVblankStartEvent(eq, handle, nullptr) == VIDEO_OUT_ERROR_INVALID_HANDLE, "pre-vblank event on a closed port was accepted");
    check(sceVideoOutAddOutputModeEvent(eq, handle, nullptr) == VIDEO_OUT_ERROR_INVALID_HANDLE, "output mode event on a closed port was accepted");
    check(sceVideoOutAddVrrActiveStatusEvent(eq, handle, nullptr) == VIDEO_OUT_ERROR_INVALID_HANDLE, "vrr active status event on a closed port was accepted");
    check(sceVideoOutDeleteFlipEvent(eq, handle) == VIDEO_OUT_ERROR_INVALID_HANDLE, "flip event deletion on a closed port was accepted");
    check(sceVideoOutDeleteVblankEvent(eq, handle) == VIDEO_OUT_ERROR_INVALID_HANDLE, "vblank event deletion on a closed port was accepted");
    check(sceVideoOutDeletePreVblankStartEvent(eq, handle) == VIDEO_OUT_ERROR_INVALID_HANDLE, "pre-vblank event deletion on a closed port was accepted");
    check(sceVideoOutDeleteOutputModeEvent(eq, handle) == VIDEO_OUT_ERROR_INVALID_HANDLE, "output mode event deletion on a closed port was accepted");
    check(sceVideoOutDeleteVrrActiveStatusEvent(eq, handle) == VIDEO_OUT_ERROR_INVALID_HANDLE, "vrr active status event deletion on a closed port was accepted");
    check(sceKernelDeleteEqueue(eq) == 0, "the event queue was not deleted");
    LibcRunShutdown_nid_postfix();
}

void testEop(bool overlay) {
    std::uint32_t token = 0x5a5a5a5a;
    check(sceVideoOutSubmitEopFlip(0, 0, 1, 0, &token) == VIDEO_OUT_ERROR_INVALID_HANDLE && token == 0x5a5a5a5a, "invalid EOP handle changed the token");
    check(sceVideoOutSubmitEopFlip(1, 0, 1, 0, nullptr) == VIDEO_OUT_ERROR_INVALID_ADDRESS, "null EOP token output was accepted");
    const int bus = overlay ? VIDEO_OUT_BUS_TYPE_OVERLAY : VIDEO_OUT_BUS_TYPE_MAIN;
    const int handle = sceVideoOutOpen(255, bus, 0, nullptr);
    auto cfg = VideoOutDriver::Get().GetConfig(handle);
    for (const auto [index, mode, error] : {std::array<int, 3>{16, 1, VIDEO_OUT_ERROR_INVALID_INDEX}, {0, 1, VIDEO_OUT_ERROR_INVALID_INDEX}, {-2, 7, VIDEO_OUT_ERROR_INVALID_VALUE}}) {
        check(sceVideoOutSubmitEopFlip(handle, index, mode, 0, &token) == error && token == 0x5a5a5a5a, "invalid EOP parameters changed the token");
    }
    std::vector<std::byte> allocation(65536 + 65535);
    const auto storage = alignedBuffer(allocation);
    VideoOutBuffers buffer{};
    buffer.data = storage.data();
    VideoOutBufferAttribute2 attribute{};
    attribute.width = 64;
    attribute.height = 64;
    attribute.pixel_format = 0x8000000000000000ull;
    check(sceVideoOutRegisterBuffers2(handle, 0, 0, &buffer, 1, &attribute, 0, nullptr) == 0, "EOP-test buffer failed to register");
    VideoOutFlipStatus tokenStatus{};
    check(sceVideoOutGetFlipStatus(handle, &tokenStatus) == 0 && tokenStatus.flipPendingNum == 0, "the EOP test started with a reserved flip");
    check(sceVideoOutSubmitEopFlip(handle, VIDEO_OUT_BUFFER_INDEX_BLACK, 1, 0, reinterpret_cast<std::uint32_t*>(1)) == VIDEO_OUT_ERROR_INVALID_ADDRESS, "an EOP flip accepted an unwritable token output");
    check(sceVideoOutSubmitEopFlip(handle, VIDEO_OUT_BUFFER_INDEX_BLACK, 1, 0, reinterpret_cast<std::uint32_t*>(UINTPTR_MAX - 2)) == VIDEO_OUT_ERROR_INVALID_ADDRESS, "an EOP flip accepted a wrapping token output");
    check(sceVideoOutGetFlipStatus(handle, &tokenStatus) == 0 && tokenStatus.flipPendingNum == 0, "an EOP flip with an unwritable token reserved a flip");
    alignas(std::uint32_t) std::array<std::byte, 10> output;
    output.fill(std::byte{0x5a});
    constexpr std::int64_t argument = -0x1234567890abcdefLL;
    check(sceVideoOutSubmitEopFlip(handle, 0, 1, argument, reinterpret_cast<std::uint32_t*>(output.data() + 1)) == 0, "EOP flip reservation failed");
    std::memcpy(&token, output.data() + 1, sizeof(token));
    check(token != 0 && token <= 0x0fffffff && output.front() == std::byte{0x5a} && std::all_of(output.begin() + 5, output.end(), [](auto byte) { return byte == std::byte{0x5a}; }), "EOP token overwrote its DWORD output");
    VideoOutFlipStatus status{};
    check(sceVideoOutGetFlipStatus(handle, &status) == 0 && status.flipPendingNum == 1 && status.count == 0, "EOP reservation presented before its completion packet");
    alignas(8) std::uint64_t label = 0;
    const auto address = reinterpret_cast<std::uintptr_t>(&label);
    std::array<std::uint32_t, 8> release{0xc0064900u, 0x06200504u, 0x42010000u, static_cast<std::uint32_t>(address), static_cast<std::uint32_t>(address >> 32u), 1u, 0u, token};
    auto rejected = release;
    rejected[0] = 0xc0054900u;
    Packet malformed{rejected.data(), static_cast<std::uint32_t>(rejected.size()), 0, {}};
    expectFailure([&] { sceAgcDriverSubmitDcb(&malformed); });
    check(sceVideoOutGetFlipStatus(handle, &status) == 0 && status.flipPendingNum == 1 && status.count == 0, "rejected packet consumed an EOP reservation");
    const auto submit = [](auto& words) {
        Packet packet{words.data(), static_cast<std::uint32_t>(words.size()), 0, {}};
        check(sceAgcDriverSubmitDcb(&packet) == 0, "EOP completion packet was rejected");
    };
    std::vector<std::uint32_t> duplicate(release.begin(), release.end());
    duplicate.insert(duplicate.end(), release.begin(), release.end());
    Packet twice{duplicate.data(), static_cast<std::uint32_t>(duplicate.size()), 0, {}};
    check(expectFailure([&] { sceAgcDriverSubmitDcb(&twice); }).find("token repeated") != std::string::npos, "a submission consumed the same EOP token twice");
    const std::uint64_t bits = static_cast<std::uint64_t>(argument);
    std::vector<std::uint32_t> completion{0xc0027900u, 0x342u, 0xc7010107u, static_cast<std::uint32_t>(bus), 0xc0043700u, 0x06010000u, 0xc343u, 0u, static_cast<std::uint32_t>(bits), static_cast<std::uint32_t>(bits >> 32u)};
    completion.push_back(0x80004900u);
    const std::array<std::uint32_t, 8> nop{0xc0061000u, 0x02000000u, 0u, 0u, 0u, 0u, token, 0u};
    completion.insert(completion.end(), nop.begin(), nop.end());
    completion.insert(completion.end(), release.begin(), release.end());
    submit(completion);
    const auto deadline = std::chrono::steady_clock::now() + std::chrono::seconds(5);
    do {
        check(sceVideoOutGetFlipStatus(handle, &status) == 0, "EOP flip status failed");
        if (status.count == 1 && status.flipPendingNum == 0) break;
        std::this_thread::sleep_for(std::chrono::milliseconds(2));
    } while (std::chrono::steady_clock::now() < deadline);
    check(status.count == 1 && status.flipPendingNum == 0 && status.currentBuffer == 0 && status.flipArg == argument && std::atomic_ref(label).load() == 1, "EOP packet did not finish its label and reserved flip");
    release[5] = 2;
    submit(release);
    AgcDriverWaitIdle_nid_postfix();
    check(sceVideoOutGetFlipStatus(handle, &status) == 0 && status.count == 1 && status.flipPendingNum == 0 && std::atomic_ref(label).load() == 2, "ordinary context ID replay changed the flip or lost its label");
    std::array<std::uint32_t, 32> pending;
    pending.fill(0x5a5a5a5a);
    std::array<int, 32> outcomes{};
    std::vector<std::thread> callers;
    for (std::size_t i = 0; i < pending.size(); ++i) callers.emplace_back([&, i] { outcomes[i] = sceVideoOutSubmitEopFlip(handle, VIDEO_OUT_BUFFER_INDEX_BLACK, 1, 0, &pending[i]); });
    for (auto& caller : callers) caller.join();
    std::vector<std::uint32_t> abandoned;
    for (std::size_t i = 0; i < pending.size(); ++i) {
        if (outcomes[i] == 0) abandoned.push_back(pending[i]);
        else check(outcomes[i] == VIDEO_OUT_ERROR_FLIP_QUEUE_FULL && pending[i] == 0x5a5a5a5a, "concurrent EOP overflow changed its token");
    }
    std::sort(abandoned.begin(), abandoned.end());
    check(abandoned.size() == VIDEO_OUT_FLIP_QUEUE_CAPACITY && abandoned.front() > token && std::adjacent_find(abandoned.begin(), abandoned.end()) == abandoned.end(), "concurrent EOP reservations exceeded capacity or reused tokens");
    std::uint32_t unchanged = 0x5a5a5a5a;
    check(sceVideoOutSubmitEopFlip(handle, VIDEO_OUT_BUFFER_INDEX_BLACK, 1, 0, &unchanged) == VIDEO_OUT_ERROR_FLIP_QUEUE_FULL && unchanged == 0x5a5a5a5a, "full EOP queue accepted a reservation or changed its output");
    sceVideoOutClose(handle);
    {
        std::lock_guard lock(cfg->mutex);
        check(cfg->flipStatus.flipPendingNum == 0, "closing kept unsubmitted EOP reservations");
    }
    const int reopened = sceVideoOutOpen(255, bus, 0, nullptr);
    release[7] = abandoned.front();
    release[5] = 3;
    submit(release);
    AgcDriverWaitIdle_nid_postfix();
    check(sceVideoOutGetFlipStatus(reopened, &status) == 0 && status.count == 0 && status.flipPendingNum == 0 && std::atomic_ref(label).load() == 3, "cancelled context ID changed the reopened port or lost its label");
    std::uint32_t fresh = 0;
    check(sceVideoOutSubmitEopFlip(reopened, VIDEO_OUT_BUFFER_INDEX_BLACK, 1, 7, &fresh) == 0 && fresh > abandoned.back(), "reopening reused an EOP token");
    sceVideoOutClose(reopened);
    LibcRunShutdown_nid_postfix();
}

void testOneDevice() {
    const int handle = sceVideoOutOpen(255, 0, 0, nullptr);
    auto cfg = VideoOutDriver::Get().GetConfig(handle);
    std::vector<std::byte> allocation(6 * 65536 + 65535);
    const auto storage = alignedBuffer(allocation);
    fillBuffer(storage, 259, 137);
    VideoOutBuffers buffer{storage.data(), nullptr, {nullptr, nullptr}};
    VideoOutBufferAttribute2 attribute{};
    sceVideoOutSetBufferAttribute2(&attribute, 0x8000000000000000ull, 0, 259, 137, 0, 0, 0);
    sceVideoOutRegisterBuffers2(handle, 0, 0, &buffer, 1, &attribute, 0, nullptr);
    constexpr std::uint32_t iterations = 1000u;
    auto busy = prepareBusyLoop(iterations);
    Packet packet{busy.commands.data(), static_cast<std::uint32_t>(busy.commands.size()), 0, {}};
    check(sceAgcDriverSubmitDcb(&packet) == 0, "the GPU work was not accepted");
    const auto deadline = std::chrono::steady_clock::now() + std::chrono::seconds(30);
    while (*busy.label != 1 && std::chrono::steady_clock::now() < deadline) std::this_thread::yield();
    check(*busy.label == 1 && *busy.result == busyLoopResult(iterations), "the GPU work did not run");
    check(sceVideoOutSubmitFlip(handle, 0, 1, 1) == 0, "the flip was not accepted");
    {
        std::unique_lock lock(cfg->mutex);
        const bool done = cfg->vblankCond.wait_for(lock, std::chrono::seconds(30), [&] { return cfg->failure || cfg->flipStatus.count == 1; });
        if (cfg->failure) std::rethrow_exception(cfg->failure);
        check(done, "the flip did not complete");
    }
    sceVideoOutUnregisterBuffers(handle, 0);
    sceVideoOutClose(handle);
    LibcRunShutdown_nid_postfix();
    const AgcDriver::VulkanDevice next;
    check(next.Serial() == 2, "the GPU work and the flip used more than one device");
}

constexpr int unsupportedOperation = static_cast<int>(0x8029001Cu);
constexpr int invalidFlipMode = static_cast<int>(0x80290006u);
constexpr int slaveMode = 8;
constexpr int masterMode = 9;

void testFreshHandleCalls() {
    static_assert(sizeof(VideoOutFlipStatus) == 128);
    const int handle = sceVideoOutOpen(255, 0, 0, nullptr);
    std::array<std::byte, 128> raw;
    raw.fill(std::byte{0xaa});
    check(sceVideoOutGetFlipStatus(handle, reinterpret_cast<VideoOutFlipStatus*>(raw.data())) == 0, "the flip status of a fresh handle was not returned");
    std::array<std::byte, 128> expected{};
    std::fill_n(expected.begin() + 24, 8, std::byte{0xff});
    std::fill_n(expected.begin() + 56, 4, std::byte{0xff});
    check(raw == expected, "a fresh handle's flip status differs from the measured bytes");
    check(sceVideoOutGetFlipStatus(handle, nullptr) == VIDEO_OUT_ERROR_INVALID_ADDRESS, "a null flip status output was accepted");
    check(sceVideoOutIsFlipPending(handle) == 0, "a fresh handle reported a pending flip");
    expectFailure([&] { sceVideoOutSubmitFlip(handle, 0, 1, 0); });
    expectFailure([&] { sceVideoOutSubmitFlip(handle, 16, 1, 0); });
    expectFailure([&] { sceVideoOutSubmitFlip(handle, -3, 1, 0); });
    expectFailure([&] { sceVideoOutSubmitFlip(handle, 0, 0, 0); });
    expectFailure([&] { sceVideoOutSubmitFlip(handle, 0, 7, 0); });
    expectFailure([&] { sceVideoOutSubmitFlip(-1, 0, 1, 0); });

    const std::uint32_t image[64 * 64] = {};
    check(sceVideoOutCursorEnable(handle, 0, nullptr) == VIDEO_OUT_ERROR_INVALID_ADDRESS, "a cursor was enabled without an image address");
    check(sceVideoOutCursorSetPosition(handle, 0, 100, 100) == 0, "the cursor position was refused");
    check(sceVideoOutCursorSetHotSpot(handle, 0, 10, 10) == 0, "the cursor hot spot was refused");
    check(sceVideoOutCursorSet2xMagnify(handle, 0, true) == 0, "2x cursor magnification was refused");
    check(sceVideoOutCursorSet2xMagnify(handle, 0, false) == 0, "2x cursor magnification reset was refused");
    check(sceVideoOutCursorSetImageAddress(handle, 0, nullptr) == VIDEO_OUT_ERROR_INVALID_ADDRESS, "a null cursor image address was accepted");
    check(sceVideoOutCursorDisable(handle, 0) == 0, "the cursor was not disabled");
    check(sceVideoOutSetFlipMaster(handle, 0) == VIDEO_OUT_ERROR_INVALID_HANDLE, "a fresh handle was made flip master of handle 0");
    check(sceVideoOutSetFlipMaster(handle, 1) == VIDEO_OUT_ERROR_INVALID_HANDLE, "a fresh handle was made flip master of handle 1");
    check(sceVideoOutClearFlipMaster(handle) == static_cast<int>(0x8029001Cu), "a fresh handle's flip master was cleared");

    std::vector<std::byte> allocation(65536 + 65535);
    const auto storage = alignedBuffer(allocation);
    VideoOutBuffers buffer{storage.data(), nullptr, {nullptr, nullptr}};
    VideoOutBufferAttribute2 attribute{};
    sceVideoOutSetBufferAttribute2(&attribute, 0x8000000000000000ull, 0, 64, 64, 0, 0, 0);
    check(sceVideoOutRegisterBuffers2(handle, 0, 0, &buffer, 1, &attribute, 0, nullptr) == 0, "buffer registration failed");
    check(sceVideoOutSetFlipMaster(handle, 0) == VIDEO_OUT_ERROR_INVALID_HANDLE, "a handle with registered buffers was made flip master of handle 0");
    check(sceVideoOutSetFlipMaster(handle, handle) == VIDEO_OUT_ERROR_INVALID_HANDLE, "a handle with registered buffers was made its own flip master");
    check(sceVideoOutClearFlipMaster(handle) == unsupportedOperation, "a handle with registered buffers and no flip master had it cleared");
    check(sceVideoOutUnregisterBuffers(handle, 0) == 0, "buffer unregistration failed");
    check(sceVideoOutSetFlipMaster(handle, 0) == VIDEO_OUT_ERROR_INVALID_HANDLE, "a handle whose buffers were unregistered was made flip master of handle 0");
    check(sceVideoOutClearFlipMaster(handle) == unsupportedOperation, "a handle whose buffers were unregistered and has no flip master had it cleared");

    std::array<std::byte, 128> untouched;
    untouched.fill(std::byte{0xaa});
    check(sceVideoOutGetFlipStatus(-1, reinterpret_cast<VideoOutFlipStatus*>(untouched.data())) == VIDEO_OUT_ERROR_INVALID_HANDLE, "an invalid handle's flip status was returned");
    check(std::all_of(untouched.begin(), untouched.end(), [](std::byte value) { return value == std::byte{0xaa}; }), "an invalid handle's flip status wrote the output");
    check(sceVideoOutIsFlipPending(-1) == VIDEO_OUT_ERROR_INVALID_HANDLE, "an invalid handle's pending flip was reported");
    check(sceVideoOutCursorEnable(-1, 0, nullptr) == VIDEO_OUT_ERROR_INVALID_HANDLE, "an invalid handle was checked after the cursor image address");
    check(sceVideoOutCursorEnable(-1, 0, image) == VIDEO_OUT_ERROR_INVALID_HANDLE, "a cursor was enabled on an invalid handle");
    check(sceVideoOutCursorSetPosition(-1, 0, 100, 100) == VIDEO_OUT_ERROR_INVALID_HANDLE, "an invalid handle's cursor was positioned");
    check(sceVideoOutCursorSetHotSpot(-1, 0, 10, 10) == VIDEO_OUT_ERROR_INVALID_HANDLE, "an invalid handle's cursor hot spot was set");
    check(sceVideoOutCursorSet2xMagnify(-1, 0, true) == VIDEO_OUT_ERROR_INVALID_HANDLE, "an invalid handle's cursor was magnified");
    check(sceVideoOutCursorSet2xMagnify(-1, 0, false) == VIDEO_OUT_ERROR_INVALID_HANDLE, "an invalid handle's cursor magnification reset was accepted");
    check(sceVideoOutCursorSetImageAddress(-1, 0, nullptr) == VIDEO_OUT_ERROR_INVALID_HANDLE, "an invalid handle's cursor image was set");
    check(sceVideoOutCursorDisable(-1, 0) == VIDEO_OUT_ERROR_INVALID_HANDLE, "an invalid handle's cursor was disabled");
    check(sceVideoOutSetFlipMaster(-1, 0) == VIDEO_OUT_ERROR_INVALID_HANDLE, "an invalid handle was made flip master");
    check(sceVideoOutClearFlipMaster(-1) == VIDEO_OUT_ERROR_INVALID_HANDLE, "an invalid handle's flip master was cleared");
    check(sceVideoOutClose(handle) == 0, "the fresh handle was not closed");
    check(sceVideoOutCursorSet2xMagnify(handle, 0, true) == VIDEO_OUT_ERROR_INVALID_HANDLE, "a closed handle's cursor was magnified");
    check(sceVideoOutCursorSet2xMagnify(handle, 0, false) == VIDEO_OUT_ERROR_INVALID_HANDLE, "a closed handle's cursor magnification was cleared");
    check(sceVideoOutCursorDisable(handle, 0) == VIDEO_OUT_ERROR_INVALID_HANDLE, "a closed handle's cursor was disabled");
    check(sceVideoOutCursorSetPosition(handle, 0, 100, 100) == VIDEO_OUT_ERROR_INVALID_HANDLE, "a closed handle's cursor was positioned");
    check(sceVideoOutCursorSetHotSpot(handle, 0, 10, 10) == VIDEO_OUT_ERROR_INVALID_HANDLE, "a closed handle's cursor hot spot was set");
    check(sceVideoOutCursorEnable(handle, 0, nullptr) == VIDEO_OUT_ERROR_INVALID_HANDLE, "a closed handle's cursor was enabled");
    check(sceVideoOutCursorSetImageAddress(handle, 0, nullptr) == VIDEO_OUT_ERROR_INVALID_HANDLE, "a closed handle's cursor image was set");
    check(sceVideoOutGetFlipStatus(handle, reinterpret_cast<VideoOutFlipStatus*>(raw.data())) == VIDEO_OUT_ERROR_INVALID_HANDLE, "closed handle flip status was accepted");
    check(sceVideoOutIsFlipPending(handle) == VIDEO_OUT_ERROR_INVALID_HANDLE, "closed handle pending flip was accepted");
    expectFailure([&] { sceVideoOutSubmitFlip(handle, 0, 1, 0); });
    LibcRunShutdown_nid_postfix();
}

void testFlipMaster() {
    const int mainHandle = sceVideoOutOpen(255, 0, 0, nullptr);
    const int overlayHandle = sceVideoOutOpen(255, 1, 0, nullptr);
    const int subHandle = sceVideoOutOpen(255, 2, 0, nullptr);
    auto mainCfg = VideoOutDriver::Get().GetConfig(mainHandle);
    auto overlayCfg = VideoOutDriver::Get().GetConfig(overlayHandle);
    auto subCfg = VideoOutDriver::Get().GetConfig(subHandle);
    const auto status = [](const std::shared_ptr<VideoOutConfig>& cfg) {
        std::lock_guard lock(cfg->mutex);
        return cfg->flipStatus;
    };
    const auto waitFor = [](const std::shared_ptr<VideoOutConfig>& cfg, std::uint64_t count, std::int64_t argument) {
        std::unique_lock lock(cfg->mutex);
        const bool reached = cfg->vblankCond.wait_for(lock, std::chrono::seconds(15), [&] { return cfg->failure || (cfg->flipStatus.count == count && cfg->flipStatus.flipPendingNum == 0); });
        if (cfg->failure) std::rethrow_exception(cfg->failure);
        return reached && cfg->flipStatus.flipArg == argument;
    };
    const auto blank = VIDEO_OUT_BUFFER_INDEX_BLANK;

    check(sceVideoOutSetFlipMaster(mainHandle, mainHandle) == VIDEO_OUT_ERROR_INVALID_HANDLE, "a port was made its own flip master");
    check(sceVideoOutSetFlipMaster(overlayHandle, 0) == VIDEO_OUT_ERROR_INVALID_HANDLE, "handle 0 was made a flip master");
    check(sceVideoOutSetFlipMaster(overlayHandle, mainHandle) == 0, "the overlay port was not made a slave of the main port");
    check(sceVideoOutSetFlipMaster(subHandle, mainHandle) == 0, "the sub port was not made a second slave of the main port");
    check(sceVideoOutSetFlipMaster(overlayHandle, subHandle) == unsupportedOperation, "a slave port was given a second flip master");
    check(sceVideoOutSetFlipMaster(mainHandle, overlayHandle) == unsupportedOperation, "a flip master was made a slave");

    check(sceVideoOutSubmitFlip(overlayHandle, blank, VIDEO_OUT_FLIP_MODE_VSYNC, 0) == invalidFlipMode, "a slave port flipped without the slave mode");
    check(sceVideoOutSubmitFlip(overlayHandle, blank, masterMode, 0) == invalidFlipMode, "a slave port flipped in the master mode");
    check(sceVideoOutSubmitFlip(mainHandle, blank, VIDEO_OUT_FLIP_MODE_VSYNC, 0) == invalidFlipMode, "a flip master flipped without the master mode");
    check(sceVideoOutSubmitFlip(mainHandle, blank, slaveMode, 0) == invalidFlipMode, "a flip master flipped in the slave mode");
    std::uint32_t token = 0;
    check(sceVideoOutSubmitEopFlip(overlayHandle, blank, VIDEO_OUT_FLIP_MODE_VSYNC, 0, &token) == invalidFlipMode, "a slave port reserved an EOP flip without the slave mode");
    check(sceVideoOutSubmitEopFlip(mainHandle, blank, VIDEO_OUT_FLIP_MODE_VSYNC, 0, &token) == invalidFlipMode, "a flip master reserved an EOP flip without the master mode");

    check(sceVideoOutSubmitFlip(overlayHandle, blank, slaveMode, 10) == 0, "the first overlay slave flip was not accepted");
    check(sceVideoOutSubmitFlip(overlayHandle, blank, slaveMode, 11) == 0, "the second overlay slave flip was not accepted");
    check(sceVideoOutIsFlipPending(overlayHandle) == 1, "a newer slave flip did not replace the one no master flip had taken");
    check(sceVideoOutSubmitFlip(subHandle, blank, slaveMode, 30) == 0, "the sub slave flip was not accepted");
    std::this_thread::sleep_for(std::chrono::milliseconds(200));
    check(status(overlayCfg).count == 0 && sceVideoOutIsFlipPending(overlayHandle) == 1, "an overlay slave flip completed before any master flip");
    check(status(subCfg).count == 0 && sceVideoOutIsFlipPending(subHandle) == 1, "a sub slave flip completed before any master flip");
    check(sceVideoOutSubmitFlip(mainHandle, blank, masterMode, 20) == 0, "the first master flip was not accepted");
    check(waitFor(mainCfg, 1, 20), "the first master flip did not complete");
    check(waitFor(overlayCfg, 1, 11), "the newest overlay slave flip did not complete with the master flip");
    check(waitFor(subCfg, 1, 30), "the sub slave flip did not complete with the master flip");
    check(status(overlayCfg).processTime == status(mainCfg).processTime, "an overlay slave flip that was ready before the master flip's vblank carries another time than the master flip");
    check(status(subCfg).processTime == status(mainCfg).processTime, "a sub slave flip that was ready before the master flip's vblank carries another time than the master flip");

    check(sceVideoOutSubmitFlip(overlayHandle, blank, slaveMode, 12) == 0, "a later overlay slave flip was not accepted");
    std::this_thread::sleep_for(std::chrono::milliseconds(200));
    check(status(overlayCfg).count == 1 && sceVideoOutIsFlipPending(overlayHandle) == 1, "a slave flip completed with a master flip submitted before it");
    check(sceVideoOutSubmitFlip(mainHandle, blank, masterMode, 21) == 0, "the second master flip was not accepted");
    check(waitFor(mainCfg, 2, 21), "the second master flip did not complete");
    check(waitFor(overlayCfg, 2, 12), "the later overlay slave flip did not complete with the next master flip");
    check(status(subCfg).count == 1, "a sub port with no new slave flip flipped again");

    constexpr std::int64_t eopArgument = 14;
    check(sceVideoOutSubmitEopFlip(overlayHandle, blank, slaveMode, eopArgument, &token) == 0, "the overlay slave EOP flip was not reserved");
    check(sceVideoOutSubmitFlip(mainHandle, blank, masterMode, 22) == 0, "a master flip after a slave EOP reservation was not accepted");
    check(waitFor(mainCfg, 3, 22), "a master flip after a slave EOP reservation did not complete");
    check(status(overlayCfg).count == 2 && sceVideoOutIsFlipPending(overlayHandle) == 1, "a slave EOP flip completed before its release packet");
    alignas(8) std::uint64_t label = 0;
    const auto address = reinterpret_cast<std::uintptr_t>(&label);
    std::array<std::uint32_t, 8> release{0xc0064900u, 0x06200504u, 0x42010000u, static_cast<std::uint32_t>(address), static_cast<std::uint32_t>(address >> 32u), 1u, 0u, token};
    Packet packet{release.data(), static_cast<std::uint32_t>(release.size()), 0, {}};
    check(sceAgcDriverSubmitDcb(&packet) == 0, "the slave EOP release packet was rejected");
    check(waitFor(overlayCfg, 3, eopArgument), "a slave EOP flip taken by a master flip that finished first did not complete");

    check(sceVideoOutSubmitFlip(overlayHandle, blank, slaveMode, 15) == 0, "a slave flip before a skipped master flip was not accepted");
    std::uint32_t masterToken = 0;
    check(sceVideoOutSubmitEopFlip(mainHandle, blank, masterMode, 25, &masterToken) == 0, "a master EOP flip was not reserved");
    alignas(16) std::uint64_t predicate = 0;
    const auto predicateAddress = reinterpret_cast<std::uintptr_t>(&predicate);
    std::array<std::uint32_t, 16> skipped{0xc0022000u, 0x30100u, static_cast<std::uint32_t>(predicateAddress), static_cast<std::uint32_t>(predicateAddress >> 32u), 0xc0064901u, 0x06200504u, 0x42010000u, static_cast<std::uint32_t>(address), static_cast<std::uint32_t>(address >> 32u), 2u, 0u, masterToken, 0xc0022000u, 0u, 0u, 0u};
    Packet skippedPacket{skipped.data(), static_cast<std::uint32_t>(skipped.size()), 0, {}};
    check(sceAgcDriverSubmitDcb(&skippedPacket) == 0, "the predicated master EOP release was rejected");
    AgcDriverWaitIdle_nid_postfix();
    check(waitFor(mainCfg, 3, 22), "a master EOP flip whose release the GPU skipped flipped or stayed pending");
    check(waitFor(overlayCfg, 3, eopArgument), "a slave flip taken by a master flip that never flipped stayed pending or flipped");

    check(sceVideoOutClearFlipMaster(overlayHandle) == 0, "the overlay port's flip master was not cleared");
    check(sceVideoOutClearFlipMaster(overlayHandle) == unsupportedOperation, "a port without a flip master had it cleared");
    check(sceVideoOutClearFlipMaster(mainHandle) == unsupportedOperation, "a flip master without its own master had it cleared");
    check(sceVideoOutSubmitFlip(overlayHandle, blank, VIDEO_OUT_FLIP_MODE_VSYNC, 13) == 0, "an unlinked overlay port's flip was not accepted");
    check(waitFor(overlayCfg, 4, 13), "an unlinked overlay port's flip did not complete on its own");
    check(sceVideoOutSubmitFlip(mainHandle, blank, masterMode, 23) == 0, "a master flip with one slave left was not accepted");
    check(waitFor(mainCfg, 4, 23), "a master flip with one slave left did not complete");

    check(sceVideoOutSubmitFlip(subHandle, blank, slaveMode, 31) == 0, "a sub slave flip before closing was not accepted");
    check(sceVideoOutClose(subHandle) == 0, "the slave port was not closed");
    check(sceVideoOutSubmitFlip(mainHandle, blank, VIDEO_OUT_FLIP_MODE_VSYNC, 24) == 0, "the main port still required the master mode after its last slave closed");
    check(waitFor(mainCfg, 5, 24), "the main port's flip after its last slave closed did not complete");

    check(sceVideoOutClose(overlayHandle) == 0, "the overlay port was not closed");
    check(sceVideoOutClose(mainHandle) == 0, "the main port was not closed");
    LibcRunShutdown_nid_postfix();
}

void testOutputResolution() {
    const int handle = sceVideoOutOpen(255, 0, 0, nullptr);
    auto cfg = VideoOutDriver::Get().GetConfig(handle);
    SDL_DisplayMode mode{};
    check(SDL_GetCurrentDisplayMode(0, &mode) == 0, "the display mode could not be read");
    const std::uint32_t expected = (mode.w >= 2560 && mode.h >= 1440) ? 2u : 1u;
    VideoOutOutputStatus status{};
    check(sceVideoOutGetOutputStatus(handle, &status) == 0 && status.resolution == expected, "a port without buffers did not report the display's resolution");
    const std::uint32_t width = expected == 2u ? 1920u : 3840u;
    const std::uint32_t height = expected == 2u ? 1080u : 2160u;
    std::vector<std::byte> allocation(static_cast<std::size_t>(width) * height * 4 + 65535);
    const auto storage = alignedBuffer(allocation);
    VideoOutBuffers buffer{storage.data(), nullptr, {nullptr, nullptr}};
    VideoOutBufferAttribute2 attribute{};
    attribute.width = width;
    attribute.height = height;
    attribute.tiling_mode = 1;
    attribute.pitch_in_pixel = width;
    attribute.pixel_format = 0x8000000000000000ull;
    sceVideoOutRegisterBuffers2(handle, 0, 0, &buffer, 1, &attribute, 0, nullptr);
    check(sceVideoOutSubmitFlip(handle, 0, 1, 1) == 0, "the flip was not accepted");
    {
        std::unique_lock lock(cfg->mutex);
        const bool done = cfg->vblankCond.wait_for(lock, std::chrono::seconds(15), [&] { return cfg->failure || cfg->flipStatus.count == 1; });
        if (cfg->failure) std::rethrow_exception(cfg->failure);
        check(done, "the flip did not complete");
        check(cfg->width == width && cfg->height == height, "the port did not record the buffer size");
    }
    check(sceVideoOutGetOutputStatus(handle, &status) == 0 && status.resolution == expected, "the flipped buffer's size changed the reported resolution");
    sceVideoOutUnregisterBuffers(handle, 0);
    sceVideoOutClose(handle);
    LibcRunShutdown_nid_postfix();
}

void setOutputResolution(const char* value) {
#ifdef _WIN32
    check(_putenv_s("APS5_OUTPUT_RESOLUTION", value) == 0, "APS5_OUTPUT_RESOLUTION was not set");
#else
    check((*value != '\0' ? setenv("APS5_OUTPUT_RESOLUTION", value, 1) : unsetenv("APS5_OUTPUT_RESOLUTION")) == 0, "APS5_OUTPUT_RESOLUTION was not set");
#endif
}

void testOutputResolutionOverride() {
    const int handle = sceVideoOutOpen(255, 0, 0, nullptr);
    SDL_DisplayMode mode{};
    check(SDL_GetCurrentDisplayMode(0, &mode) == 0, "the display mode could not be read");
    const std::uint32_t following = (mode.w >= 2560 && mode.h >= 1440) ? 2u : 1u;
    std::array<std::byte, 80> fresh{};
    check(sceVideoOutGetOutputStatusWithVrr(handle, fresh.data()) == static_cast<int>(0x8029001Cu), "the VRR status of a handle without buffers was not refused");
    std::vector<std::byte> allocation(65536 + 65535);
    const auto storage = alignedBuffer(allocation);
    VideoOutBuffers buffers{storage.data(), nullptr, {nullptr, nullptr}};
    VideoOutBufferAttribute2 attribute{};
    attribute.width = 64;
    attribute.height = 64;
    attribute.pixel_format = 0x8000000000000000ull;
    check(sceVideoOutRegisterBuffers2(handle, 0, 0, &buffers, 1, &attribute, 0, nullptr) == 0, "the buffer registration failed");
    const auto reported = [&] {
        VideoOutOutputStatus status{};
        check(sceVideoOutGetOutputStatus(handle, &status) == 0, "the output status was not returned");
        return status.resolution;
    };
    setOutputResolution("");
    check(reported() == following, "an unset override changed the display's resolution");
    const std::pair<const char*, std::uint32_t> overrides[] = {{"1920x1080", 1u}, {"1280x720", 1u}, {"3840x2160", 2u}, {"2560x1440", 2u}, {"2560x2160", 2u}, {"3840X1", 1u}};
    for (const auto& [value, expected] : overrides) {
        setOutputResolution(value);
        check(reported() == expected, (std::string("the override ") + value + " did not set the reported resolution").c_str());
        std::array<std::byte, 80> raw{};
        VideoOutOutputStatus withVrr{};
        check(sceVideoOutGetOutputStatusWithVrr(handle, raw.data()) == 0, "the VRR status was not returned");
        std::memcpy(&withVrr, raw.data(), sizeof(withVrr));
        check(withVrr.resolution == expected,(std::string("the override ") + value + " did not reach the VRR status").c_str());
    }
    for (const char* value : {"1920", "1920x", "x1080", "0x1080", "1920x0", "1920x1080x2", " 1920x1080", "1920x1080 ", "-1920x1080", "1920*1080", "4294967296x1080", "high"}) {
        setOutputResolution(value);
        const auto message = expectFailure([&] { reported(); });
        check(message.find("APS5_OUTPUT_RESOLUTION") != std::string::npos && message.find(value) != std::string::npos, (std::string("the malformed value ") + value + " was not rejected by name").c_str());
    }
    setOutputResolution("");
    check(reported() == following, "clearing the override did not restore the display's resolution");
    sceVideoOutClose(handle);
    LibcRunShutdown_nid_postfix();
}

}

#ifdef __APPLE__
extern "C" [[noreturn]] void Aps5StartGuest_nid_no_patch(void (*entry)(void*, void*), void* block);
#endif

int runTests(int argc, char** argv) {
    VideoOutTestEnvironment environment(argc == 2 && std::string_view(argv[1]) == "ps4_initial_status");
#ifdef _WIN32
    const bool wantsDisplay = !(argc == 2 && std::string(argv[1]) == "unavailable");
    if (wantsDisplay && std::getenv("ANYPS5_REQUIRE_DISPLAY") == nullptr) {
        if (SDL_InitSubSystem(SDL_INIT_VIDEO) != 0) {
            std::printf("skipped, no display or Vulkan device: SDL video driver: %s\n", SDL_GetError());
            return 77;
        }
        SDL_Window* probe = SDL_CreateWindow("", SDL_WINDOWPOS_UNDEFINED, SDL_WINDOWPOS_UNDEFINED, 64, 64, SDL_WINDOW_VULKAN);
        if (probe == nullptr) {
            std::printf("skipped, no display or Vulkan device: %s\n", SDL_GetError());
            return 77;
        }
        SDL_DestroyWindow(probe);
    }
#endif
    if (argc == 2 && std::string_view(argv[1]).starts_with("linear_") && cpuFlipsQueue()) {
        std::puts("skipped, CPU flips wait in queue 0 here, and a vblank wait knows a flip only once it is ready");
        return 77;
    }
    try {
        if (argc == 2 && std::string(argv[1]) == "decode") testDecode();
        else if (argc == 2 && std::string(argv[1]) == "controls") testControls();
        else if (argc == 2 && std::string(argv[1]) == "present") testPresentation();
        else if (argc == 2 && std::string(argv[1]) == "backtoback") testBackToBack();
        else if (argc == 2 && std::string(argv[1]) == "fps_limit") testFrameLimit();
        else if (argc == 2 && std::string(argv[1]) == "backlog") testFlipBacklog();
        else if (argc == 2 && std::string(argv[1]) == "linear_pacing") testLinearVblankPacing();
        else if (argc == 2 && std::string(argv[1]) == "linear_wait") testLinearWaitBesideFlips();
        else if (argc == 2 && std::string(argv[1]) == "linear_overlay") testLinearOverlayWait();
        else if (argc == 2 && std::string(argv[1]) == "linear_thread_end") testLinearWaitAfterThreadEnd();
        else if (argc == 2 && std::string(argv[1]) == "paced_backlog") testVblankPacedBacklog();
        else if (argc == 2 && std::string(argv[1]) == "queued_interval") testQueuedFlipInterval();
        else if (argc == 2 && std::string(argv[1]) == "dcc") testCompressedPresentation();
        else if (argc == 2 && std::string(argv[1]) == "pacing") testReleaseVblank();
        else if (argc == 2 && std::string(argv[1]) == "aftergpu") testFlipAfterGpuWork();
        else if (argc == 2 && std::string(argv[1]) == "unavailable") testUnavailable();
        else if (argc == 2 && std::string(argv[1]) == "labels") testLabels(true);
        else if (argc == 2 && std::string(argv[1]) == "labels_main") testLabels(false);
        else if (argc == 2 && std::string(argv[1]) == "reopen_unrelated") testReopenUnrelated();
        else if (argc == 2 && std::string(argv[1]) == "reopen_wait_unrelated") testReopenMemoryWait(false);
        else if (argc == 2 && std::string(argv[1]) == "reopen_wait_chained") testReopenMemoryWait(false, true);
        else if (argc == 2 && std::string(argv[1]) == "reopen_wait_label") testReopenMemoryWait(true);
        else if (argc == 2 && std::string(argv[1]) == "onedevice") testOneDevice();
        else if (argc == 2 && std::string(argv[1]) == "unopened") testUnopenedEventRegistration();
        else if (argc == 2 && std::string(argv[1]) == "eop_aftergpu") testFlipAfterGpuWork(true);
        else if (argc == 2 && std::string(argv[1]) == "eop_wait") testEopRenderingWait();
        else if (argc == 2 && std::string(argv[1]) == "eop") testEop(true);
        else if (argc == 2 && std::string(argv[1]) == "eop_main") testEop(false);
        else if (argc == 2 && std::string(argv[1]) == "overlay") testOverlay();
        else if (argc == 2 && std::string(argv[1]) == "padstatus") testPadStatus();
        else if (argc == 2 && std::string(argv[1]) == "deferred") testDeferredBuffer();
        else if (argc == 2 && std::string(argv[1]) == "unregistered") testUnregisteredBuffer();
        else if (argc == 2 && std::string(argv[1]) == "ps4") testPs4Buffers();
        else if (argc == 2 && std::string(argv[1]) == "ps4_initial_status") testPs4InitialStatus();
        else if (argc == 2 && std::string(argv[1]) == "cpuflip") testCpuFlipOrder();
        else if (argc == 2 && std::string(argv[1]) == "resolution") testOutputResolution();
        else if (argc == 2 && std::string(argv[1]) == "resolution_override") testOutputResolutionOverride();
        else if (argc == 2 && std::string(argv[1]) == "fresh") testFreshHandleCalls();
        else if (argc == 2 && std::string(argv[1]) == "hostpause") testHostPause();
        else if (argc == 2 && std::string(argv[1]) == "flipmaster") testFlipMaster();
        else testLifetime(argc == 2 && std::string(argv[1]) == "reopen");
        std::puts("VideoOut flip tests passed");
        return 0;
    } catch (const std::exception& error) {
        std::fprintf(stderr, "%s\n", error.what());
        try { LibcRunShutdown_nid_postfix(); }
        catch (const std::exception& shutdown) { std::fprintf(stderr, "shutdown: %s\n", shutdown.what()); }
        const std::string what = error.what();
        const bool noVulkanDevice = dynamic_cast<const AgcDriver::VulkanUnavailable*>(&error) != nullptr ||
            what.rfind("Vulkan: no Vulkan 1.1", 0) == 0 || what.rfind("Vulkan loader: ", 0) == 0;
        const bool noVulkanWindow = noVulkanDevice || what.find("Vulkan support") != std::string::npos || (what.starts_with("DisplayWindow: ") && what.find("Vulkan") != std::string::npos);
        if (noVulkanWindow && !std::getenv("ANYPS5_REQUIRE_DISPLAY")) {
            std::printf("skipped, no display or Vulkan device: %s\n", error.what());
            return 77;
        }
        return 1;
    }
}

int main(int argc, char** argv) {
#ifdef __APPLE__
    static_cast<void>(argc);
    static_cast<void>(argv);
    Aps5StartGuest_nid_no_patch([](void*, void*) { std::exit(runTests(*_NSGetArgc(), *_NSGetArgv())); }, nullptr);
#else
    return runTests(argc, argv);
#endif
}
