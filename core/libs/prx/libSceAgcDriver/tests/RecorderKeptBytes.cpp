#include <limits>
#include <stdexcept>
#include "prx/libSceAgcDriver/Graphics/include/Recorder.hpp"
#include "prx/libSceAgcDriver/Execution/include/GuestMemory.hpp"
#include <algorithm>
#include <array>
#include <cstdint>
#include <cstdio>
#include <deque>
#include <exception>
#include <iterator>
#include <map>
#include <memory>
#include <mutex>
#include <optional>
#include <random>
#include <set>
#include <string>
#include <string_view>
#include <chrono>
#include <thread>
#include <utility>
#include <vector>

using namespace AgcDriver::Graphics;

namespace {

int failures = 0;

void Expect(bool condition, const std::string& what) {
    if (condition) return;
    std::fprintf(stderr, "FAIL: %s\n", what.c_str());
    ++failures;
}

constexpr std::size_t Budget = Recorder::KeptBytesBudget;

struct MockDevice {
    std::uintptr_t next = 1;
    std::map<VkFence, bool> signaled;
    VkFence submittedFence = VK_NULL_HANDLE;
    std::uint64_t submits = 0;
    std::uint64_t fenceWaits = 0;
    std::uint64_t allocatedCommands = 0;
    std::uint64_t freedCommands = 0;
    VkResult endResult = VK_SUCCESS;
    VkResult submitResult = VK_SUCCESS;
    bool lostSubmissionPending = false;
    std::uint64_t idleWaits = 0;
    VkResult idleResult = VK_ERROR_DEVICE_LOST;
};

MockDevice mock;
std::vector<char> commandOrder;
std::vector<std::pair<VkPipelineStageFlags, VkAccessFlags>> barrierMasks;

VKAPI_ATTR VkResult VKAPI_CALL mockAllocateCommandBuffers(VkDevice, const VkCommandBufferAllocateInfo*, VkCommandBuffer* commands) {
    *commands = reinterpret_cast<VkCommandBuffer>(mock.next++);
    ++mock.allocatedCommands;
    return VK_SUCCESS;
}

VKAPI_ATTR void VKAPI_CALL mockFreeCommandBuffers(VkDevice, VkCommandPool, std::uint32_t count, const VkCommandBuffer*) {
    Expect(!mock.lostSubmissionPending, "command buffers were freed before the lost submission finished");
    mock.freedCommands += count;
}

VKAPI_ATTR VkResult VKAPI_CALL mockCreateFence(VkDevice, const VkFenceCreateInfo*, const VkAllocationCallbacks*, VkFence* fence) {
    *fence = reinterpret_cast<VkFence>(mock.next++);
    mock.signaled[*fence] = false;
    return VK_SUCCESS;
}

VKAPI_ATTR void VKAPI_CALL mockDestroyFence(VkDevice, VkFence fence, const VkAllocationCallbacks*) {
    Expect(!mock.lostSubmissionPending, "a fence was destroyed before the lost submission finished");
    mock.signaled.erase(fence);
}

VKAPI_ATTR VkResult VKAPI_CALL mockGetFenceStatus(VkDevice, VkFence fence) {
    return mock.signaled.at(fence) ? VK_SUCCESS : VK_NOT_READY;
}

VKAPI_ATTR VkResult VKAPI_CALL mockWaitForFences(VkDevice, std::uint32_t count, const VkFence* fences, VkBool32, std::uint64_t) {
    for (std::uint32_t i = 0; i < count; ++i) mock.signaled.at(fences[i]) = true;
    ++mock.fenceWaits;
    return VK_SUCCESS;
}

VKAPI_ATTR VkResult VKAPI_CALL mockResetFences(VkDevice, std::uint32_t count, const VkFence* fences) {
    Expect(!mock.lostSubmissionPending, "a fence was reset before the lost submission finished");
    for (std::uint32_t i = 0; i < count; ++i) mock.signaled.at(fences[i]) = false;
    return VK_SUCCESS;
}

VKAPI_ATTR VkResult VKAPI_CALL mockBeginCommandBuffer(VkCommandBuffer, const VkCommandBufferBeginInfo*) {
    return VK_SUCCESS;
}

VKAPI_ATTR VkResult VKAPI_CALL mockEndCommandBuffer(VkCommandBuffer) {
    return mock.endResult;
}

VKAPI_ATTR VkResult VKAPI_CALL mockQueueSubmit(VkQueue, std::uint32_t, const VkSubmitInfo*, VkFence fence) {
    ++mock.submits;
    mock.submittedFence = fence;
    if (mock.submitResult == VK_ERROR_DEVICE_LOST) mock.lostSubmissionPending = true;
    return mock.submitResult;
}

VKAPI_ATTR VkResult VKAPI_CALL mockDeviceWaitIdle(VkDevice) {
    ++mock.idleWaits;
    mock.lostSubmissionPending = false;
    return mock.idleResult;
}

VKAPI_ATTR void VKAPI_CALL mockCmdUpdateBuffer(VkCommandBuffer, VkBuffer, VkDeviceSize, VkDeviceSize, const void*) { commandOrder.push_back('U'); }
VKAPI_ATTR void VKAPI_CALL mockCmdPipelineBarrier(VkCommandBuffer, VkPipelineStageFlags, VkPipelineStageFlags dstStage, VkDependencyFlags, std::uint32_t memoryBarrierCount, const VkMemoryBarrier* memoryBarriers, std::uint32_t, const VkBufferMemoryBarrier*, std::uint32_t, const VkImageMemoryBarrier*) {
    commandOrder.push_back('B');
    barrierMasks.push_back({dstStage, memoryBarrierCount == 0 ? 0u : memoryBarriers[0].dstAccessMask});
}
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
    const auto it = table.find(name);
    return it == table.end() ? nullptr : it->second;
}

