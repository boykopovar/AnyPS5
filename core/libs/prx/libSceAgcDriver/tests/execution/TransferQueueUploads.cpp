#include "prx/libSceAgcDriver/Execution/include/GuestMemory.hpp"
#include "prx/libSceAgcDriver/Execution/include/VulkanDevice.hpp"
#include "prx/libSceAgcDriver/Graphics/include/Recorder.hpp"
#include "prx/libSceAgcDriver/Graphics/include/Resources.hpp"
#include "prx/libSceAgcDriver/Graphics/include/RuntimeSwitches.hpp"
#include "prx/libc/include/GuestAllocations.hpp"
#include "VulkanTestDevice.hpp"
#include "BatchHold.hpp"
#include "../WatchedBlock.hpp"
#include <array>
#include <chrono>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <iostream>
#include <memory>
#include <mutex>
#include <stdexcept>
#include <string>
#include <string_view>
#include <span>
#include <thread>
#include <vector>

namespace {

using namespace AgcDriver::Graphics;

void Require(bool condition, const std::string& message) {
    if (!condition) throw std::runtime_error(message);
}

constexpr std::uint8_t Unread = 0xcd;

std::shared_ptr<Buffer> readerCopy(const Context& context, Recorder& recorder, const std::shared_ptr<Buffer>& source, std::size_t bytes) {
    auto readback = std::make_shared<Buffer>(context, bytes, VK_BUFFER_USAGE_TRANSFER_DST_BIT);
    std::memset(readback->Bytes().data(), Unread, bytes);
    const auto commands = recorder.Commands();
    CopyBuffer(context, commands, source->Handle(), 0, readback->Handle(), 0, bytes);
    RecordMemoryBarrier(context, commands, VK_PIPELINE_STAGE_TRANSFER_BIT, VK_PIPELINE_STAGE_HOST_BIT, VK_ACCESS_TRANSFER_WRITE_BIT, VK_ACCESS_HOST_READ_BIT);
    recorder.Keep(source);
    recorder.Keep(readback);
    return readback;
}

bool holds(const std::shared_ptr<Buffer>& buffer, const std::vector<std::uint8_t>& expected) {
    return std::memcmp(buffer->Bytes().data(), expected.data(), expected.size()) == 0;
}

bool unread(const std::shared_ptr<Buffer>& buffer, std::size_t bytes) {
    const auto held = buffer->Bytes();
    for (std::size_t i = 0; i < bytes; ++i) {
        if (held[i] != std::byte{Unread}) return false;
    }
    return true;
}

std::vector<std::uint8_t> pattern(std::size_t bytes, std::uint32_t seed) {
    std::vector<std::uint8_t> values(bytes);
    std::uint32_t state = seed;
    for (auto& value : values) {
        state = state * 1664525u + 1013904223u;
        value = static_cast<std::uint8_t>(state >> 24u);
        if (value == Unread) value = 0;
    }
    return values;
}

void heldUploadPrecedesReader(AgcDriver::VulkanDevice& device, Recorder& recorder) {
    const auto context = device.graphicsContext();
    constexpr std::size_t bytes = 4u << 20u;
    const auto expected = pattern(bytes, 0x21u);
    auto host = std::make_shared<Buffer>(context, bytes, VK_BUFFER_USAGE_VERTEX_BUFFER_BIT | VK_BUFFER_USAGE_TRANSFER_SRC_BIT);
    std::memcpy(host->Bytes().data(), expected.data(), bytes);
    auto mirror = Buffer::WithinDeviceLocalHeadroom(context, bytes, VK_BUFFER_USAGE_VERTEX_BUFFER_BIT | VK_BUFFER_USAGE_INDEX_BUFFER_BIT | VK_BUFFER_USAGE_TRANSFER_SRC_BIT | VK_BUFFER_USAGE_TRANSFER_DST_BIT);
    Require(mirror != nullptr, "no device-local memory for the upload");
    BatchHold gate(context.device);
    const auto before = Recorder::TransferCounts();
    std::shared_ptr<Buffer> readback;
    {
        std::lock_guard gpu(AgcDriver::GuestMemory::GpuMutex());
        gate.ArmTransfer(recorder);
        Require(recorder.CopyOnTransferQueue(*host, *mirror, bytes, VK_PIPELINE_STAGE_VERTEX_INPUT_BIT | VK_PIPELINE_STAGE_TRANSFER_BIT), "the upload was not recorded on the transfer queue");
        recorder.Keep(host);
        recorder.Keep(mirror);
        readback = readerCopy(context, recorder, mirror, bytes);
        recorder.Submit();
    }
    const auto after = Recorder::TransferCounts();
    Require(after.submits == before.submits + 1 && after.copies == before.copies + 1 && after.bytes == before.bytes + bytes, "the upload did not make exactly one transfer submission");
    std::this_thread::sleep_for(std::chrono::milliseconds(200));
    Require(unread(readback, bytes), "a reader on the main queue ran before the held transfer-queue upload it reads");
    Require(gate.Release() == VK_SUCCESS, "cannot release the transfer hold");
    {
        std::lock_guard gpu(AgcDriver::GuestMemory::GpuMutex());
        recorder.Sync();
    }
    Require(holds(readback, expected), "the reader after a transfer-queue upload did not see the uploaded bytes");
}

Recorder::LaneBuffer lane(const std::shared_ptr<Buffer>& buffer) {
    return {buffer->Handle(), buffer->Memory(), buffer->Size(), false, buffer->MemoryOffset()};
}

struct CopyBackScene {
    std::vector<std::uint8_t> expected;
    std::vector<std::uint8_t> guest;
    std::shared_ptr<Buffer> staging;
    std::shared_ptr<Buffer> written;
    std::shared_ptr<Buffer> destination;
    std::pair<std::uint64_t, std::uint64_t> range;
};

CopyBackScene copyBackScene(const Context& context, std::size_t bytes, std::uint32_t seed) {
    CopyBackScene scene;
    scene.expected = pattern(bytes, seed);
    scene.guest.resize(bytes);
    scene.staging = std::make_shared<Buffer>(context, bytes, VK_BUFFER_USAGE_TRANSFER_SRC_BIT);
    std::memcpy(scene.staging->Bytes().data(), scene.expected.data(), bytes);
    scene.written = Buffer::WithinDeviceLocalHeadroom(context, bytes, VK_BUFFER_USAGE_TRANSFER_SRC_BIT | VK_BUFFER_USAGE_TRANSFER_DST_BIT);
    Require(scene.written != nullptr, "no device-local memory for the copy-back source");
    scene.destination = std::make_shared<Buffer>(context, bytes, VK_BUFFER_USAGE_TRANSFER_SRC_BIT | VK_BUFFER_USAGE_TRANSFER_DST_BIT);
    std::memset(scene.destination->Bytes().data(), Unread, bytes);
    const auto address = reinterpret_cast<std::uint64_t>(scene.guest.data());
    scene.range = {address, address + bytes};
    return scene;
}

void recordWriterAndCopyBack(const Context& context, Recorder& recorder, const CopyBackScene& scene) {
    const auto bytes = scene.expected.size();
    const auto commands = recorder.Commands();
    CopyBuffer(context, commands, scene.staging->Handle(), 0, scene.written->Handle(), 0, bytes);
    RecordMemoryBarrier(context, commands, VK_PIPELINE_STAGE_TRANSFER_BIT, VK_PIPELINE_STAGE_TRANSFER_BIT, VK_ACCESS_TRANSFER_WRITE_BIT, VK_ACCESS_TRANSFER_READ_BIT | VK_ACCESS_TRANSFER_WRITE_BIT);
    recorder.Keep(scene.staging);
    recorder.Keep(scene.destination);
    const VkBufferCopy region{0, 0, bytes};
    const std::array<std::pair<std::uint64_t, std::uint64_t>, 1> ranges{scene.range};
    Require(recorder.CopyBackAfterBatch(lane(scene.written), lane(scene.destination), std::span(&region, 1), ranges, scene.written), "the copy-back was not recorded on the transfer queue");
    recorder.NoteStampedWrites(ranges);
}

void copyBackFollowsLastWriter(AgcDriver::VulkanDevice& device, Recorder& recorder) {
    const auto context = device.graphicsContext();
    constexpr std::size_t bytes = 1u << 20u;
    const auto scene = copyBackScene(context, bytes, 0x61u);
    BatchHold gate(context.device);
    const auto before = Recorder::TransferCounts();
    {
        std::lock_guard gpu(AgcDriver::GuestMemory::GpuMutex());
        gate.Arm(recorder);
        recordWriterAndCopyBack(context, recorder, scene);
        recorder.Submit();
    }
    const auto after = Recorder::TransferCounts();
    Require(after.copyBacks == before.copyBacks + 1 && after.copyBackBytes == before.copyBackBytes + bytes && after.submits == before.submits + 1, "the copy-back did not make exactly one transfer submission");
    std::this_thread::sleep_for(std::chrono::milliseconds(200));
    Require(unread(scene.destination, bytes), "the copy-back ran before the held batch that writes its range");
    {
        std::lock_guard gpu(AgcDriver::GuestMemory::GpuMutex());
        Require(!recorder.PendingWriteSettled(scene.range.first, bytes), "the range of a copy-back behind a held writer reads as settled");
    }
    Require(gate.Release() == VK_SUCCESS, "cannot release the batch hold");
    {
        std::lock_guard gpu(AgcDriver::GuestMemory::GpuMutex());
        recorder.Sync();
        Require(recorder.PendingWriteSettled(scene.range.first, bytes), "the range is still pending after a sync");
    }
    Require(holds(scene.destination, scene.expected), "the copy-back did not carry the bytes of the batch that wrote the range");
}

void laterUsersWaitForCopyBack(AgcDriver::VulkanDevice& device, Recorder& recorder) {
    const auto context = device.graphicsContext();
    constexpr std::size_t bytes = 1u << 20u;
    const auto scene = copyBackScene(context, bytes, 0x62u);
    BatchHold gate(context.device);
    const auto before = Recorder::TransferCounts();
    std::uint64_t writer = 0;
    {
        std::lock_guard gpu(AgcDriver::GuestMemory::GpuMutex());
        gate.ArmTransfer(recorder);
        recordWriterAndCopyBack(context, recorder, scene);
        writer = recorder.SubmitAndEpoch();
    }
    Require(recorder.HasTimeline() && writer != 0, "the writer batch has no timeline serial to wait for");
    Require(recorder.WaitSerialFor(writer, 10'000'000'000ull), "the main-queue writer did not finish while its copy-back was held");
    std::shared_ptr<Buffer> readback;
    {
        std::lock_guard gpu(AgcDriver::GuestMemory::GpuMutex());
        Require(!recorder.Reap(), "a batch whose copy-back is held was retired");
        Require(!recorder.PendingWriteSettled(scene.range.first, bytes), "the range of a held copy-back reads as settled after its batch ran");
        recorder.NotePendingRead(scene.range.first, bytes, Recorder::ReadKind::GpuCopy);
        readback = readerCopy(context, recorder, scene.destination, bytes);
        recorder.Submit();
    }
    Require(Recorder::TransferCounts().copyBackWaits == before.copyBackWaits + 1, "the batch reading a copy-back range did not wait for it");
    std::this_thread::sleep_for(std::chrono::milliseconds(200));
    Require(unread(readback, bytes), "a later batch read the copy-back range before the held copy-back");
    Require(gate.Release() == VK_SUCCESS, "cannot release the transfer hold");
    {
        std::lock_guard gpu(AgcDriver::GuestMemory::GpuMutex());
        recorder.Sync();
    }
    Require(holds(scene.destination, scene.expected), "the held copy-back did not land");
    Require(holds(readback, scene.expected), "the later reader did not see the copied-back bytes");
}

void landedCopyBackStillImported(AgcDriver::VulkanDevice& device, Recorder& recorder) {
    const auto context = device.graphicsContext();
    constexpr std::size_t bytes = 1u << 20u;
    const auto scene = copyBackScene(context, bytes, 0x64u);
    {
        std::lock_guard gpu(AgcDriver::GuestMemory::GpuMutex());
        recordWriterAndCopyBack(context, recorder, scene);
        recorder.Sync();
    }
    Require(holds(scene.destination, scene.expected), "the copy-back did not land");
    const auto before = Recorder::TransferCounts();
    std::shared_ptr<Buffer> readback;
    {
        std::lock_guard gpu(AgcDriver::GuestMemory::GpuMutex());
        recorder.NotePendingRead(scene.range.first, bytes, Recorder::ReadKind::GpuCopy);
        readback = readerCopy(context, recorder, scene.destination, bytes);
        recorder.Submit();
        Require(Recorder::TransferCounts().copyBackImports == before.copyBackImports + 1, "the first batch after a landed copy-back did not take its dependency on the transfer queue");
        Require(Recorder::TransferCounts().copyBackWaits == before.copyBackWaits, "a landed copy-back counted as one the batch had to wait for");
        recorder.Sync();
    }
    Require(holds(readback, scene.expected), "the reader of a landed copy-back did not see its bytes");
}

struct ReleaseOnExit {
    BatchHold& gate;
    ~ReleaseOnExit() { static_cast<void>(gate.Release()); }
};

bool throws(const auto& action) {
    try {
        action();
    } catch (const std::runtime_error&) {
        return true;
    }
    return false;
}

void failedCopyBackSubmitKeepsBatch(AgcDriver::VulkanDevice& device) {
    const auto context = device.graphicsContext();
    constexpr std::size_t bytes = 1u << 20u;
    const auto scene = copyBackScene(context, bytes, 0x65u);
    BatchHold gate(context.device);
    Recorder recorder(context, true);
    const ReleaseOnExit release{gate};
    const auto before = Recorder::TransferCounts();
    {
        std::lock_guard gpu(AgcDriver::GuestMemory::GpuMutex());
        gate.Arm(recorder);
        recordWriterAndCopyBack(context, recorder, scene);
        Recorder::FailNextCopyBackSubmitsForTest(1);
        bool failed = false;
        try {
            recorder.Submit();
        } catch (const std::runtime_error&) {
            failed = true;
        }
        Recorder::FailNextCopyBackSubmitsForTest(0);
        Require(failed, "a failed copy-back submission did not reach the caller");
        Require(!recorder.PendingWriteSettled(scene.range.first, bytes), "the held batch whose copy-back failed is no longer tracked");
    }
    Require(Recorder::TransferCounts().submits == before.submits, "a failed copy-back submission was counted");
    Require(gate.Release() == VK_SUCCESS, "cannot release the batch hold");
    {
        std::lock_guard gpu(AgcDriver::GuestMemory::GpuMutex());
        Require(throws([&] { recorder.Sync(); }), "a sync after a failed copy-back submission reported the publish as complete");
        Require(throws([&] { recorder.Sync(); }), "a second sync after a failed copy-back submission reported success");
    }
    Require(unread(scene.destination, bytes), "a copy-back that was never submitted wrote its destination");
}

struct DeviceFaults {
    static inline PFN_vkGetDeviceProcAddr real = nullptr;
    static inline PFN_vkQueueSubmit queueSubmit = nullptr;
    static inline bool failWaits = false;
    static inline bool oversize = false;
    static inline bool failIdleAfterDrain = false;
    static inline bool failMainSubmit = false;
    static inline VkQueue mainQueue = VK_NULL_HANDLE;

    static VKAPI_ATTR void VKAPI_CALL requirements(VkDevice device, VkBuffer buffer, VkMemoryRequirements* result) {
        reinterpret_cast<PFN_vkGetBufferMemoryRequirements>(real(device, "vkGetBufferMemoryRequirements"))(device, buffer, result);
        result->size += 1ull << 30u;
    }

    static VKAPI_ATTR VkResult VKAPI_CALL wait(VkDevice, const VkSemaphoreWaitInfo*, std::uint64_t) { return VK_ERROR_OUT_OF_HOST_MEMORY; }

    static VKAPI_ATTR VkResult VKAPI_CALL idle(VkDevice) { return VK_ERROR_OUT_OF_HOST_MEMORY; }

    static VKAPI_ATTR VkResult VKAPI_CALL drainThenFail(VkDevice device) {
        reinterpret_cast<PFN_vkDeviceWaitIdle>(real(device, "vkDeviceWaitIdle"))(device);
        return VK_ERROR_OUT_OF_HOST_MEMORY;
    }

    static VKAPI_ATTR VkResult VKAPI_CALL submit(VkQueue queue, std::uint32_t count, const VkSubmitInfo* submissions, VkFence fence) {
        if (failMainSubmit && queue == mainQueue) return VK_ERROR_OUT_OF_HOST_MEMORY;
        return queueSubmit(queue, count, submissions, fence);
    }

    static VKAPI_ATTR PFN_vkVoidFunction VKAPI_CALL resolve(VkDevice device, const char* name) {
        if (failWaits && std::string_view(name) == "vkWaitSemaphoresKHR") return reinterpret_cast<PFN_vkVoidFunction>(&wait);
        if (failWaits && std::string_view(name) == "vkDeviceWaitIdle") return reinterpret_cast<PFN_vkVoidFunction>(&idle);
        if (failIdleAfterDrain && std::string_view(name) == "vkDeviceWaitIdle") return reinterpret_cast<PFN_vkVoidFunction>(&drainThenFail);
        if (oversize && std::string_view(name) == "vkGetBufferMemoryRequirements") return reinterpret_cast<PFN_vkVoidFunction>(&requirements);
        if (std::string_view(name) == "vkQueueSubmit") {
            queueSubmit = reinterpret_cast<PFN_vkQueueSubmit>(real(device, name));
            return reinterpret_cast<PFN_vkVoidFunction>(&submit);
        }
        return real(device, name);
    }

    static Context Wrap(Context context) {
        real = context.deviceProc;
        mainQueue = context.queue;
        context.deviceProc = &resolve;
        return context;
    }
};

void failedCopyBackWaitKeepsOwners(AgcDriver::VulkanDevice& device, bool teardownIdleFails) {
    const auto context = device.graphicsContext();
    constexpr std::size_t bytes = 1u << 20u;
    auto scene = copyBackScene(context, bytes, 0x66u);
    const std::weak_ptr<Buffer> source = scene.written;
    BatchHold gate(context.device);
    {
        Recorder recorder(DeviceFaults::Wrap(context), true);
        const ReleaseOnExit release{gate};
        std::uint64_t writer = 0;
        {
            std::lock_guard gpu(AgcDriver::GuestMemory::GpuMutex());
            gate.ArmTransfer(recorder);
            recordWriterAndCopyBack(context, recorder, scene);
            writer = recorder.SubmitAndEpoch();
        }
        scene.written.reset();
        Require(recorder.WaitSerialFor(writer, 10'000'000'000ull), "the main-queue writer did not finish while its copy-back was held");
        {
            std::lock_guard gpu(AgcDriver::GuestMemory::GpuMutex());
            DeviceFaults::failWaits = true;
            const bool failed = throws([&] { recorder.Sync(); });
            DeviceFaults::failWaits = false;
            Require(failed, "a failed copy-back wait did not reach the caller");
            Require(!recorder.PendingWriteSettled(scene.range.first, bytes), "the range of a stranded copy-back reads as settled");
            Require(recorder.PendingWriteOverlaps(scene.range.first, bytes), "the range of a stranded copy-back is no longer tracked as pending");
            Require(throws([&] { recorder.SyncThrough(scene.range.first, bytes); }), "a sync over a stranded copy-back reported success");
        }
        Require(!source.expired(), "the copy-back source was destroyed while the copy-back may still run");
        Require(gate.Release() == VK_SUCCESS, "cannot release the transfer hold");
        DeviceFaults::failIdleAfterDrain = teardownIdleFails;
    }
    DeviceFaults::failIdleAfterDrain = false;
    if (teardownIdleFails) {
        Require(!source.expired(), "the copy-back source was destroyed although the teardown idle failed");
        Recorder::ReleaseAbandonedOwnersForTest();
    }
    Require(source.expired(), "the copy-back source was still kept after its recorder was destroyed");
}

void failedDiscardKeepsUploadOwners(AgcDriver::VulkanDevice& device) {
    const auto context = device.graphicsContext();
    constexpr std::size_t bytes = 65536;
    auto host = std::make_shared<Buffer>(context, bytes, VK_BUFFER_USAGE_TRANSFER_SRC_BIT);
    auto mirror = std::make_shared<Buffer>(context, bytes, VK_BUFFER_USAGE_TRANSFER_DST_BIT);
    const std::weak_ptr<Buffer> source = host;
    BatchHold gate(context.device);
    {
        Recorder recorder(DeviceFaults::Wrap(context), true);
        const ReleaseOnExit release{gate};
        {
            std::lock_guard gpu(AgcDriver::GuestMemory::GpuMutex());
            gate.ArmTransfer(recorder);
            Require(recorder.CopyOnTransferQueue(*host, *mirror, bytes, VK_PIPELINE_STAGE_TRANSFER_BIT), "the upload was not recorded on the transfer queue");
            recorder.Keep(std::move(host));
            recorder.Keep(mirror);
            DeviceFaults::failMainSubmit = true;
            DeviceFaults::failWaits = true;
            const bool failed = throws([&] { recorder.Submit(); });
            DeviceFaults::failMainSubmit = false;
            DeviceFaults::failWaits = false;
            Require(failed, "a failed main-queue submission did not reach the caller");
        }
        Require(!source.expired(), "the upload source was destroyed while the upload may still run");
        Require(gate.Release() == VK_SUCCESS, "cannot release the transfer hold");
    }
    Require(source.expired(), "the upload source was still kept after its recorder was destroyed");
}

void oversizedAliasRefused(AgcDriver::VulkanDevice& device) {
    const auto context = device.graphicsContext();
    constexpr std::size_t bytes = 65536;
    auto host = std::make_shared<Buffer>(context, bytes, VK_BUFFER_USAGE_TRANSFER_SRC_BIT);
    auto mirror = std::make_shared<Buffer>(context, bytes, VK_BUFFER_USAGE_TRANSFER_DST_BIT);
    Recorder recorder(DeviceFaults::Wrap(context), true);
    const auto before = Recorder::TransferCounts();
    std::lock_guard gpu(AgcDriver::GuestMemory::GpuMutex());
    DeviceFaults::oversize = true;
    const bool recorded = recorder.CopyOnTransferQueue(*host, *mirror, bytes, VK_PIPELINE_STAGE_TRANSFER_BIT);
    DeviceFaults::oversize = false;
    Require(!recorded && Recorder::TransferCounts().refused == before.refused + 1, "an alias larger than its allocation was bound");
}

void noCopyBackLane(AgcDriver::VulkanDevice& device, Recorder& recorder) {
    const auto context = device.graphicsContext();
    Require(!recorder.CopyBackLane(), "a copy-back lane without a transfer lane");
    constexpr std::size_t bytes = 65536;
    const auto scene = copyBackScene(context, bytes, 0x63u);
    const auto before = Recorder::TransferCounts();
    const VkBufferCopy region{0, 0, bytes};
    const std::array<std::pair<std::uint64_t, std::uint64_t>, 1> ranges{scene.range};
    std::lock_guard gpu(AgcDriver::GuestMemory::GpuMutex());
    Require(!recorder.CopyBackAfterBatch(lane(scene.written), lane(scene.destination), std::span(&region, 1), ranges, scene.written), "a copy-back was recorded without a copy-back lane");
    Require(Recorder::TransferCounts().copyBacks == before.copyBacks, "a copy-back was counted without a copy-back lane");
}

void mirroredInputs(AgcDriver::VulkanDevice& device, Recorder& recorder, bool transferQueue) {
    using Use = Recorder::SnapshotUse;
    const auto context = device.graphicsContext();
    if (!Recorder::DrawInputMirrors() || !context.HostMemoryType(~0u)) {
        std::puts("draw input mirrors are off on this device: mirrored inputs not tested");
        return;
    }
    constexpr std::size_t bytes = 65536;
    void* block = AllocateWatched(bytes, 65536);
    if (block == nullptr) {
        std::puts("write watching unavailable: mirrored inputs not tested");
        return;
    }
    struct Release {
        void* block;
        ~Release() { ReleaseWatched(block, bytes); }
    } release{block};
    const auto expected = pattern(bytes, transferQueue ? 0x51u : 0x52u);
    std::memcpy(block, expected.data(), bytes);
    const auto address = reinterpret_cast<std::uint64_t>(block);
    const auto generation = AgcDriver::GuestMemory::CollectWrites(address, bytes);
    Require(generation != 0, "the watched block has no generation");
    const auto registry = GuestAllocations::GuestAllocationsGeneration_nid_postfix();
    const auto before = Recorder::TransferCounts();
    std::vector<std::shared_ptr<Buffer>> readbacks;
    constexpr std::size_t inputs = 4;
    constexpr std::size_t span = bytes / inputs;
    {
        std::lock_guard gpu(AgcDriver::GuestMemory::GpuMutex());
        for (std::size_t input = 0; input < inputs; ++input) {
            const auto at = address + input * span;
            auto host = std::make_shared<Buffer>(context, span, VK_BUFFER_USAGE_VERTEX_BUFFER_BIT | VK_BUFFER_USAGE_TRANSFER_SRC_BIT);
            std::memcpy(host->Bytes().data(), reinterpret_cast<const void*>(at), span);
            recorder.KeepDrawSnapshot(at, span, generation, registry, host, Use::Vertex);
            const auto mirror = recorder.ReusableDrawSnapshot(at, span, Use::Vertex, nullptr, 0, nullptr, 0, nullptr, true);
            Require(mirror != nullptr && mirror != host && !mirror->Mapped(), "a reused draw input came back without its device-local mirror");
            if (!transferQueue) RecordMemoryBarrier(context, recorder.Commands(), VK_PIPELINE_STAGE_TRANSFER_BIT, VK_PIPELINE_STAGE_TRANSFER_BIT, VK_ACCESS_TRANSFER_WRITE_BIT, VK_ACCESS_TRANSFER_READ_BIT);
            readbacks.push_back(readerCopy(context, recorder, mirror, span));
        }
        recorder.Sync();
    }
    for (std::size_t input = 0; input < inputs; ++input) {
        const std::vector<std::uint8_t> part(expected.begin() + static_cast<std::ptrdiff_t>(input * span), expected.begin() + static_cast<std::ptrdiff_t>((input + 1) * span));
        Require(holds(readbacks[input], part), "mirror " + std::to_string(input) + " does not hold the bytes of its snapshot");
    }
    const auto after = Recorder::TransferCounts();
    if (transferQueue) {
        Require(after.copies == before.copies + inputs && after.submits == before.submits + 1, "the mirrors of one batch were not copied in one transfer-queue submission");
    } else {
        Require(after.copies == before.copies && after.submits == before.submits, "a mirror went to a transfer queue that the device does not have");
    }
}

}

int main([[maybe_unused]] int argc, [[maybe_unused]] char** argv) {
    try {
#ifndef _WIN32
        std::puts("skipped, the transfer queue is Windows only");
        return VulkanTestSkipped;
#else
        const bool fallback = argc == 2 && std::string_view(argv[1]) == "--fallback";
        if (argc > 2 || (argc == 2 && !fallback)) return 2;
        if (fallback) _putenv_s("APS5_TRANSFER_QUEUE_NONE", "1");
        RuntimeSwitches::Assign(RuntimeSwitch::TransferQueue, true);
        auto device = OpenVulkanTestDevice();
        if (device == nullptr) return VulkanTestSkipped;
        const auto context = device->graphicsContext();
        auto* recorder = Recorder::Active();
        Require(recorder != nullptr, "the device has no active recorder");
        if (fallback) {
            Require(context.transferQueue == VK_NULL_HANDLE && !recorder->TransferLane(), "APS5_TRANSFER_QUEUE_NONE left a transfer queue");
            mirroredInputs(*device, *recorder, false);
            noCopyBackLane(*device, *recorder);
            std::puts("transfer queue fallback tests passed");
            return 0;
        }
        if (context.transferQueue == VK_NULL_HANDLE) {
            std::puts("skipped, the device has no transfer-only queue family");
            return VulkanTestSkipped;
        }
        Require(context.transferFamily != context.queueFamily, "the transfer queue shares the main queue's family");
        Require(recorder->TransferLane(), "the recorder has no transfer lane although the device has a transfer queue");
        heldUploadPrecedesReader(*device, *recorder);
        mirroredInputs(*device, *recorder, true);
        Require(recorder->CopyBackLane(), "the recorder has no copy-back lane although it has a transfer lane");
        copyBackFollowsLastWriter(*device, *recorder);
        laterUsersWaitForCopyBack(*device, *recorder);
        landedCopyBackStillImported(*device, *recorder);
        failedCopyBackSubmitKeepsBatch(*device);
        failedCopyBackWaitKeepsOwners(*device, false);
        failedCopyBackWaitKeepsOwners(*device, true);
        failedDiscardKeepsUploadOwners(*device);
        oversizedAliasRefused(*device);
        RuntimeSwitches::Assign(RuntimeSwitch::TransferQueue, false);
        Require(!recorder->TransferLane(), "turning the switch off left the transfer lane on");
        mirroredInputs(*device, *recorder, false);
        noCopyBackLane(*device, *recorder);
        std::puts("transfer queue upload tests passed");
        return 0;
#endif
    } catch (const std::exception& error) {
        std::cerr << error.what() << '\n';
        return 1;
    }
}
