#include "prx/libSceAgcDriver/Graphics/include/RecordingPool.hpp"

#include <algorithm>
#include <atomic>
#include <chrono>
#include <unordered_map>
#if defined(__x86_64__) || defined(_M_X64) || defined(__i386__) || defined(_M_IX86)
#include <immintrin.h>
#endif

namespace AgcDriver::Graphics {

namespace {

std::uint32_t RecordingThreadCount() {
    const auto hw = std::thread::hardware_concurrency();
    return hw >= 8u ? 4u : 2u;
}

std::atomic<std::uint64_t> recordedBuffers{0};
std::atomic<std::uint64_t> devicePoolsGeneration{1};

std::mutex& DevicePoolsMutex() {
    static std::mutex poolsMutex;
    return poolsMutex;
}

std::unordered_map<VkDevice, std::unique_ptr<RecordingPool>>& DevicePools() {
    static auto* pools = new std::unordered_map<VkDevice, std::unique_ptr<RecordingPool>>();
    return *pools;
}

}

std::uint64_t RecordingPool::RecordedBuffers() {
    return recordedBuffers.load(std::memory_order_relaxed);
}

struct RecordingPool::Returned {
    std::mutex mutex;
    std::vector<VkCommandBuffer> buffers;
    std::vector<VkCommandBuffer> primaryBuffers;
};

struct RecordingPool::Release {
    Release(std::shared_ptr<Returned> returned, VkCommandBuffer commands, bool primary = false) : returned(std::move(returned)), commands(commands), primary(primary) {}
    Release(const Release&) = delete;
    Release& operator=(const Release&) = delete;
    ~Release() {
        std::lock_guard lock(returned->mutex);
        if (primary) returned->primaryBuffers.push_back(commands);
        else returned->buffers.push_back(commands);
    }
    std::shared_ptr<Returned> returned;
    VkCommandBuffer commands;
    bool primary = false;
};

RecordingPool::RecordingPool(const Context& context)
    : device(context.device),
      queueFamily(context.queueFamily),
      createPool(context.Function<PFN_vkCreateCommandPool>("vkCreateCommandPool")),
      destroyPool(context.Function<PFN_vkDestroyCommandPool>("vkDestroyCommandPool")),
      allocateBuffers(context.Function<PFN_vkAllocateCommandBuffers>("vkAllocateCommandBuffers")),
      resetBuffer(context.Function<PFN_vkResetCommandBuffer>("vkResetCommandBuffer")),
      beginBuffer(context.Function<PFN_vkBeginCommandBuffer>("vkBeginCommandBuffer")),
      endBuffer(context.Function<PFN_vkEndCommandBuffer>("vkEndCommandBuffer")) {}

void RecordingPool::Start(std::uint32_t threads) {
    std::lock_guard lock(mutex);
    if (!workers.empty() || closing) return;
    workers.reserve(threads);
    pools.reserve(threads);
    for (std::uint32_t index = 0; index < threads; ++index) {
        VkCommandPoolCreateInfo info{VK_STRUCTURE_TYPE_COMMAND_POOL_CREATE_INFO};
        info.flags = VK_COMMAND_POOL_CREATE_RESET_COMMAND_BUFFER_BIT | VK_COMMAND_POOL_CREATE_TRANSIENT_BIT;
        info.queueFamilyIndex = queueFamily;
        VkCommandPool pool = VK_NULL_HANDLE;
        Check(createPool(device, &info, nullptr, &pool), "vkCreateCommandPool recording worker");
        pools.push_back(pool);
        workers.emplace_back([this, pool, returned = std::make_shared<Returned>()] { run(pool, returned); });
    }
}

void RecordingPool::Stop() {
    {
        std::lock_guard lock(mutex);
        if (closing) return;
        closing = true;
    }
    wake.notify_all();
    for (auto& worker : workers) worker.join();
    workers.clear();
    for (const auto pool : pools) destroyPool(device, pool, nullptr);
    pools.clear();
    if (inlinePool != VK_NULL_HANDLE) {
        destroyPool(device, inlinePool, nullptr);
        inlinePool = VK_NULL_HANDLE;
    }
    inlineReturned.reset();
}

void RecordingPool::Record(OrderedAssembly<Result>& assembly, std::uint64_t sequence, const Inheritance& inheritance, std::function<void(VkCommandBuffer)> record) {
    bool wakeWorker = false;
    {
        std::lock_guard lock(mutex);
        Require(!closing && !workers.empty(), "a draw was recorded on a stopped recording pool");
        tasks.push_back(Task{&assembly, sequence, inheritance, std::move(record), false});
        pendingTasks.fetch_add(1, std::memory_order_release);
        wakeWorker = sleepingWorkers.load(std::memory_order_relaxed) != 0;
    }
    if (wakeWorker) wake.notify_one();
}

void RecordingPool::RecordPrimary(OrderedAssembly<Result>& assembly, std::uint64_t sequence, std::function<void(VkCommandBuffer)> record) {
    bool wakeWorker = false;
    {
        std::lock_guard lock(mutex);
        Require(!closing && !workers.empty(), "a draw was recorded on a stopped recording pool");
        tasks.push_back(Task{&assembly, sequence, Inheritance{}, std::move(record), true});
        pendingTasks.fetch_add(1, std::memory_order_release);
        wakeWorker = sleepingWorkers.load(std::memory_order_relaxed) != 0;
    }
    if (wakeWorker) wake.notify_one();
}

void RecordingPool::RecordPrimaryBatch(OrderedAssembly<Result>& assembly, std::span<PrimaryBatchItem> items) {
    if (items.empty()) return;
    bool wakeWorkers = false;
    {
        std::lock_guard lock(mutex);
        Require(!closing && !workers.empty(), "a draw was recorded on a stopped recording pool");
        for (auto& item : items) {
            tasks.push_back(Task{&assembly, item.sequence, Inheritance{}, std::move(item.record), true});
        }
        pendingTasks.fetch_add(static_cast<std::uint32_t>(items.size()), std::memory_order_release);
        wakeWorkers = sleepingWorkers.load(std::memory_order_relaxed) != 0;
    }
    if (wakeWorkers) wake.notify_all();
}

RecordingPool::Result RecordingPool::RecordPrimaryInline(const std::function<void(VkCommandBuffer)>& record) {
    if (inlinePool == VK_NULL_HANDLE) {
        VkCommandPoolCreateInfo info{VK_STRUCTURE_TYPE_COMMAND_POOL_CREATE_INFO};
        info.flags = VK_COMMAND_POOL_CREATE_RESET_COMMAND_BUFFER_BIT | VK_COMMAND_POOL_CREATE_TRANSIENT_BIT;
        info.queueFamilyIndex = queueFamily;
        Check(createPool(device, &info, nullptr, &inlinePool), "vkCreateCommandPool recording inline");
        inlineReturned = std::make_shared<Returned>();
    }
    Result result;
    bool recording = false;
    try {
        result.commands = acquire(inlinePool, *inlineReturned, true);
        VkCommandBufferBeginInfo begin{VK_STRUCTURE_TYPE_COMMAND_BUFFER_BEGIN_INFO};
        begin.flags = VK_COMMAND_BUFFER_USAGE_ONE_TIME_SUBMIT_BIT;
        Check(beginBuffer(result.commands, &begin), "vkBeginCommandBuffer recording inline primary");
        recording = true;
        record(result.commands);
        recording = false;
        Check(endBuffer(result.commands), "vkEndCommandBuffer recording inline primary");
        result.release = std::make_shared<Release>(inlineReturned, result.commands, true);
        recordedBuffers.fetch_add(1, std::memory_order_relaxed);
    } catch (...) {
        if (recording) resetBuffer(result.commands, 0);
        if (result.commands != VK_NULL_HANDLE) {
            std::lock_guard lock(inlineReturned->mutex);
            inlineReturned->primaryBuffers.push_back(result.commands);
        }
        result = Result{};
        result.error = std::current_exception();
    }
    return result;
}

VkCommandBuffer RecordingPool::acquire(VkCommandPool pool, Returned& returned, bool primary) const {
    {
        std::lock_guard lock(returned.mutex);
        auto& list = primary ? returned.primaryBuffers : returned.buffers;
        if (!list.empty()) {
            const auto commands = list.back();
            list.pop_back();
            return commands;
        }
    }
    VkCommandBufferAllocateInfo allocation{VK_STRUCTURE_TYPE_COMMAND_BUFFER_ALLOCATE_INFO};
    allocation.commandPool = pool;
    allocation.level = primary ? VK_COMMAND_BUFFER_LEVEL_PRIMARY : VK_COMMAND_BUFFER_LEVEL_SECONDARY;
    allocation.commandBufferCount = 1;
    VkCommandBuffer commands = VK_NULL_HANDLE;
    Check(allocateBuffers(device, &allocation, &commands), "vkAllocateCommandBuffers recording worker");
    return commands;
}

void RecordingPool::run(VkCommandPool pool, const std::shared_ptr<Returned>& returned) {
    for (;;) {
        Task task;
        if (pendingTasks.load(std::memory_order_acquire) == 0) {
            for (std::uint32_t spin = 0; spin < 256u; ++spin) {
                if (pendingTasks.load(std::memory_order_acquire) != 0) break;
#if defined(__x86_64__) || defined(_M_X64) || defined(__i386__) || defined(_M_IX86)
                _mm_pause();
#endif
            }
        }
        {
            std::unique_lock lock(mutex);
            if (!closing && tasks.empty()) {
                sleepingWorkers.fetch_add(1, std::memory_order_acq_rel);
                wake.wait(lock, [&] { return closing || !tasks.empty(); });
                sleepingWorkers.fetch_sub(1, std::memory_order_release);
            }
            if (tasks.empty()) return;
            task = std::move(tasks.front());
            tasks.pop_front();
            pendingTasks.fetch_sub(1, std::memory_order_release);
        }
        Result result;
        bool recording = false;
        try {
            result.commands = acquire(pool, *returned, task.primary);
            if (task.primary) {
                VkCommandBufferBeginInfo begin{VK_STRUCTURE_TYPE_COMMAND_BUFFER_BEGIN_INFO};
                begin.flags = VK_COMMAND_BUFFER_USAGE_ONE_TIME_SUBMIT_BIT;
                Check(beginBuffer(result.commands, &begin), "vkBeginCommandBuffer recording worker primary");
            } else {
                const std::vector<VkFormat> colors(task.inheritance.colorAttachments, VK_FORMAT_UNDEFINED);
                VkCommandBufferInheritanceRenderingInfoKHR rendering{VK_STRUCTURE_TYPE_COMMAND_BUFFER_INHERITANCE_RENDERING_INFO_KHR};
                rendering.colorAttachmentCount = task.inheritance.colorAttachments;
                rendering.pColorAttachmentFormats = colors.empty() ? nullptr : colors.data();
                rendering.depthAttachmentFormat = task.inheritance.depthFormat;
                rendering.stencilAttachmentFormat = task.inheritance.stencilFormat;
                rendering.rasterizationSamples = task.inheritance.samples;
                VkCommandBufferInheritanceInfo inheritance{VK_STRUCTURE_TYPE_COMMAND_BUFFER_INHERITANCE_INFO, &rendering};
                VkCommandBufferBeginInfo begin{VK_STRUCTURE_TYPE_COMMAND_BUFFER_BEGIN_INFO};
                begin.flags = VK_COMMAND_BUFFER_USAGE_ONE_TIME_SUBMIT_BIT | VK_COMMAND_BUFFER_USAGE_RENDER_PASS_CONTINUE_BIT;
                begin.pInheritanceInfo = &inheritance;
                Check(beginBuffer(result.commands, &begin), "vkBeginCommandBuffer recording worker");
            }
            recording = true;
            task.record(result.commands);
            recording = false;
            Check(endBuffer(result.commands), "vkEndCommandBuffer recording worker");
            result.release = std::make_shared<Release>(returned, result.commands, task.primary);
            recordedBuffers.fetch_add(1, std::memory_order_relaxed);
        } catch (...) {
            if (recording) resetBuffer(result.commands, 0);
            if (result.commands != VK_NULL_HANDLE) {
                std::lock_guard lock(returned->mutex);
                if (task.primary) returned->primaryBuffers.push_back(result.commands);
                else returned->buffers.push_back(result.commands);
            }
            result = Result{};
            result.error = std::current_exception();
        }
        task.assembly->Submit(task.sequence, std::move(result));
    }
}

RecordingPool& DeviceRecordingPool(const Context& context) {
    thread_local std::uint64_t cachedGen = 0;
    thread_local VkDevice cachedDevice = VK_NULL_HANDLE;
    thread_local RecordingPool* cachedPool = nullptr;
    const auto gen = devicePoolsGeneration.load(std::memory_order_acquire);
    if (cachedGen == gen && cachedDevice == context.device && cachedPool != nullptr) return *cachedPool;
    std::lock_guard lock(DevicePoolsMutex());
    auto& pool = DevicePools()[context.device];
    if (pool == nullptr) {
        auto started = std::make_unique<RecordingPool>(context);
        started->Start(RecordingThreadCount());
        pool = std::move(started);
    }
    cachedGen = gen;
    cachedDevice = context.device;
    cachedPool = pool.get();
    return *pool;
}

void DestroyRecordingPools(const Context& context) {
    std::unique_ptr<RecordingPool> pool;
    {
        std::lock_guard lock(DevicePoolsMutex());
        auto& pools = DevicePools();
        const auto found = pools.find(context.device);
        if (found == pools.end()) return;
        pool = std::move(found->second);
        pools.erase(found);
        devicePoolsGeneration.fetch_add(1, std::memory_order_release);
    }
    if (pool != nullptr) pool->Stop();
}

}