Context mockContext() {
    Context context{};
    context.device = reinterpret_cast<VkDevice>(mock.next++);
    context.queue = reinterpret_cast<VkQueue>(mock.next++);
    context.deviceProc = mockProc;
    return context;
}

void OpenBatchUnderBudget() {
    mock = MockDevice{};
    std::lock_guard gpu(AgcDriver::GuestMemory::GpuMutex());
    Recorder recorder(mockContext());
    recorder.Keep(std::make_shared<int>(0));
    recorder.Keep(std::make_shared<int>(1), Budget - 1);
    recorder.BoundKeptBytes();
    Expect(recorder.Recording() && recorder.Submissions() == 0 && mock.submits == 0, "a batch keeping one byte less than the budget was submitted");
    recorder.Keep(std::make_shared<int>(2), 1);
    recorder.BoundKeptBytes();
    Expect(!recorder.Recording() && recorder.Submissions() == 1 && mock.submits == 1, "the open batch was not submitted once its kept bytes reached the budget");
    Expect(recorder.InFlightKeptBytes() == Budget, "the submitted batch counts " + std::to_string(recorder.InFlightKeptBytes()) + " kept bytes in flight, not the budget");
    Expect(mock.fenceWaits == 0, "the recorder waited for a batch with one budget in flight");
    recorder.Sync();
    Expect(recorder.InFlightKeptBytes() == 0, "a synced recorder still counts " + std::to_string(recorder.InFlightKeptBytes()) + " kept bytes in flight");
}

void KeepCountsBytesOfARetainedOwner() {
    mock = MockDevice{};
    std::lock_guard gpu(AgcDriver::GuestMemory::GpuMutex());
    Recorder recorder(mockContext());
    auto object = std::make_shared<int>(1);
    recorder.Keep(object);
    recorder.Keep(object, 100);
    recorder.Keep(object, 20);
    Expect(object.use_count() == 2, "a batch kept one owner " + std::to_string(object.use_count() - 1) + " times");
    auto other = std::shared_ptr<int>(object.get(), [](int*) {});
    recorder.Keep(other, 3);
    Expect(other.use_count() == 2, "Keep dropped a second owner at the same address");
    recorder.Keep(nullptr, 1000);
    recorder.Submit();
    Expect(recorder.InFlightKeptBytes() == 123, "the batch counts " + std::to_string(recorder.InFlightKeptBytes()) + " kept bytes, not the bytes of every Keep");
    recorder.Sync();
}

void InFlightWithinTwiceTheBudget() {
    mock = MockDevice{};
    std::lock_guard gpu(AgcDriver::GuestMemory::GpuMutex());
    Recorder recorder(mockContext());
    std::vector<std::weak_ptr<int>> batches;
    for (int batch = 0; batch < 6; ++batch) {
        auto object = std::make_shared<int>(batch);
        batches.push_back(object);
        recorder.Keep(std::move(object), Budget / 2);
        recorder.Keep(std::make_shared<int>(batch), Budget / 2);
        recorder.BoundKeptBytes();
        Expect(recorder.InFlightKeptBytes() <= 2 * Budget, "batch " + std::to_string(batch) + " left " + std::to_string(recorder.InFlightKeptBytes()) + " kept bytes in flight, more than twice the budget");
    }
    Expect(recorder.Submissions() == 6, "six budget batches made " + std::to_string(recorder.Submissions()) + " submissions");
    Expect(recorder.InFlightBatches() == 2 && recorder.InFlightKeptBytes() == 2 * Budget, "the newest two batches are not the ones in flight");
    Expect(mock.fenceWaits == 4, "the recorder waited for " + std::to_string(mock.fenceWaits) + " batches, not the four oldest");
    for (std::size_t batch = 0; batch < batches.size(); ++batch) {
        const bool released = batches[batch].expired();
        Expect(released == (batch < 4), "batch " + std::to_string(batch) + (released ? " released its kept objects while in flight" : " still holds its kept objects under the GPU mutex after the wait for it"));
    }
}

void SyncedWithinTwiceTheBudget() {
    mock = MockDevice{};
    std::lock_guard gpu(AgcDriver::GuestMemory::GpuMutex());
    Recorder recorder(mockContext());
    std::vector<std::weak_ptr<int>> batches;
    const auto alive = [&] { return std::count_if(batches.begin(), batches.end(), [](const auto& batch) { return !batch.expired(); }); };
    for (int batch = 0; batch < 6; ++batch) {
        auto object = std::make_shared<int>(batch);
        batches.push_back(object);
        recorder.Keep(std::move(object), Budget);
        recorder.BoundKeptBytes();
        recorder.Sync();
        Expect(alive() <= 2, "after batch " + std::to_string(batch) + ", " + std::to_string(alive()) + " synced budget batches still hold their kept objects under the GPU mutex");
    }
    Expect(recorder.Submissions() == 6 && recorder.InFlightKeptBytes() == 0, "six synced budget batches made " + std::to_string(recorder.Submissions()) + " submissions and left " + std::to_string(recorder.InFlightKeptBytes()) + " kept bytes in flight");
    Expect(!batches[4].expired() && !batches[5].expired(), "the newest two synced batches released their kept objects before the unlock");
}

