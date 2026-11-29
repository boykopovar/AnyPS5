#include "prx/libkernel/include/Api.hpp"
#include <array>
#include <cerrno>
#include <chrono>
#include <condition_variable>
#include <cstddef>
#include <cstdint>
#include <exception>
#include <list>
#include <limits>
#include <mutex>
#include <optional>
#include <stdexcept>
#include <thread>
#include <utility>
#include "SceTypes.hpp"
#include "prx/libc/include/General.hpp"
#include "prx/libc/include/GuestArena.hpp"
#include "prx/libc/include/PreciseWait.hpp"
#include "prx/libkernel/File/include/ArchivedFile.hpp"
#include "prx/libkernel/File/include/DirectoryDescriptor.hpp"
#include "prx/libkernel/File/include/File.hpp"
#include "prx/libkernel/File/include/SharedMemory.hpp"
#include "prx/libkernel/KernelErrors.hpp"

#ifdef ANYPS5_AIO_TESTING
#include <atomic>
#include "tests/AioTest.hpp"
#endif

#ifndef _WIN32
#include <fcntl.h>
#include <unistd.h>
#endif

namespace {

constexpr std::int32_t AioProcessing = 2;
constexpr std::int32_t AioCompleted = 3;
constexpr std::int32_t AioReported = 0x10000;
constexpr std::int32_t AioMaxQueues = 512;
constexpr std::int32_t AioRequestNumMax = 128;
constexpr std::int32_t AioIdNumMax = 128;
constexpr std::uint32_t AioWaitAnd = 1;
constexpr std::uint32_t AioWaitOr = 2;
constexpr std::int32_t AioSchedulingWindowMax = 128;
constexpr std::int32_t AioDelayedCountMax = 128;
constexpr std::uint32_t AioSplitSizeMax = 0x1000000;
constexpr std::uint32_t AioSplitChunkSizeMax = 0x1000000;
constexpr std::int32_t AioPriorityLow = 1;
constexpr std::int32_t AioPriorityHigh = 3;
constexpr std::int32_t AioDefaultSchedulingWindow = 32;
constexpr std::int32_t AioDefaultDelayedCountLimit = 32;
constexpr std::uint32_t AioDefaultSplitSize = 0x100000;

struct RequestState {
    std::int32_t id = 0;
    std::int32_t state = 0;
    std::exception_ptr failure;
};

class AioDescriptor {
public:
    ~AioDescriptor() { Close(); }

    void Acquire(int source) {
        if (source < 0) return;
        const int nativeErrno = errno;
        int* const guestErrno = __error_nid_postfix();
        const int savedGuestErrno = *guestErrno;
        descriptor = RetainAioDescriptor_nid_no_patch(source);
        const int error = *guestErrno;
        *guestErrno = savedGuestErrno;
        errno = nativeErrno;
        if (descriptor < 0 && error != (SCE_KERNEL_ERROR_EBADF & 0xffff))
            throw std::runtime_error("AIO: cannot retain file descriptor");
    }

    int Get() const { return descriptor; }

    void Close() {
        if (descriptor >= 0) ReleaseAioDescriptor_nid_no_patch(std::exchange(descriptor, -1));
    }

    AioDescriptor() = default;
    AioDescriptor(const AioDescriptor&) = delete;
    AioDescriptor& operator=(const AioDescriptor&) = delete;

private:
    int descriptor = -1;
};

struct Batch {
    std::array<KernelAioRwRequest, AioRequestNumMax> requests{};
    std::array<AioDescriptor, AioRequestNumMax> descriptors{};
    std::array<std::int32_t, AioRequestNumMax> ids{};
    std::int32_t size = 0;
    bool write = false;
    bool multiple = false;
};

struct AioState {
    std::mutex mutex;
    std::condition_variable changed;
    std::condition_variable completed;
    std::list<Batch> queued;
    std::array<RequestState, AioMaxQueues - 1> requests{};
    std::int64_t nextId = 1;
};

AioState& Aio() {
    static auto* state = new AioState;
    return *state;
}

#ifdef ANYPS5_AIO_TESTING
std::atomic<std::int32_t> g_processingWaiters{0};

class ProcessingWaiter {
public:
    ~ProcessingWaiter() {
        if (observed) g_processingWaiters.fetch_sub(1);
    }

