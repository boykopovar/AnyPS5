#include "prx/libSceAgcDriver/Graphics/include/QueueSubmitter.hpp"
#include <atomic>
#include <chrono>
#include <condition_variable>
#include <cstdint>
#include <cstdio>
#include <exception>
#include <iterator>
#include <mutex>
#include <stdexcept>
#include <string>
#include <thread>
#include <utility>
#include <vector>

using AgcDriver::Graphics::QueueAccess;
using AgcDriver::Graphics::QueueSubmitter;

namespace {

void Require(bool condition, const std::string& message) {
    if (!condition) throw std::runtime_error(message);
}

template <typename Handle>
Handle Fake(std::uintptr_t value) {
    return reinterpret_cast<Handle>(value);
}

std::mutex submitsMutex;
std::vector<std::uintptr_t> firstSubmits;
std::atomic<int> secondSubmits{0};
std::atomic<int> slowSubmits{0};
std::atomic<bool> slowInside{false};

VKAPI_ATTR VkResult VKAPI_CALL FirstSubmit(VkQueue, std::uint32_t count, const VkSubmitInfo* infos, VkFence) {
    std::lock_guard lock(submitsMutex);
    for (std::uint32_t index = 0; index < count; ++index) firstSubmits.push_back(reinterpret_cast<std::uintptr_t>(infos[index].pCommandBuffers[0]));
    return VK_SUCCESS;
}

VKAPI_ATTR VkResult VKAPI_CALL SecondSubmit(VkQueue, std::uint32_t, const VkSubmitInfo*, VkFence) {
    secondSubmits.fetch_add(1, std::memory_order_relaxed);
    return VK_SUCCESS;
}

VKAPI_ATTR VkResult VKAPI_CALL SlowSubmit(VkQueue, std::uint32_t, const VkSubmitInfo*, VkFence) {
    slowInside.store(true, std::memory_order_release);
    std::this_thread::sleep_for(std::chrono::milliseconds(2));
    slowSubmits.fetch_add(1, std::memory_order_acq_rel);
    slowInside.store(false, std::memory_order_release);
    return VK_SUCCESS;
}

struct SeenWaits {
    std::vector<std::uintptr_t> semaphores;
    std::vector<std::uint64_t> values;
    std::uint32_t valueCount = 0;
    bool staged = true;
};

std::vector<SeenWaits> seenWaits;

VKAPI_ATTR VkResult VKAPI_CALL WaitsSubmit(VkQueue, std::uint32_t, const VkSubmitInfo* infos, VkFence) {
    SeenWaits seen;
    const auto* timeline = static_cast<const VkTimelineSemaphoreSubmitInfoKHR*>(infos[0].pNext);
    if (timeline != nullptr) seen.valueCount = timeline->waitSemaphoreValueCount;
    for (std::uint32_t index = 0; index < infos[0].waitSemaphoreCount; ++index) {
        seen.semaphores.push_back(reinterpret_cast<std::uintptr_t>(infos[0].pWaitSemaphores[index]));
        if (timeline != nullptr && index < seen.valueCount) seen.values.push_back(timeline->pWaitSemaphoreValues[index]);
        seen.staged = seen.staged && infos[0].pWaitDstStageMask[index] != 0;
    }
    std::lock_guard lock(submitsMutex);
    seenWaits.push_back(std::move(seen));
    return VK_SUCCESS;
}

std::atomic<int> failingCalls{0};

VKAPI_ATTR VkResult VKAPI_CALL FailingSubmit(VkQueue, std::uint32_t, const VkSubmitInfo*, VkFence) {
    failingCalls.fetch_add(1, std::memory_order_relaxed);
    return VK_ERROR_OUT_OF_DEVICE_MEMORY;
}

class Gate {
public:
    void Pass() {
        std::unique_lock lock(mutex);
        entered = true;
        changed.notify_all();
        changed.wait_for(lock, std::chrono::seconds(10), [&] { return open; });
    }
    bool WaitEntered() {
        std::unique_lock lock(mutex);
        return changed.wait_for(lock, std::chrono::seconds(5), [&] { return entered; });
    }
    void Open() {
        {
            std::lock_guard lock(mutex);
            open = true;
        }
        changed.notify_all();
    }

private:
    std::mutex mutex;
    std::condition_variable changed;
    bool entered = false;
    bool open = false;
};

Gate retireGate;
Gate failGate;

VKAPI_ATTR VkResult VKAPI_CALL GatedSubmit(VkQueue, std::uint32_t, const VkSubmitInfo*, VkFence) {
    retireGate.Pass();
    return VK_SUCCESS;
}

VKAPI_ATTR VkResult VKAPI_CALL GatedFailingSubmit(VkQueue, std::uint32_t, const VkSubmitInfo*, VkFence) {
    failGate.Pass();
    failingCalls.fetch_add(1, std::memory_order_relaxed);
    return VK_ERROR_OUT_OF_DEVICE_MEMORY;
}

QueueSubmitter::Job JobFor(std::uintptr_t commands, VkResult* result = nullptr, std::uint64_t serial = 0) {
    return {Fake<VkCommandBuffer>(commands), VK_NULL_HANDLE, VK_NULL_HANDLE, 0, serial != 0 ? Fake<VkSemaphore>(0x7700) : VK_NULL_HANDLE, serial, result};
}

bool Refused(QueueSubmitter& submitter, std::uintptr_t commands) {
    try {
        submitter.Enqueue(JobFor(commands));
    } catch (const std::runtime_error&) {
        return true;
    }
    return false;
}

void ordered() {
    const auto device = Fake<VkDevice>(0x1000);
    const auto queue = Fake<VkQueue>(0x2000);
    Require(QueueSubmitter::Existing(queue) == nullptr, "a queue without a submitter found one");
    auto& submitter = QueueSubmitter::For(device, queue, FirstSubmit);
    Require(QueueSubmitter::Existing(queue) == &submitter, "a queue does not find its submitter");
    Require(&QueueSubmitter::For(device, queue, FirstSubmit) == &submitter, "a second request for the same device and queue made another submitter");
    std::uint64_t last = 0;
    for (std::uintptr_t commands = 1; commands <= 64; ++commands) last = submitter.Enqueue(JobFor(commands));
    Require(last == 64, "the submit positions do not count the queued jobs");
    submitter.WaitSubmitReturned(last);
    Require(submitter.Returned(last), "a waited position does not read as returned");
    {
        std::lock_guard lock(submitsMutex);
        Require(firstSubmits.size() == 64, "not every queued job was submitted");
        for (std::size_t index = 0; index < firstSubmits.size(); ++index) Require(firstSubmits[index] == index + 1, "jobs were submitted out of order");
    }
    submitter.Drain();
    Require(submitter.Submitted() == 64, "the submitter does not count its submits");
    QueueSubmitter::RetireDevice(device);
}

void waitsForHoldAndBind() {
    const auto device = Fake<VkDevice>(0x9100);
    auto& submitter = QueueSubmitter::For(device, Fake<VkQueue>(0x9200), WaitsSubmit);
    const auto hold = Fake<VkSemaphore>(0x9300);
    const auto bind = Fake<VkSemaphore>(0x9400);
    auto job = JobFor(1, nullptr, 1);
    submitter.Enqueue(job);
    job.wait = hold;
    job.waitValue = 5;
    submitter.Enqueue(job);
    job.bindWait = bind;
    job.bindWaitValue = 7;
    submitter.Enqueue(job);
    job.wait = VK_NULL_HANDLE;
    submitter.WaitSubmitReturned(submitter.Enqueue(job));
    const std::vector<std::vector<std::uintptr_t>> semaphores{{}, {0x9300}, {0x9300, 0x9400}, {0x9400}};
    const std::vector<std::vector<std::uint64_t>> values{{}, {5}, {5, 7}, {7}};
    {
        std::lock_guard lock(submitsMutex);
        Require(seenWaits.size() == semaphores.size(), "not every job with a wait was submitted");
        for (std::size_t index = 0; index < seenWaits.size(); ++index) Require(seenWaits[index].semaphores == semaphores[index] && seenWaits[index].values == values[index] && seenWaits[index].valueCount == values[index].size() && seenWaits[index].staged, "queued job " + std::to_string(index) + " did not wait for the semaphores it was given");
    }
    QueueSubmitter::RetireDevice(device);
}

void retiredWithItsDevice() {
    const auto first = Fake<VkDevice>(0x3000);
    const auto second = Fake<VkDevice>(0x4000);
    const auto reused = Fake<VkQueue>(0x5000);
    const auto other = Fake<VkQueue>(0x6000);
    {
        std::lock_guard lock(submitsMutex);
        firstSubmits.clear();
    }
    auto& old = QueueSubmitter::For(first, reused, FirstSubmit);
    auto& kept = QueueSubmitter::For(second, other, SecondSubmit);
    old.WaitSubmitReturned(old.Enqueue(JobFor(7)));
    QueueSubmitter::RetireDevice(first);
    Require(QueueSubmitter::Existing(reused) == nullptr, "a submitter outlived its device");
    Require(QueueSubmitter::Existing(other) == &kept, "retiring one device removed another device's submitter");
    bool refused = false;
    try {
        old.Enqueue(JobFor(9));
    } catch (const std::runtime_error&) {
        refused = true;
    }
    Require(refused, "a retired submitter accepted a job");
    auto& fresh = QueueSubmitter::For(second, reused, SecondSubmit);
    Require(&fresh != &old, "a reused queue handle found the submitter of a destroyed device");
    fresh.WaitSubmitReturned(fresh.Enqueue(JobFor(8)));
    Require(secondSubmits.load(std::memory_order_relaxed) == 1, "a reused queue handle did not submit through its own device's function");
    {
        std::lock_guard lock(submitsMutex);
        Require(firstSubmits.size() == 1 && firstSubmits[0] == 7, "a destroyed device's submit function was called again");
    }
    QueueSubmitter::RetireDevice(second);
    Require(QueueSubmitter::Existing(reused) == nullptr && QueueSubmitter::Existing(other) == nullptr, "a submitter outlived its device");
    QueueSubmitter::RetireDevice(second);
}

void staleDeviceReplaced() {
    const auto gone = Fake<VkDevice>(0x7000);
    const auto next = Fake<VkDevice>(0x8000);
    const auto queue = Fake<VkQueue>(0x9000);
    auto& stale = QueueSubmitter::For(gone, queue, FirstSubmit);
    auto& replacement = QueueSubmitter::For(next, queue, SecondSubmit);
    Require(&replacement != &stale, "a queue handle of another device kept the old submitter");
    Require(QueueSubmitter::Existing(queue) == &replacement, "the replacement submitter is not registered");
    const int before = secondSubmits.load(std::memory_order_relaxed);
    replacement.WaitSubmitReturned(replacement.Enqueue(JobFor(10)));
    Require(secondSubmits.load(std::memory_order_relaxed) == before + 1, "the replacement did not submit through its own function");
    QueueSubmitter::RetireDevice(next);
    QueueSubmitter::RetireDevice(gone);
    Require(QueueSubmitter::Existing(queue) == nullptr, "a submitter outlived its device");
}

void drainedBeforeAccessAndRetirement() {
    const auto device = Fake<VkDevice>(0xa000);
    const auto queue = Fake<VkQueue>(0xb000);
    auto& submitter = QueueSubmitter::For(device, queue, SlowSubmit);
    for (std::uintptr_t commands = 1; commands <= 8; ++commands) submitter.Enqueue(JobFor(commands));
    {
        const QueueAccess access(queue);
        Require(slowSubmits.load(std::memory_order_acquire) == 8, "queue access did not drain the queued submits");
        Require(!slowInside.load(std::memory_order_acquire), "queue access overlapped a submit");
    }
    for (std::uintptr_t commands = 9; commands <= 16; ++commands) submitter.Enqueue(JobFor(commands));
    QueueSubmitter::RetireDevice(device);
    Require(slowSubmits.load(std::memory_order_acquire) == 16, "retiring a device dropped its queued submits");
}

void failureReachesItsJob() {
    const auto device = Fake<VkDevice>(0xc000);
    const auto queue = Fake<VkQueue>(0xd000);
    auto& submitter = QueueSubmitter::For(device, queue, FailingSubmit);
    Require(!QueueSubmitter::FailedThrough(device, 100), "a device without a failed submit reports one");
    VkResult result = VK_SUCCESS;
    submitter.WaitSubmitReturned(submitter.Enqueue(JobFor(1, &result, 5)));
    Require(result == VK_ERROR_OUT_OF_DEVICE_MEMORY, "a failed submit did not reach its job");
    Require(QueueSubmitter::FailedSubmits(device) == 1, "a failed submit was not counted for its device");
    Require(QueueSubmitter::FailedSubmits(Fake<VkDevice>(0xe000)) == 0, "a failed submit was counted for another device");
    Require(QueueSubmitter::FailedThrough(device, 5) && QueueSubmitter::FailedThrough(device, 6), "a wait at or past a failed serial does not see the failure");
    Require(!QueueSubmitter::FailedThrough(device, 4), "a wait before a failed serial sees the failure");
    VkResult next = VK_ERROR_UNKNOWN;
    submitter.WaitSubmitReturned(submitter.Enqueue(JobFor(2, &next, 6)));
    Require(next == VK_ERROR_OUT_OF_DEVICE_MEMORY, "a job after a failed submit did not take the failure");
    Require(failingCalls.load(std::memory_order_relaxed) == 1, "the submitter kept submitting after a failed submit");
    QueueSubmitter::RetireDevice(device);
    Require(QueueSubmitter::FailedSubmits(device) == 0, "a retired device still counts failed submits");
}

void nothingQueuedAfterAFailedSubmit() {
    const auto device = Fake<VkDevice>(0xf000);
    const auto queue = Fake<VkQueue>(0xf100);
    const int callsBefore = failingCalls.load(std::memory_order_relaxed);
    auto& submitter = QueueSubmitter::For(device, queue, GatedFailingSubmit);
    VkResult first = VK_SUCCESS;
    std::uint64_t last = submitter.Enqueue(JobFor(1, &first, 30));
    Require(failGate.WaitEntered(), "the failing submit did not start");
    std::vector<VkResult> behind(8, VK_SUCCESS);
    for (std::size_t index = 0; index < behind.size(); ++index) last = submitter.Enqueue(JobFor(2 + index, &behind[index], 31 + index));
    failGate.Open();
    submitter.WaitSubmitReturned(last);
    Require(first == VK_ERROR_OUT_OF_DEVICE_MEMORY, "a failed submit did not reach its job");
    for (const auto result : behind) Require(result == VK_ERROR_OUT_OF_DEVICE_MEMORY, "a job queued behind a failed submit did not take the failure");
    constexpr std::uintptr_t Later = 256;
    for (std::uintptr_t commands = 16; commands < 16 + Later; ++commands) {
        VkResult result = VK_SUCCESS;
        const auto position = submitter.Enqueue(JobFor(commands, &result, 23 + commands));
        Require(position == last + 1, "a job after a failed submit did not take the next position");
        Require(submitter.Returned(position), "a job after a failed submit was queued instead of completed at once");
        Require(result == VK_ERROR_OUT_OF_DEVICE_MEMORY, "a job after a failed submit did not take the stored failure at once");
        last = position;
    }
    const std::uint64_t jobs = 1 + behind.size() + Later;
    Require(failingCalls.load(std::memory_order_relaxed) == callsBefore + 1, "the submitter submitted again after a failed submit");
    Require(QueueSubmitter::FailedSubmits(device) == jobs, "a job that took the failure was not counted as failed");
    Require(QueueSubmitter::FailedThrough(device, 30) && !QueueSubmitter::FailedThrough(device, 29), "the later jobs moved the first failed serial");
    submitter.Drain();
    Require(submitter.Submitted() == jobs, "the submitter does not count the jobs that took the failure");
    {
        const QueueAccess access(queue);
    }
    QueueSubmitter::RetireDevice(device);
    Require(QueueSubmitter::Existing(queue) == nullptr, "a failed submitter outlived its device");
}

void noWorkerAdmittedWhileItsDeviceRetires() {
    const auto device = Fake<VkDevice>(0xf200);
    const auto blocked = Fake<VkQueue>(0xf300);
    const auto another = Fake<VkQueue>(0xf400);
    auto& old = QueueSubmitter::For(device, blocked, GatedSubmit);
    old.Enqueue(JobFor(1));
    Require(retireGate.WaitEntered(), "the blocked submit did not start");
    struct Retirement {
        std::thread thread;
        ~Retirement() {
            retireGate.Open();
            if (thread.joinable()) thread.join();
        }
    } retirement{std::thread([device] { QueueSubmitter::RetireDevice(device); })};
    std::this_thread::sleep_for(std::chrono::milliseconds(100));
    bool refused = false;
    for (const auto deadline = std::chrono::steady_clock::now() + std::chrono::seconds(2); !refused && std::chrono::steady_clock::now() < deadline; std::this_thread::yield()) {
        try {
            QueueSubmitter::For(device, another, SecondSubmit);
        } catch (const std::runtime_error&) {
            refused = true;
        }
    }
    retireGate.Open();
    retirement.thread.join();
    auto* left = QueueSubmitter::Existing(another);
    const int before = secondSubmits.load(std::memory_order_relaxed);
    if (left != nullptr && !Refused(*left, 2)) left->Drain();
    Require(left == nullptr, secondSubmits.load(std::memory_order_relaxed) != before ? "a worker admitted while its device was retired stayed registered and still submits" : "a worker admitted while its device was retired stayed registered");
    Require(refused, "a device under retirement admitted a new worker");
    Require(QueueSubmitter::Existing(blocked) == nullptr, "the blocked worker outlived its device");
    Require(Refused(old, 3), "the blocked worker accepted a job after its device was retired");
}

void cleanupBetweenRetirements() {
    const auto device = Fake<VkDevice>(0xf500);
    const auto queue = Fake<VkQueue>(0xf600);
    auto& early = QueueSubmitter::For(device, queue, FirstSubmit);
    early.WaitSubmitReturned(early.Enqueue(JobFor(11)));
    QueueSubmitter::RetireDevice(device);
    Require(QueueSubmitter::Existing(queue) == nullptr, "the early retirement left the device's worker registered");
    const int before = secondSubmits.load(std::memory_order_relaxed);
    auto& cleanup = QueueSubmitter::For(device, queue, SecondSubmit);
    Require(&cleanup != &early, "a cleanup submission after the early retirement found the stopped worker");
    Require(QueueSubmitter::Existing(queue) == &cleanup, "the cleanup worker is not registered");
    cleanup.WaitSubmitReturned(cleanup.Enqueue(JobFor(12)));
    Require(secondSubmits.load(std::memory_order_relaxed) == before + 1, "a cleanup submission after the early retirement was not submitted");
    {
        const QueueAccess access(queue);
    }
    QueueSubmitter::RetireDevice(device);
    Require(QueueSubmitter::Existing(queue) == nullptr, "the final retirement left the cleanup worker registered");
    Require(Refused(cleanup, 13), "the cleanup worker accepted a job after the final retirement");
    Require(Refused(early, 14), "the early worker accepted a job after its retirement");
}

}

int main() {
    constexpr std::pair<const char*, void (*)()> cases[]{
        {"ordered", ordered},
        {"waits for hold and bind", waitsForHoldAndBind},
        {"retired with its device", retiredWithItsDevice},
        {"stale device replaced", staleDeviceReplaced},
        {"drained before access and retirement", drainedBeforeAccessAndRetirement},
        {"failure reaches its job", failureReachesItsJob},
        {"nothing queued after a failed submit", nothingQueuedAfterAFailedSubmit},
        {"no worker admitted while its device retires", noWorkerAdmittedWhileItsDeviceRetires},
        {"cleanup between retirements", cleanupBetweenRetirements},
    };
    int failed = 0;
    for (const auto& [name, run] : cases) {
        try {
            run();
        } catch (const std::exception& error) {
            std::fprintf(stderr, "FAIL %s: %s\n", name, error.what());
            ++failed;
        }
    }
    if (failed != 0) return 1;
    std::printf("queue submitter: %zu cases passed\n", std::size(cases));
    return 0;
}