void CountFollowsEveryPath() {
    mock = MockDevice{};
    std::lock_guard gpu(AgcDriver::GuestMemory::GpuMutex());
    Recorder recorder(mockContext());
    recorder.Keep(std::make_shared<int>(0), 3 * Budget);
    recorder.BoundKeptBytes();
    Expect(recorder.Submissions() == 1 && recorder.InFlightBatches() == 0 && recorder.InFlightKeptBytes() == 0, "a batch keeping three budgets was not submitted, waited for and released");
    recorder.Keep(std::make_shared<int>(1), Budget);
    recorder.Submit();
    Expect(recorder.InFlightKeptBytes() == Budget, "a plain Submit did not count the batch's kept bytes in flight");
    for (auto& [fence, signaled] : mock.signaled) signaled = true;
    Expect(recorder.Reap() && recorder.InFlightKeptBytes() == 0, "a reaped batch still counts " + std::to_string(recorder.InFlightKeptBytes()) + " kept bytes in flight");
}

void SubmittedWorkRunningFollowsTheLastBatch() {
    mock = MockDevice{};
    std::lock_guard gpu(AgcDriver::GuestMemory::GpuMutex());
    Recorder recorder(mockContext());
    Expect(!recorder.SubmittedWorkRunning(), "a recorder with nothing submitted reported running GPU work");
    recorder.Keep(std::make_shared<int>(0));
    Expect(!recorder.SubmittedWorkRunning(), "an open, unsubmitted batch counted as running GPU work");
    recorder.Submit();
    recorder.Keep(std::make_shared<int>(1));
    recorder.Submit();
    Expect(recorder.InFlightBatches() == 2 && recorder.SubmittedWorkRunning(), "two unfinished submitted batches did not count as running GPU work");
    auto last = mock.signaled.end();
    --last;
    last->second = true;
    Expect(!recorder.SubmittedWorkRunning(), "finished last batch still counted as running GPU work");
    last->second = false;
    mock.signaled.begin()->second = true;
    Expect(recorder.SubmittedWorkRunning(), "a finished first batch hid the unfinished last one");
    for (auto& [fence, signaled] : mock.signaled) signaled = true;
    recorder.Sync();
    Expect(!recorder.SubmittedWorkRunning(), "a synced recorder reported running GPU work");
}

void SharedOwnerCountsOncePerBatch() {
    mock = MockDevice{};
    std::lock_guard gpu(AgcDriver::GuestMemory::GpuMutex());
    Recorder recorder(mockContext());
    auto shared = std::make_shared<int>(0);
    for (int keep = 0; keep < 3; ++keep) {
        recorder.Keep(shared);
        recorder.KeepBytes(shared.get(), Budget / 2);
        recorder.BoundKeptBytes();
    }
    Expect(recorder.Recording() && recorder.OpenKeptBytes() == Budget / 2 && mock.submits == 0, "three keeps of one owner's half budget counted " + std::to_string(recorder.OpenKeptBytes()) + " kept bytes, not half the budget once");
    auto other = std::make_shared<int>(1);
    recorder.Keep(other);
    recorder.KeepBytes(other.get(), Budget / 2);
    recorder.BoundKeptBytes();
    Expect(!recorder.Recording() && recorder.Submissions() == 1 && recorder.InFlightKeptBytes() == Budget, "a second owner's half budget did not complete the batch's budget");
    recorder.Keep(shared);
    recorder.KeepBytes(shared.get(), Budget / 2);
    Expect(recorder.OpenKeptBytes() == Budget / 2, "the next batch did not count an owner the submitted batch counted");
    recorder.Sync();
}

void ForgottenOwnerLeavesTheBudget() {
    mock = MockDevice{};
    std::lock_guard gpu(AgcDriver::GuestMemory::GpuMutex());
    Recorder recorder(mockContext());
    auto submitted = std::make_shared<int>(0);
    recorder.Keep(submitted);
    recorder.KeepBytes(submitted.get(), Budget);
    recorder.Submit();
    Expect(recorder.InFlightKeptBytes() == Budget, "a submitted owner's budget was not counted in flight");
    recorder.ForgetKeptBytes(submitted.get());
    Expect(recorder.InFlightKeptBytes() == 0, "a forgotten owner still counts " + std::to_string(recorder.InFlightKeptBytes()) + " kept bytes in flight");
    auto open = std::make_shared<int>(1);
    recorder.Keep(open);
    recorder.KeepBytes(open.get(), Budget + Budget / 2);
    recorder.ForgetKeptBytes(open.get());
    Expect(recorder.OpenKeptBytes() == 0, "a forgotten owner still counts " + std::to_string(recorder.OpenKeptBytes()) + " kept bytes in the open batch");
    const auto submits = mock.submits;
    recorder.BoundKeptBytes();
    Expect(mock.submits == submits && mock.fenceWaits == 0 && recorder.Recording(), "forgotten owners made the bound submit or wait for a batch");
    recorder.KeepBytes(open.get(), Budget / 2);
    Expect(recorder.OpenKeptBytes() == Budget / 2, "an owner kept again after it was forgotten was not counted");
    recorder.ForgetKeptBytes(nullptr);
    recorder.ForgetKeptBytes(&mock);
    Expect(recorder.OpenKeptBytes() == Budget / 2 && recorder.InFlightKeptBytes() == 0, "forgetting an owner the batches do not count changed the counts");
    recorder.Sync();
}