    void Observe() {
        if (observed) return;
        g_processingWaiters.fetch_add(1);
        observed = true;
    }

private:
    bool observed = false;
};
#endif

RequestState* FindLocked(std::int32_t id) {
    if (id <= 0) return nullptr;
    for (auto& request : Aio().requests) {
        if (request.id == id) return &request;
    }
    return nullptr;
}

class Reservation {
public:
    explicit Reservation(std::int32_t count) : count(count) {
        auto& aio = Aio();
        std::lock_guard lock(aio.mutex);
        std::array<RequestState*, AioRequestNumMax> slots{};
        std::int32_t available = 0;
        for (auto& request : aio.requests) {
            if (request.id == 0) slots[available++] = &request;
            if (available == count) break;
        }
        if (available != count) throw std::runtime_error("AIO: host request registry exhausted");
        if (aio.nextId + count - 1 > std::numeric_limits<std::int32_t>::max())
            throw std::runtime_error("AIO: host request identities exhausted");
        for (std::int32_t index = 0; index < count; ++index) {
            ids[index] = static_cast<std::int32_t>(aio.nextId++);
            *slots[index] = {ids[index], AioProcessing, {}};
        }
    }

    ~Reservation() {
        if (published) return;
        std::lock_guard lock(Aio().mutex);
        for (std::int32_t index = 0; index < count; ++index) {
            if (auto* request = FindLocked(ids[index])) *request = {};
        }
        Aio().completed.notify_all();
    }

    Reservation(const Reservation&) = delete;
    Reservation& operator=(const Reservation&) = delete;