void ParkedBatchFollowsItsOwners() {
    mock = MockDevice{};
    std::lock_guard gpu(AgcDriver::GuestMemory::GpuMutex());
    Recorder recorder(mockContext());
    recorder.Keep(std::make_shared<int>(0));
    recorder.Submit();
    auto counted = std::make_shared<int>(1);
    auto later = std::make_shared<int>(2);
    recorder.Keep(counted);
    recorder.KeepBytes(counted.get(), Budget);
    recorder.Keep(later);
    Recorder::FailNextSubmitsForTest(1);
    bool threw = false;
    try { recorder.Submit(); }
    catch (const std::runtime_error&) { threw = true; }
    Expect(threw && recorder.InFlightBatches() == 1 && recorder.InFlightKeptBytes() == Budget, "the discarded batch was not parked with its kept bytes");
    recorder.CountRetainedBytes(later.get(), 64);
    Expect(recorder.InFlightKeptBytes() == Budget + 64, "an owner charged after its batch was parked counts " + std::to_string(recorder.InFlightKeptBytes()) + " kept bytes in flight");
    recorder.ForgetKeptBytes(counted.get());
    Expect(recorder.InFlightKeptBytes() == 64, "an owner forgotten after its batch was parked leaves " + std::to_string(recorder.InFlightKeptBytes()) + " kept bytes in flight");
    recorder.Sync();
    Expect(recorder.InFlightKeptBytes() == 0, "the finish of a batch with a parked one left " + std::to_string(recorder.InFlightKeptBytes()) + " kept bytes in flight");
}

void ChargeFollowsRetainingBatches() {
    mock = MockDevice{};
    std::lock_guard gpu(AgcDriver::GuestMemory::GpuMutex());
    Recorder recorder(mockContext());
    auto owner = std::make_shared<int>(0);
    auto other = std::make_shared<int>(1);
    recorder.Keep(owner);
    recorder.Submit();
    recorder.CountRetainedBytes(owner.get(), 128);
    Expect(!recorder.Recording() && recorder.InFlightKeptBytes() == 128, "charging a submitted owner opened another batch or lost its bytes");
    recorder.Keep(owner);
    recorder.CountRetainedBytes(owner.get(), 128);
    recorder.CountRetainedBytes(owner.get(), 128);
    recorder.CountRetainedBytes(other.get(), 64);
    Expect(recorder.OpenKeptBytes() == 128 && recorder.InFlightKeptBytes() == 128, "each retaining batch must count the owner once");
    recorder.Sync();
    Expect(recorder.OpenKeptBytes() == 0 && recorder.InFlightKeptBytes() == 0, "completed uploads retained their byte charges");
}

class KeptBytesModel {
public:
    explicit KeptBytesModel(const char* name) : name(name), gpu(AgcDriver::GuestMemory::GpuMutex()) {
        mock = MockDevice{};
        recorder = std::make_unique<Recorder>(mockContext());
        for (int index = 0; index < 4; ++index) owners.push_back(std::make_shared<int>(index));
    }
    ~KeptBytesModel() {
        while (!inFlight.empty()) Complete();
        recorder->Sync();
        Expect(recorder->OpenKeptBytes() == 0 && recorder->InFlightKeptBytes() == 0, std::string(name) + ": the drained recorder still counts kept bytes");
    }
    void Retain(int owner) {
        recorder->Retain(owners[owner]);
        Open().retained.insert(owner);
        check("Retain", owner);
    }
    void RetainWithOutstanding(int owner) {
        Expect(recorder->KeepWithOutstanding(owners[owner]), std::string(name) + ": an owner was not retained");
        if (open) open->retained.insert(owner);
        if (!inFlight.empty()) inFlight.back().retained.insert(owner);
        check("KeepWithOutstanding", owner);
    }
    void Keep(int owner, std::size_t bytes) {
        recorder->KeepBytes(owners[owner].get(), bytes);
        raise(Open(), owner, bytes);
        check("KeepBytes", owner);
    }
    void KeepWithOutstanding(int owner, std::size_t bytes) {
        recorder->KeepBytesWithOutstanding(owners[owner].get(), bytes);
        auto& batch = Open();
        if (!inFlight.empty()) {
            bytes = std::max(bytes, std::exchange(inFlight.back().charges[owner], 0));
            for (auto& parked : inFlight.back().parked) {
                if (const auto charge = parked.charges.find(owner); charge != parked.charges.end()) bytes = std::max(bytes, std::exchange(charge->second, 0));
            }
            batch.moved.emplace_back(owner, inFlight.back().serial);
        }
        raise(batch, owner, bytes);
        check("KeepBytesWithOutstanding", owner);
    }
    void Count(int owner, std::size_t bytes) {
        recorder->CountRetainedBytes(owners[owner].get(), bytes);
        each([&](Batch& batch) {
            if (batch.retained.contains(owner)) batch.charges.try_emplace(owner, bytes);
        });
        check("CountRetainedBytes", owner);
    }
    void Forget(int owner) {
        recorder->ForgetKeptBytes(owners[owner].get());
        each([&](Batch& batch) { batch.charges.erase(owner); });
        check("ForgetKeptBytes", owner);
    }
    void Submit() {
        recorder->Submit();
        if (open) {
            open->fence = mock.submittedFence;
            inFlight.push_back(std::move(*open));
        }
        open.reset();
        check("Submit", -1);
    }
    void Discard() {
        if (!open) return;
        mock.submitResult = VK_ERROR_OUT_OF_HOST_MEMORY;
        bool failed = false;
        try {
            recorder->Submit();
        } catch (const std::exception&) {
            failed = true;
        }
        mock.submitResult = VK_SUCCESS;
        Expect(failed, std::string(name) + ": the injected submit failure was not reported");
        for (const auto& [owner, serial] : open->moved) {
            const auto charge = open->charges.find(owner);
            if (charge == open->charges.end() || inFlight.empty() || inFlight.back().serial != serial) continue;
            const auto standby = inFlight.back().charges.find(owner);
            if (standby == inFlight.back().charges.end()) continue;
            standby->second = std::max(standby->second, std::exchange(charge->second, 0));
        }
        if (!inFlight.empty()) inFlight.back().parked.push_back(std::move(*open));
        open.reset();
        check("discarded Submit", -1);
    }
    void Complete() {
        if (inFlight.empty()) return;
        mock.signaled.at(inFlight.front().fence) = true;
        recorder->Reap();
        inFlight.pop_front();
        Expect(recorder->InFlightBatches() == inFlight.size(), std::string(name) + ": the completion did not retire exactly one batch");
        check("completion", -1);
    }
    void ExpectCounts(std::size_t opened, std::size_t submitted) {
        Expect(recorder->OpenKeptBytes() == opened && recorder->InFlightKeptBytes() == submitted, std::string(name) + ": counted " + std::to_string(recorder->OpenKeptBytes()) + " open and " + std::to_string(recorder->InFlightKeptBytes()) + " submitted bytes instead of " + std::to_string(opened) + " and " + std::to_string(submitted));
    }

private:
    struct Batch {
        std::uint64_t serial = 0;
        VkFence fence = VK_NULL_HANDLE;
        std::set<int> retained;
        std::map<int, std::size_t> charges;
        std::vector<std::pair<int, std::uint64_t>> moved;
        std::vector<Batch> parked;
        std::size_t Bytes() const {
            std::size_t bytes = 0;
            for (const auto& [owner, charge] : charges) bytes += charge;
            for (const auto& batch : parked) bytes += batch.Bytes();
            return bytes;
        }
    };
    static void raise(Batch& batch, int owner, std::size_t bytes) {
        auto& charge = batch.charges[owner];
        charge = std::max(charge, bytes);
    }
    Batch& Open() {
        if (!open) {
            open.emplace();
            open->serial = ++serials;
        }
        return *open;
    }
    template<typename Visit>
    void each(Visit&& visit) {
        if (open) visit(*open);
        for (auto& batch : inFlight) {
            visit(batch);
            for (auto& parked : batch.parked) visit(parked);
        }
    }
    void check(const char* step, int owner) {
        std::size_t submitted = 0;
        for (const auto& batch : inFlight) submitted += batch.Bytes();
        const auto opened = open ? open->Bytes() : 0u;
        ++steps;
        Expect(recorder->OpenKeptBytes() == opened && recorder->InFlightKeptBytes() == submitted, std::string(name) + ", step " + std::to_string(steps) + " (" + step + " " + std::to_string(owner) + "): counted " + std::to_string(recorder->OpenKeptBytes()) + " open and " + std::to_string(recorder->InFlightKeptBytes()) + " submitted bytes instead of " + std::to_string(opened) + " and " + std::to_string(submitted));
    }

    const char* name;
    std::lock_guard<AgcDriver::GuestMemory::GpuMutexType> gpu;
    std::unique_ptr<Recorder> recorder;
    std::vector<std::shared_ptr<int>> owners;
    std::optional<Batch> open;
    std::deque<Batch> inFlight;
    std::uint64_t serials = 0;
    std::uint64_t steps = 0;
};

void MovedChargesStayBalanced() {
    {
        KeptBytesModel model("a charge moved back by a discarded batch");
        model.Retain(0);
        model.Keep(0, 100);
        model.Submit();
        model.RetainWithOutstanding(0);
        model.KeepWithOutstanding(0, 100);
        model.ExpectCounts(100, 0);
        model.Count(0, 100);
        model.ExpectCounts(100, 0);
        model.Discard();
        model.ExpectCounts(0, 100);
    }
    {
        KeptBytesModel model("a moved charge that is forgotten");
        model.Retain(0);
        model.Submit();
        model.RetainWithOutstanding(0);
        model.KeepWithOutstanding(0, 100);
        model.Forget(0);
        model.ExpectCounts(0, 0);
        model.Retain(1);
        model.Discard();
        model.ExpectCounts(0, 0);
    }
    {
        KeptBytesModel model("a forgotten charge that is counted again");
        model.Retain(0);
        model.Submit();
        model.Retain(0);
        model.KeepWithOutstanding(0, 100);
        model.Forget(0);
        model.Count(0, 100);
        model.ExpectCounts(100, 100);
        model.Discard();
        model.ExpectCounts(0, 100);
        model.Forget(0);
        model.ExpectCounts(0, 0);
    }
    {
        KeptBytesModel model("a moved charge that is larger than the charge of either batch");
        model.Retain(0);
        model.Keep(0, 100);
        model.Submit();
        model.Retain(0);
        model.Keep(0, 50);
        model.KeepWithOutstanding(0, 80);
        model.ExpectCounts(100, 0);
        model.KeepWithOutstanding(0, 120);
        model.ExpectCounts(120, 0);
        model.Discard();
        model.ExpectCounts(0, 120);
    }
    {
        KeptBytesModel model("a charge moved twice across completions");
        model.Retain(0);
        model.Submit();
        model.Retain(0);
        model.KeepWithOutstanding(0, 100);
        model.Submit();
        model.ExpectCounts(0, 100);
        model.Complete();
        model.ExpectCounts(0, 100);
        model.Retain(0);
        model.KeepWithOutstanding(0, 100);
        model.ExpectCounts(100, 0);
        model.Complete();
        model.Discard();
        model.ExpectCounts(0, 0);
    }
    {
        KeptBytesModel model("a charge of a parked batch that the next batch takes over");
        model.Retain(1);
        model.Submit();
        model.Retain(0);
        model.Keep(0, 100);
        model.Keep(2, 7);
        model.Discard();
        model.ExpectCounts(0, 107);
        model.Retain(0);
        model.KeepWithOutstanding(0, 80);
        model.ExpectCounts(100, 7);
        model.Discard();
        model.ExpectCounts(0, 107);
        model.Complete();
        model.ExpectCounts(0, 0);
    }
}