    bool Publish(std::int32_t* output, std::list<Batch>& batch) {
        auto& aio = Aio();
        batch.front().ids = ids;
        if (!GuestCopyOut_nid_no_patch(output, ids.data(), static_cast<std::size_t>(count) * sizeof(ids[0]))) return false;
        std::lock_guard lock(aio.mutex);
        aio.queued.splice(aio.queued.end(), batch);
        published = true;
        aio.changed.notify_one();
        return true;
    }

private:
    std::array<std::int32_t, AioRequestNumMax> ids{};
    std::int32_t count;
    bool published = false;
};

std::int32_t StateLocked(std::int32_t id) {
    const auto* request = FindLocked(id);
    return request != nullptr ? request->state : SCE_KERNEL_ERROR_ESRCH;
}

std::int32_t ReportLocked(std::int32_t id) {
    auto* request = FindLocked(id);
    if (request == nullptr) return SCE_KERNEL_ERROR_ESRCH;
    if (request->failure) std::rethrow_exception(request->failure);
    const auto state = request->state;
    if (state != AioProcessing) request->state |= AioReported;
    return state;
}

std::int32_t CancelLocked(std::int32_t id) {
    const std::int32_t state = StateLocked(id);
    if (state == SCE_KERNEL_ERROR_ESRCH) return state;
    return state & ~AioReported;
}

std::int32_t DeleteLocked(std::int32_t id) {
    auto* request = FindLocked(id);
    if (request == nullptr) return SCE_KERNEL_ERROR_ESRCH;
    *request = {};
    return 0;
}

void RequireFinishedLocked(std::int32_t id, const char* function) {
    if (StateLocked(id) == AioProcessing) NotImplemented_nid_no_patch(function);
}

std::int64_t NativePread(std::int32_t fd, void* buf, std::size_t nbyte, std::int64_t offset) {
    if (File::IsVirtualDirectoryDescriptor(fd)) { errno = EISDIR; return -1; }
    const GuestArena::HostWrite destination(buf, nbyte);
    if (!destination.Open()) {
        errno = EFAULT;
        return -1;
    }
    if (const auto archived = File::ReadArchivedFile(fd, buf, nbyte, &offset)) {
        if (*archived >= 0) return *archived;
        errno = static_cast<int>(-*archived);
        return -1;
    }
#ifdef _WIN32
    if (offset < 0) {
        errno = EINVAL;
        return -1;
    }
    return NativePositioned_nid_no_patch(fd, buf, nbyte, offset, false);
#else
    const iovec whole{buf, nbyte};
    const auto parts = File::TransferInParts(fd, &whole, 1, &offset, false);
    return parts == -2 ? static_cast<std::int64_t>(::pread(fd, buf, nbyte, static_cast<off_t>(offset))) : parts;
#endif
}

std::int64_t NativePwrite(std::int32_t fd, const void* buf, std::size_t nbyte, std::int64_t offset) {
    if (File::IsVirtualDirectoryDescriptor(fd)) { errno = EISDIR; return -1; }
    if (offset < 0) {
        errno = EINVAL;
        return -1;
    }
    GuestArena::GuestArenaPrepareHostRead_nid_no_patch(buf, nbyte);
#ifdef _WIN32
    return NativePositioned_nid_no_patch(fd, const_cast<void*>(buf), nbyte, offset, true);
#else
    const auto result = File::PwriteSharedMemory_nid_no_patch(fd, buf, nbyte, offset);
    if (result != -2) return result;
    const iovec whole{const_cast<void*>(buf), nbyte};
#ifdef __APPLE__
    if (const auto appended = File::WritevAtEnd(fd, &whole, 1); appended != -2) return appended;
#endif
    const auto parts = File::TransferInParts(fd, &whole, 1, &offset, true);
    return parts == -2 ? static_cast<std::int64_t>(::pwrite(fd, buf, nbyte, static_cast<off_t>(offset))) : parts;
#endif
}

bool CanWrite(void* output, std::size_t bytes) {
    if (GuestWritable_nid_no_patch(output, bytes)) return true;
    const int savedErrno = errno;
    const GuestArena::HostWrite guard(output, bytes);
    const bool writable = guard.Open() && GuestWritable_nid_no_patch(output, bytes);
    errno = savedErrno;
    return writable;
}

void RunRequest(const KernelAioRwRequest& req, bool write) {
    if (!CanWrite(req.result, sizeof(*req.result))) throw std::runtime_error("AIO: completion buffer is not writable");
    const std::int64_t done = write
        ? NativePwrite(req.fd, req.buf, req.nbyte, req.offset)
        : NativePread(req.fd, req.buf, req.nbyte, req.offset);
    KernelAioResult result{};
    result.return_value = done;
    result.state = AioCompleted;
    if (done < 0) {
        const int error = errno;
        result.return_value = SCE_KERNEL_ERROR_EIO;
        if (error == EBADF) result.return_value = SCE_KERNEL_ERROR_EBADF;
        if (error == EFAULT) result.return_value = SCE_KERNEL_ERROR_EFAULT;
        if (error == EINVAL) result.return_value = SCE_KERNEL_ERROR_EINVAL;
        if (error == EISDIR) result.return_value = SCE_KERNEL_ERROR_EISDIR;
    }
    if (!GuestCopyOut_nid_no_patch(req.result, &result, sizeof(result)))
        throw std::runtime_error("AIO: completion buffer is not writable");
}

void Complete(std::int32_t id, std::exception_ptr failure) {
    std::lock_guard lock(Aio().mutex);
    auto* state = FindLocked(id);
    state->failure = std::move(failure);
    state->state = AioCompleted;
    Aio().completed.notify_all();
}

void RunBatch(Batch& batch) {
    std::exception_ptr failure;
    for (std::int32_t index = 0; index < batch.size; ++index) {
        if (!failure || batch.multiple) {
            try {
                batch.requests[index].fd = batch.descriptors[index].Get();
                RunRequest(batch.requests[index], batch.write);
            } catch (...) {
                failure = std::current_exception();
            }
        }
        batch.descriptors[index].Close();
        if (batch.multiple) Complete(batch.ids[index], std::exchange(failure, {}));
    }
    if (!batch.multiple) Complete(batch.ids[0], std::move(failure));
}

void Worker() {
    auto& aio = Aio();
    for (;;) {
        std::list<Batch> work;
        {
            std::unique_lock lock(aio.mutex);
            aio.changed.wait(lock, [&] { return !aio.queued.empty(); });
            work.splice(work.begin(), aio.queued, aio.queued.begin());
        }
        RunBatch(work.front());
    }
}

int SubmitCommands(const KernelAioRwRequest* req, std::int32_t size, std::int32_t prio, bool write, bool multiple, std::int32_t* id) {
    if (req == nullptr || id == nullptr) return SCE_KERNEL_ERROR_EFAULT;
    if (size <= 0 || size > AioRequestNumMax || prio < AioPriorityLow || prio > AioPriorityHigh) return SCE_KERNEL_ERROR_EINVAL;
    std::list<Batch> pending;
    auto& batch = pending.emplace_back();
    batch.size = size;
    batch.write = write;
    batch.multiple = multiple;
    const auto bytes = static_cast<std::size_t>(size) * sizeof(batch.requests[0]);
    if (!GuestCopyIn_nid_no_patch(batch.requests.data(), req, bytes)) return SCE_KERNEL_ERROR_EFAULT;
    for (std::int32_t i = 0; i < size; ++i) {
        const auto* result = batch.requests[i].result;
        if (result == nullptr) return SCE_KERNEL_ERROR_EFAULT;
    }
    const std::int32_t count = multiple ? size : 1;
    const std::size_t idBytes = static_cast<std::size_t>(count) * sizeof(*id);
    if (!CanWrite(id, idBytes)) return SCE_KERNEL_ERROR_EFAULT;
    Reservation reservation(count);
    for (std::int32_t i = 0; i < size; ++i) {
        auto& request = batch.requests[i];
        if (!CanWrite(request.result, sizeof(*request.result))) return SCE_KERNEL_ERROR_EFAULT;
        if (request.fd >= 0 && !DescriptorIsOpen_nid_no_patch(request.fd)) request.fd = -1;
    }
    for (std::int32_t i = 0; i < size; ++i) batch.descriptors[i].Acquire(batch.requests[i].fd);
    static std::once_flag started;
    std::call_once(started, [] { std::thread(Worker).detach(); });
    return reservation.Publish(id, pending) ? 0 : SCE_KERNEL_ERROR_EFAULT;
}

int ValidateIds(const std::int32_t* id, std::int32_t num, const void* out) {
    if (id == nullptr || out == nullptr) return SCE_KERNEL_ERROR_EFAULT;
    if (num <= 0 || num > AioIdNumMax) return SCE_KERNEL_ERROR_EINVAL;
    return 0;
}

using IdArray = std::array<std::int32_t, AioIdNumMax>;

int CopyStateOut(std::int32_t* out, std::int32_t state, int result = 0) {
    return GuestCopyOut_nid_no_patch(out, &state, sizeof(state)) ? result : SCE_KERNEL_ERROR_EFAULT;
}

bool CopyIdsIn(IdArray& ids, const std::int32_t* guestIds, std::int32_t num) {
    return GuestCopyIn_nid_no_patch(ids.data(), guestIds, static_cast<std::size_t>(num) * sizeof(std::int32_t));
}

int CopyStatesOut(std::int32_t* out, const IdArray& states, std::int32_t num, int result = 0) {
    const std::size_t bytes = static_cast<std::size_t>(num) * sizeof(std::int32_t);
    return GuestCopyOut_nid_no_patch(out, states.data(), bytes) ? result : SCE_KERNEL_ERROR_EFAULT;
}

int WaitTimeout(const std::uint32_t* usec, std::optional<std::uint32_t>& limit, std::chrono::steady_clock::time_point start) {
    if (usec == nullptr) return 0;
    if (!limit) {
        std::uint32_t value = 0;
        if (!GuestCopyIn_nid_no_patch(&value, usec, sizeof(value))) return SCE_KERNEL_ERROR_EFAULT;
        limit = value;
    }
    if (*limit == 0) return 0;
    const auto elapsed = std::chrono::duration_cast<std::chrono::microseconds>(std::chrono::steady_clock::now() - start).count();
    return elapsed > static_cast<std::int64_t>(*limit) ? SCE_KERNEL_ERROR_ETIMEDOUT : 0;
}

int ApplyToIds(const std::int32_t* guestIds, std::int32_t num, std::int32_t* out, const char* function, bool requireFinished,
    std::int32_t (*operation)(std::int32_t)) {
    const int error = ValidateIds(guestIds, num, out);
    if (error != 0) return error;
    IdArray ids{};
    if (!CopyIdsIn(ids, guestIds, num)) return SCE_KERNEL_ERROR_EFAULT;
    IdArray states{};
    {
        std::lock_guard<std::mutex> lock(Aio().mutex);
        if (requireFinished) {
            for (std::int32_t i = 0; i < num; ++i) RequireFinishedLocked(ids[i], function);
        }
        for (std::int32_t i = 0; i < num; ++i) states[i] = operation(ids[i]);
    }
    return CopyStatesOut(out, states, num);
}

}