void MixedChargesStayBalanced() {
    for (std::uint32_t seed = 1; seed <= 200u; ++seed) {
        const auto name = "mixed sequence " + std::to_string(seed);
        KeptBytesModel model(name.c_str());
        std::mt19937 random(seed);
        const auto pick = [&](std::uint32_t count) { return static_cast<int>(random() % count); };
        for (int step = 0; step < 200 && failures < 20; ++step) {
            const auto owner = pick(4u);
            const auto bytes = static_cast<std::size_t>(16 << owner) + static_cast<std::size_t>(pick(3u));
            switch (pick(12u)) {
                case 0: model.Retain(owner); break;
                case 1: model.RetainWithOutstanding(owner); break;
                case 2: model.Keep(owner, bytes); break;
                case 3:
                case 4: model.KeepWithOutstanding(owner, bytes); break;
                case 5:
                case 6: model.Count(owner, bytes); break;
                case 7: model.Forget(owner); break;
                case 8:
                case 9: model.Submit(); break;
                case 10: model.Discard(); break;
                default: model.Complete(); break;
            }
        }
    }
}

template<typename Condition>
bool EventuallyTrue(Condition&& condition) {
    for (int attempt = 0; attempt < 5000 && !condition(); ++attempt) {
        for (const auto until = std::chrono::steady_clock::now() + std::chrono::milliseconds(1); std::chrono::steady_clock::now() < until;) std::this_thread::yield();
    }
    return condition();
}

void RetentionGrowsWithoutDuplicates() {
    mock = MockDevice{};
    std::lock_guard gpu(AgcDriver::GuestMemory::GpuMutex());
    Recorder recorder(mockContext());
    std::vector<std::shared_ptr<int>> owners;
    for (int i = 0; i < 100; ++i) owners.push_back(std::make_shared<int>(i));
    for (int round = 0; round < 2; ++round) {
        for (std::size_t i = 0; i < owners.size(); ++i) {
            recorder.Retain(owners[i]);
            if (i % 3 == 0) recorder.Keep(std::make_shared<int>(0));
            if (i % 7 == 0) recorder.Retain(owners[i / 2]);
        }
    }
    for (std::size_t i = 0; i < owners.size(); ++i) Expect(owners[i].use_count() == 2, "owner " + std::to_string(i) + " was retained " + std::to_string(owners[i].use_count() - 1) + " times after the lookup grew");
    recorder.Submit();
    for (auto& owner : owners) Expect(owner.use_count() == 2, "submission changed an owner's retention");
    recorder.Sync();
    recorder.FlushDeferredReleases();
    Expect(EventuallyTrue([&] { return std::all_of(owners.begin(), owners.end(), [](const auto& owner) { return owner.use_count() == 1; }); }), "completion did not release a retained owner");
}

void RetentionAfterFailedSubmission() {
    mock = MockDevice{};
    std::lock_guard gpu(AgcDriver::GuestMemory::GpuMutex());
    Recorder recorder(mockContext());
    auto owner = std::make_shared<int>(1);
    recorder.Retain(owner);
    mock.endResult = VK_ERROR_OUT_OF_HOST_MEMORY;
    bool failed = false;
    try {
        recorder.Submit();
    } catch (const std::exception&) {
        failed = true;
    }
    mock.endResult = VK_SUCCESS;
    Expect(failed && owner.use_count() == 1, "a failed batch kept its retained owner");
    recorder.Retain(owner);
    Expect(owner.use_count() == 2, "the replacement batch did not retain a live owner the failed batch had retained");
    recorder.Retain(owner);
    Expect(owner.use_count() == 2, "the replacement batch retained an owner twice");
    recorder.Submit();
    Expect(!recorder.Reap() && owner.use_count() == 2, "the replacement batch released its owner before its fence");
    for (auto& [fence, signaled] : mock.signaled) signaled = true;
    Expect(recorder.Reap(), "the replacement batch was not retired after its fence");
    recorder.FlushDeferredReleases();
    Expect(EventuallyTrue([&] { return owner.use_count() == 1; }), "the replacement batch kept its owner after its fence");
}

void SeparateStoresOfOneRunAreOrdered() {
    if (std::getenv("APS5_LABEL_RUNS_INLINE") != nullptr || std::getenv("APS5_NO_LABEL_RUNS") != nullptr) {
        std::printf("skipping SeparateStoresOfOneRunAreOrdered: APS5_LABEL_RUNS_INLINE/APS5_NO_LABEL_RUNS disables per-batch label runs\n");
        return;
    }
    mock = MockDevice{};
    std::lock_guard gpu(AgcDriver::GuestMemory::GpuMutex());
    Recorder recorder(mockContext());
    const auto b1 = reinterpret_cast<VkBuffer>(0x1000);
    const auto b2 = reinterpret_cast<VkBuffer>(0x2000);
    const std::array<std::byte, 4> bytes1{};
    const std::array<std::byte, 4> bytes2{};
    const std::uint64_t a1 = 0x7f0000000000;
    const std::uint64_t a2 = 0x7f0000000100;
    commandOrder.clear();
    barrierMasks.clear();
    recorder.RecordStore(b1, 0, bytes1, a1);
    recorder.RecordStore(b2, 0, bytes2, a2);
    recorder.Submit();
    const auto firstUpdate = std::find(commandOrder.begin(), commandOrder.end(), 'U');
    const auto secondUpdate = firstUpdate == commandOrder.end() ? commandOrder.end() : std::find(std::next(firstUpdate), commandOrder.end(), 'U');
    const auto barrierBetween = firstUpdate != commandOrder.end() && secondUpdate != commandOrder.end() && std::find(std::next(firstUpdate), secondUpdate, 'B') != secondUpdate;
    Expect(barrierBetween, "the stores of a run into different buffers are not separated by a barrier");
    if (barrierBetween) {
        const auto index = static_cast<std::size_t>(std::count(commandOrder.begin(), firstUpdate, 'B'));
        const auto& [dstStage, dstAccess] = barrierMasks.at(index);
        Expect((dstStage & VK_PIPELINE_STAGE_HOST_BIT) != 0u, "the barrier between the stores of a run does not make the earlier store available to the host stage");
        Expect((dstAccess & VK_ACCESS_HOST_READ_BIT) != 0u, "the barrier between the stores of a run does not make the earlier store readable by the host");
    }
    Expect(std::count(commandOrder.begin(), commandOrder.end(), 'U') == 2, "a run of two stores into different buffers did not record exactly two updates");
}

void FailedSubmission(VkResult endResult, VkResult submitResult, VkResult idleResult = VK_ERROR_DEVICE_LOST, bool budgetedKeep = false) {
    mock = MockDevice{};
    std::lock_guard gpu(AgcDriver::GuestMemory::GpuMutex());
    alignas(8) std::array<std::byte, 128> memory{};
    const auto address = reinterpret_cast<std::uint64_t>(memory.data());
    bool completed = false;
    bool earlierCompleted = false;
    bool earlierWrittenBack = false;
    std::weak_ptr<int> released;
    {
        Recorder recorder(mockContext());
        recorder.Activate();
        recorder.Keep(std::make_shared<int>(0), 17);
        recorder.NoteLabel(address, std::span<const std::byte>(memory).first(4), 1, 0);
        recorder.OnComplete([&] { earlierWrittenBack = true; });
        Expect(recorder.AfterRecordedWork([&] { earlierCompleted = true; }), "the earlier batch did not accept its completion");
        recorder.Submit();
        auto kept = std::shared_ptr<int>(new int(1), [](int* object) {
            Expect(!mock.lostSubmissionPending, "kept resources were destroyed before the lost submission finished");
            delete object;
        });
        released = kept;
        if (budgetedKeep) {
            recorder.Keep(kept, Budget);
        } else {
            recorder.Retain(kept);
            recorder.KeepBytes(kept.get(), Budget);
        }
        kept.reset();
        recorder.NoteLabel(address + 8, std::span<const std::byte>(memory).first(4), 2, 0);
        recorder.NoteLabel(address + 16, std::span<const std::byte>(memory).first(Recorder::LabelTableBytes + 4), 3, 0);
        recorder.AfterCompletions(address + 96, std::span<const std::byte>(memory).first(4), 4, 4, 0, false);
        recorder.OnComplete([&] { completed = true; });
        Expect(recorder.AfterRecordedWork([&] { completed = true; }), "the failed batch did not accept its completion");
        mock.endResult = endResult;
        mock.submitResult = submitResult;
        mock.idleResult = idleResult;
        bool failed = false;
        try {
            recorder.Submit();
        } catch (const std::exception& error) {
            const auto operation = endResult != VK_SUCCESS ? "vkEndCommandBuffer recorder" : "vkQueueSubmit recorder";
            failed = std::string_view(error.what()).find(operation) != std::string_view::npos;
        }
        Expect(failed, "submission did not report its Vulkan failure");
        Expect(!released.expired() && !completed, "a failed batch released its objects before the earlier submission completed, or ran its completions");
        Expect(!recorder.Recording() && recorder.Submissions() == 1 && recorder.InFlightBatches() == 1 && recorder.InFlightKeptBytes() == 17 + Budget,
            "the failed batch changed the earlier in-flight submission, or its objects were not counted in flight on it");
        Expect(recorder.PendingLabels() == 1 && recorder.PendingLabelIn(address, 4), "a failed batch retained labels or removed the earlier batch's label");
        Expect(!recorder.PendingLabelIn(address + 8, 4) && !recorder.PendingLabelIn(address + 16, Recorder::LabelTableBytes + 4),
            "a failed batch retained a narrow or wide label");
        Expect(!recorder.CompletionLabelIn(address + 96, 4) && Recorder::PendingCompletionLabels() == 1 && Recorder::PendingWriteBackCompletions() == 1,
            "a failed batch retained pending completions or removed earlier ones");
        Expect(!Recorder::PendingLabelSince().has_value(), "a failed batch left its label flush deadline pending");
        Expect(Recorder::SnapshotWriteOverlaps(address, 4) && !Recorder::SnapshotWriteOverlaps(address + 8, 100),
            "a failed batch left stale writes in the pending snapshot or removed an earlier write");
        Expect(mock.fenceWaits == 0, "a failed submission waited for an unsignaled fence");
        Expect(mock.idleWaits == (submitResult == VK_ERROR_DEVICE_LOST ? 1u : 0u), "a failed submission did not settle device loss before releasing its resources");
        mock.lostSubmissionPending = false;
        mock.endResult = mock.submitResult = VK_SUCCESS;
        const bool lost = submitResult == VK_ERROR_DEVICE_LOST;
        bool lossReported = false;
        try {
            recorder.Sync();
        } catch (const std::exception&) {
            lossReported = true;
        }
        Expect(lossReported == lost, lost ? "sync after the device was lost did not report it" : "sync after a failed submission threw");
        Expect(recorder.Idle() && !completed && earlierCompleted == !lost && earlierWrittenBack == !lost,
            lost ? "sync after the device was lost ran a batch's completions" : "sync ran the failed batch's completions or lost the earlier batch's completions");
        Expect(recorder.InFlightKeptBytes() == 0, "the failed batch's objects stayed counted in flight after the earlier batch's completion");
        Expect(Recorder::PendingCompletionLabels() == 0 && Recorder::PendingWriteBackCompletions() == 0,
            "sync left stale completion counts after submission failure");
    }
    Expect(mock.signaled.empty() && mock.allocatedCommands == mock.freedCommands, "a failed submission leaked its fence or command buffer");
    Expect(released.expired(), "the failed batch's objects outlived its recorder");
}

}