extern "C" {

#ifdef ANYPS5_AIO_TESTING
std::int32_t AioProcessingWaitersForTest_nid_no_patch() {
    return g_processingWaiters.load();
}

void AioAdvanceIdentityForTest_nid_no_patch(std::int64_t next) {
    std::lock_guard lock(Aio().mutex);
    if (next < Aio().nextId || next > static_cast<std::int64_t>(std::numeric_limits<std::int32_t>::max()) + 1)
        throw std::invalid_argument("AIO: invalid test identity advance");
    Aio().nextId = next;
}
#endif

int APS5_VABI sceKernelAioDeleteRequest(int32_t id, int32_t* ret) {
    if (ret == nullptr) return SCE_KERNEL_ERROR_EFAULT;
    std::int32_t result;
    {
        std::lock_guard<std::mutex> lock(Aio().mutex);
        RequireFinishedLocked(id, __func__);
        result = DeleteLocked(id);
    }
    return CopyStateOut(ret, result);
}

int APS5_VABI sceKernelAioDeleteRequests(int32_t* id, int32_t num, int32_t* ret) {
    return ApplyToIds(id, num, ret, __func__, true, DeleteLocked);
}

int APS5_VABI sceKernelAioCancelRequest(int32_t id, int32_t* state) {
    if (state == nullptr) return SCE_KERNEL_ERROR_EFAULT;
    std::int32_t result;
    {
        std::lock_guard<std::mutex> lock(Aio().mutex);
        RequireFinishedLocked(id, __func__);
        result = CancelLocked(id);
    }
    return CopyStateOut(state, result);
}

int APS5_VABI sceKernelAioCancelRequests(int32_t* id, int32_t num, int32_t* state) {
    return ApplyToIds(id, num, state, __func__, true, CancelLocked);
}

int APS5_VABI sceKernelAioInitializeImpl(void* param, int32_t size) {
    (void)param;
    (void)size;
    return 0;
}

void APS5_VABI sceKernelAioInitializeParam(void* param) {
    if (param == nullptr) throw std::invalid_argument("sceKernelAioInitializeParam: param is null");
    constexpr KernelAioSchedulingParam split{AioDefaultSchedulingWindow, AioDefaultDelayedCountLimit, 1u, AioDefaultSplitSize, AioDefaultSplitSize};
    constexpr KernelAioSchedulingParam unsplit{AioDefaultSchedulingWindow, AioDefaultDelayedCountLimit, 0u, 0u, 0u};
    constexpr KernelAioSchedulingParam scheduling[]{split, split, unsplit};
    if (!GuestCopyOut_nid_no_patch(param, scheduling, sizeof(scheduling)))
        throw std::invalid_argument("sceKernelAioInitializeParam: param is not writable");
}

int APS5_VABI sceKernelAioSetParam(KernelAioSchedulingParam* param, int32_t schedulingWindowSize, int32_t delayedCountLimit, uint32_t enableSplit, uint32_t splitSize, uint32_t splitChunkSize) {
    if (param == nullptr) throw std::invalid_argument("sceKernelAioSetParam: param is null");
    if (schedulingWindowSize < 0 || schedulingWindowSize > AioSchedulingWindowMax || delayedCountLimit < 0 || delayedCountLimit > AioDelayedCountMax || enableSplit > 1)
        return SCE_KERNEL_ERROR_EINVAL;
    if (enableSplit == 1 && (splitSize == 0 || splitSize > AioSplitSizeMax || splitChunkSize == 0 || splitChunkSize > AioSplitChunkSizeMax)) return SCE_KERNEL_ERROR_EINVAL;
    const KernelAioSchedulingParam value{schedulingWindowSize, delayedCountLimit, enableSplit, splitSize, splitChunkSize};
    return GuestCopyOut_nid_no_patch(param, &value, sizeof(value)) ? 0 : SCE_KERNEL_ERROR_EFAULT;
}

int APS5_VABI sceKernelAioSubmitReadCommands(KernelAioRwRequest* req, int32_t size, int32_t prio, int32_t* id) {
    return SubmitCommands(req, size, prio, false, false, id);
}

int APS5_VABI sceKernelAioSubmitWriteCommands(KernelAioRwRequest* req, int32_t size, int32_t prio, int32_t* id) {
    return SubmitCommands(req, size, prio, true, false, id);
}

int APS5_VABI sceKernelAioSubmitReadCommandsMultiple(KernelAioRwRequest* req, int32_t size, int32_t prio, int32_t* id) {
    return SubmitCommands(req, size, prio, false, true, id);
}

int APS5_VABI sceKernelAioSubmitWriteCommandsMultiple(KernelAioRwRequest* req, int32_t size, int32_t prio, int32_t* id) {
    return SubmitCommands(req, size, prio, true, true, id);
}

int APS5_VABI sceKernelAioPollRequest(int32_t id, int32_t* state) {
    if (state == nullptr) return SCE_KERNEL_ERROR_EFAULT;
    std::int32_t result;
    {
        std::lock_guard<std::mutex> lock(Aio().mutex);
        result = ReportLocked(id);
    }
    return CopyStateOut(state, result);
}

int APS5_VABI sceKernelAioWaitRequests(int32_t* id, int32_t num, int32_t* state, uint32_t mode, uint32_t* usec) {
    const int error = ValidateIds(id, num, state);
    if (error != 0) return error;
    if (mode != AioWaitAnd && mode != AioWaitOr) return SCE_KERNEL_ERROR_EINVAL;
    IdArray ids{};
    if (!CopyIdsIn(ids, id, num)) return SCE_KERNEL_ERROR_EFAULT;
    IdArray states{};
    const auto start = std::chrono::steady_clock::now();
    std::optional<std::uint32_t> limit;
#ifdef ANYPS5_AIO_TESTING
    ProcessingWaiter waiter;
#endif
    for (;;) {
        bool allDone = true;
        bool anyCompleted = false;
        bool reported = false;
        {
            std::unique_lock lock(Aio().mutex);
            for (int32_t i = 0; i < num; ++i) {
                const std::int32_t current = StateLocked(ids[i]);
                if (current == AioProcessing) allDone = false;
                if ((current & ~AioReported) == AioCompleted) anyCompleted = true;
            }
            if (allDone || (mode == AioWaitOr && anyCompleted)) {
                for (int32_t i = 0; i < num; ++i) states[i] = ReportLocked(ids[i]);
                reported = true;
            } else if (usec == nullptr || limit == 0u) {
#ifdef ANYPS5_AIO_TESTING
                waiter.Observe();
#endif
                Aio().completed.wait(lock);
                continue;
            }
        }
        if (reported) return CopyStatesOut(state, states, num);
#ifdef ANYPS5_AIO_TESTING
        waiter.Observe();
#endif
        const int timeout = WaitTimeout(usec, limit, start);
        if (timeout == SCE_KERNEL_ERROR_ETIMEDOUT) {
            {
                std::lock_guard<std::mutex> lock(Aio().mutex);
                for (int32_t i = 0; i < num; ++i) states[i] = ReportLocked(ids[i]);
            }
            return CopyStatesOut(state, states, num, timeout);
        }
        if (timeout != 0) return timeout;
        PreciseSleepUs(10);
    }
}

int APS5_VABI sceKernelAioWaitRequest(int32_t id, int32_t* state, uint32_t* usec) {
    if (state == nullptr) return SCE_KERNEL_ERROR_EFAULT;
    const auto start = std::chrono::steady_clock::now();
    std::optional<std::uint32_t> limit;
#ifdef ANYPS5_AIO_TESTING
    ProcessingWaiter waiter;
#endif
    for (;;) {
        std::int32_t current;
        {
            std::unique_lock lock(Aio().mutex);
            current = ReportLocked(id);
            if (current == AioProcessing && (usec == nullptr || limit == 0u)) {
#ifdef ANYPS5_AIO_TESTING
                waiter.Observe();
#endif
                Aio().completed.wait(lock);
                continue;
            }
        }
        if (current != AioProcessing) return CopyStateOut(state, current);
#ifdef ANYPS5_AIO_TESTING
        waiter.Observe();
#endif
        const int timeout = WaitTimeout(usec, limit, start);
        if (timeout == SCE_KERNEL_ERROR_ETIMEDOUT) return CopyStateOut(state, current, timeout);
        if (timeout != 0) return timeout;
        PreciseSleepUs(10);
    }
}

int APS5_VABI sceKernelAioPollRequests(int32_t* id, int32_t num, int32_t* state) {
    return ApplyToIds(id, num, state, __func__, false, ReportLocked);
}

}