int main() {
    try {
        {
            mock = MockDevice{};
            Recorder recorder(mockContext());
            auto object = std::make_shared<int>(7);
            std::weak_ptr<int> weak = object;
            bool refused = false;
            try { recorder.ReserveRetention(std::numeric_limits<std::size_t>::max()); }
            catch (const std::length_error&) { refused = true; }
            Expect(refused && object.use_count() == 1, "a failed retention reservation changed ownership");
            recorder.ReserveRetention(4);
            recorder.Retain(object);
            for (int i = 0; i < 100; ++i) recorder.Retain(object);
            Expect(object.use_count() == 2, "retention copied an owner more than once per batch");
            auto other = std::shared_ptr<int>(object.get(), [](int*) {});
            recorder.Retain(other);
            Expect(other.use_count() == 2, "retention merged distinct owners at the same address");
            recorder.Submit();
            recorder.Retain(object);
            Expect(object.use_count() == 3, "retention omitted the next batch's owner");
            object.reset();
            Expect(!weak.expired(), "retention released an unfinished owner");
            recorder.Sync();
            Expect(weak.expired() && other.use_count() == 1, "retention outlived batch completion");
        }
        OpenBatchUnderBudget();
        KeepCountsBytesOfARetainedOwner();
        InFlightWithinTwiceTheBudget();
        SyncedWithinTwiceTheBudget();
        CountFollowsEveryPath();
        SharedOwnerCountsOncePerBatch();
        RetentionGrowsWithoutDuplicates();
        RetentionAfterFailedSubmission();
        SubmittedWorkRunningFollowsTheLastBatch();
        ForgottenOwnerLeavesTheBudget();
        ParkedBatchFollowsItsOwners();
        ChargeFollowsRetainingBatches();
        MovedChargesStayBalanced();
        MixedChargesStayBalanced();
        SeparateStoresOfOneRunAreOrdered();
        FailedSubmission(VK_ERROR_OUT_OF_HOST_MEMORY, VK_SUCCESS);
        FailedSubmission(VK_ERROR_OUT_OF_DEVICE_MEMORY, VK_SUCCESS);
        FailedSubmission(VK_SUCCESS, VK_ERROR_OUT_OF_HOST_MEMORY);
        FailedSubmission(VK_SUCCESS, VK_ERROR_OUT_OF_DEVICE_MEMORY);
        FailedSubmission(VK_SUCCESS, VK_ERROR_DEVICE_LOST);
        FailedSubmission(VK_SUCCESS, VK_ERROR_DEVICE_LOST, VK_SUCCESS);
        FailedSubmission(VK_ERROR_OUT_OF_HOST_MEMORY, VK_SUCCESS, VK_ERROR_DEVICE_LOST, true);
        FailedSubmission(VK_SUCCESS, VK_ERROR_DEVICE_LOST, VK_ERROR_DEVICE_LOST, true);
    } catch (const std::exception& error) {
        std::fprintf(stderr, "%s\n", error.what());
        return 1;
    }
    if (failures != 0) {
        std::fprintf(stderr, "%d recorder kept bytes checks failed\n", failures);
        return 1;
    }
    std::printf("recorder kept bytes tests passed\n");
    return 0;
}
