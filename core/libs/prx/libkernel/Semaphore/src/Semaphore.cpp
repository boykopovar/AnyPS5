#include "prx/libkernel/Semaphore/include/Semaphore.hpp"
#include "prx/libkernel/include/Api.hpp"
#include "prx/libkernel/Time/include/Time.hpp"
#include "prx/libc/include/General.hpp"
#include "prx/libc/include/GuestErrno.hpp"
#include <algorithm>
#include <chrono>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <memory>

#include <memory>
#include <stdexcept>
#include <string>
#include <unordered_map>
#include <utility>

#include "prx/libc/include/SyncTrace.hpp"

KernelSemaPrivate::KernelSemaPrivate(std::int32_t initCount, std::int32_t maxCount, std::string name, bool isFifo)
 : name(std::move(name)), tokenCount(initCount), initCount(initCount), maxCount(maxCount), isFifo(isFifo) {
}

static int FailWithErrno(int result) {
 *__error_nid_postfix() = result & 0xffff;
 return result;
}

static bool TraceSync() {
 static const bool enabled = std::getenv("APS5_TRACE_SYNC") != nullptr && SyncTraceRingMode_nid_no_patch() == 0;
 return enabled;
}

static bool TraceRing() {
 static const unsigned mode = SyncTraceRingMode_nid_no_patch();
 return mode != 0;
}

static std::mutex liveSemasMutex;
static std::unordered_map<KernelSema, std::shared_ptr<KernelSemaPrivate>> liveSemas;
static std::uintptr_t lastSemaHandle = 0;

static std::shared_ptr<KernelSemaPrivate> FindSema(KernelSema handle) {
 std::lock_guard<std::mutex> lock(liveSemasMutex);
 const auto found = liveSemas.find(handle);
 return found == liveSemas.end() ? nullptr : found->second;
}

std::shared_ptr<KernelSemaPrivate> KernelSemaObjectForTests_nid_no_patch(KernelSema handle) {
 return FindSema(handle);
}

namespace {

void WakeSatisfiedWaiters(KernelSemaPrivate* sem) {
 for (auto it = sem->queue.begin(); it != sem->queue.end();) {
  KernelSemaWaiter* waiter = *it;
  if (waiter->need > sem->tokenCount) break;
  sem->tokenCount -= waiter->need;
  waiter->outcome = KernelSemaWaiter::Outcome::Acquired;
  it = sem->queue.erase(it);
  waiter->wake.NotifyOne();
 }
}

void ReleaseAllWaiters(KernelSemaPrivate* sem, KernelSemaWaiter::Outcome outcome) {
 for (KernelSemaWaiter* waiter : sem->queue) {
  waiter->outcome = outcome;
  waiter->wake.NotifyOne();
 }
 sem->queue.clear();
}

struct SemaWaiterExit {
 KernelSemaPrivate* sem;
 KernelSemaWaiter* waiter;
 std::uint64_t generation;
 bool* cleaned;
};

void ReleaseSemaWaiterOnThreadExit(void* raw) {
 auto* context = static_cast<SemaWaiterExit*>(raw);
 std::lock_guard<std::mutex> lock(context->sem->mutex);
 KernelSemaPrivate* sem = context->sem;
 KernelSemaWaiter* waiter = context->waiter;
 *context->cleaned = true;
 --sem->waiterCount;
 if (waiter->outcome == KernelSemaWaiter::Outcome::Pending) {
  sem->queue.remove(waiter);
 } else if (waiter->outcome == KernelSemaWaiter::Outcome::Acquired && !sem->deleted && sem->cancelGeneration == context->generation) {
  if (sem->tokenCount <= sem->maxCount - waiter->need) sem->tokenCount += waiter->need;
  else sem->tokenCount = sem->maxCount;
 }
 if (!sem->deleted) WakeSatisfiedWaiters(sem);
 if (sem->deleted) sem->condition.NotifyAll();
}

}  // namespace

extern "C" {

int APS5_VABI sceKernelCreateSema(KernelSema* sem, const char* name, uint32_t attr, int init, int max, void* opt) {
 (void)opt;
 if (sem == nullptr) {
  GuestFault_nid_no_patch(__func__);
 }
 if ((attr & ~0x103u) != 0 || (attr & 3u) == 3u || name == nullptr || init < 0 || max <= 0 || init > max) {
  return FailWithErrno(SCE_KERNEL_ERROR_EINVAL);
 }
 try {
  std::string nameCopy;
  const auto maximum = nameCopy.max_size();
  for (std::size_t capacity = 32;; capacity += std::min(capacity, maximum - capacity)) {
   const int error = CopyGuestString_nid_no_patch(name, capacity, nameCopy);
   if (error == 0) break;
   if (error != 63) return SceKernelError(error);
   if (capacity == maximum) return SCE_KERNEL_ERROR_ENOMEM;
  }
  auto created = std::make_shared<KernelSemaPrivate>(init, max, nameCopy, (attr & 3u) == 1u);
  created->priorityQueue = (attr & 3u) == 2u;
  KernelSema handle = nullptr;
  {
   std::lock_guard<std::mutex> lock(liveSemasMutex);
   handle = reinterpret_cast<KernelSema>(++lastSemaHandle);
   liveSemas.emplace(handle, std::move(created));
  }
  if (!GuestCopyOut_nid_no_patch(sem, &handle, sizeof(handle))) {
   std::lock_guard<std::mutex> lock(liveSemasMutex);
   liveSemas.erase(handle);
   return SCE_KERNEL_ERROR_EFAULT;
  }
  if (TraceRing()) SyncTraceRecord_nid_no_patch(SyncTraceCreate, handle, nameCopy.c_str(), static_cast<std::uint32_t>(init) | (static_cast<std::uint64_t>(attr) << 32), static_cast<std::uint64_t>(static_cast<std::uint32_t>(max)));
  if (TraceSync()) std::fprintf(stderr, "[sema] create %p '%s' attr=0x%x init=%d max=%d\n", static_cast<void*>(handle), nameCopy.c_str(), attr, init, max);
 } catch (const std::bad_alloc&) {
  return SCE_KERNEL_ERROR_ENOMEM;
 }
 return KERNEL_SEMA_OK;
}

int APS5_VABI sceKernelPollSema(KernelSema handle, int need) {
 const auto sem = FindSema(handle);
 if (sem == nullptr) {
  return SCE_KERNEL_ERROR_ESRCH;
 }
 if (need <= 0 || need > sem->maxCount) {
  return SCE_KERNEL_ERROR_EINVAL;
 }

 std::lock_guard<std::mutex> lock(sem->mutex);
 if (sem->tokenCount < need) {
  const int have = sem->tokenCount;
  if (TraceRing()) SyncTraceRecord_nid_no_patch(SyncTracePoll, handle, sem->name.c_str(), static_cast<std::uint32_t>(need) | (static_cast<std::uint64_t>(static_cast<std::uint32_t>(have)) << 32), SCE_KERNEL_ERROR_EBUSY);
  return FailWithErrno(SCE_KERNEL_ERROR_EBUSY);
 }
 const int have = sem->tokenCount;
 sem->tokenCount -= need;
 if (TraceRing()) SyncTraceRecord_nid_no_patch(SyncTracePoll, handle, sem->name.c_str(), static_cast<std::uint32_t>(need) | (static_cast<std::uint64_t>(static_cast<std::uint32_t>(have)) << 32), KERNEL_SEMA_OK);
 return KERNEL_SEMA_OK;
}

int APS5_VABI sceKernelSignalSema(KernelSema handle, int count) {
 const auto sem = FindSema(handle);
 if (sem == nullptr) {
  return SCE_KERNEL_ERROR_ESRCH;
 }
 if (count <= 0) {
  return SCE_KERNEL_ERROR_EINVAL;
 }

 std::lock_guard<std::mutex> lock(sem->mutex);
 const void* caller = __builtin_return_address(0);
 if (count > sem->maxCount - sem->tokenCount) {
  return FailWithErrno(SCE_KERNEL_ERROR_EINVAL);
 }
 const auto before = sem->tokenCount;
 sem->tokenCount += count;
 if (TraceRing()) SyncTraceRecord_nid_no_patch(SyncTraceSignal, handle, sem->name.c_str(), static_cast<std::uint32_t>(count), static_cast<std::uint32_t>(before) | (static_cast<std::uint64_t>(static_cast<std::uint32_t>(sem->tokenCount)) << 32));
 if (TraceSync()) std::fprintf(stderr, "[sema] signal %p '%s' count=%d have=%d->%d caller=%p\n", static_cast<void*>(handle), sem->name.c_str(), count, before, sem->tokenCount, caller);
 WakeSatisfiedWaiters(sem.get());
 return KERNEL_SEMA_OK;
}

int APS5_VABI sceKernelWaitSema(KernelSema handle, int need, KernelUseconds* time) {
 const auto sem = FindSema(handle);
 if (sem == nullptr) {
  return FailWithErrno(SCE_KERNEL_ERROR_ESRCH);
 }
 KernelUseconds requestedTime = 0;
 if (time != nullptr && (!GuestCopyIn_nid_no_patch(&requestedTime, time, sizeof(requestedTime)) || !GuestCopyOut_nid_no_patch(time, &requestedTime, sizeof(requestedTime)))) {
  return SCE_KERNEL_ERROR_EFAULT;
 }
 if (need <= 0 || need > sem->maxCount) {
  return FailWithErrno(SCE_KERNEL_ERROR_EINVAL);
 }
#ifndef _WIN32
 struct DeliverAfterUnlock {
  ~DeliverAfterUnlock() { TimedWait::DeliverDeferred(); }
 } deliverAfterUnlock;
 TimedWait::DeliveryDeferral deferral;
#endif
 std::unique_lock<std::mutex> lock(sem->mutex);
 const void* caller = __builtin_return_address(0);
 if (TraceSync()) {
  KernelUseconds tracedTime = 0;
  const bool readable = time != nullptr && GuestCopyIn_nid_no_patch(&tracedTime, time, sizeof(tracedTime));
  const long long timeout = time == nullptr ? -1LL : readable ? static_cast<long long>(tracedTime) : -2LL;
  std::fprintf(stderr, "[sema] wait begin %p '%s' need=%d have=%d timeout=%lld caller=%p\n", static_cast<void*>(handle), sem->name.c_str(), need, sem->tokenCount, timeout, caller);
 }
 if (TraceRing()) {
  KernelUseconds ringTime = 0;
  const bool ringReadable = time != nullptr && GuestCopyIn_nid_no_patch(&ringTime, time, sizeof(ringTime));
  SyncTraceRecord_nid_no_patch(SyncTraceWaitBegin, handle, sem->name.c_str(), static_cast<std::uint32_t>(need) | (static_cast<std::uint64_t>(static_cast<std::uint32_t>(sem->tokenCount)) << 32), time != nullptr && ringReadable ? static_cast<std::uint64_t>(ringTime) : ~std::uint64_t{0});
 }
 const auto traceSyncWaitEnd = [&](int result) {
  if (TraceRing()) SyncTraceRecord_nid_no_patch(SyncTraceWaitEnd, handle, sem->name.c_str(), static_cast<std::uint32_t>(result), static_cast<std::uint64_t>(static_cast<std::uint32_t>(sem->tokenCount)));
  if (TraceSync()) std::fprintf(stderr, "[sema] wait end %p '%s' result=0x%x have=%d caller=%p\n", static_cast<void*>(handle), sem->name.c_str(), result, sem->tokenCount, caller);
 };
 if (sem->deleted) {
  traceSyncWaitEnd(SCE_KERNEL_ERROR_EACCES);
  return SCE_KERNEL_ERROR_EACCES;
 }
 if (sem->tokenCount >= need) {
  sem->tokenCount -= need;
  traceSyncWaitEnd(KERNEL_SEMA_OK);
  return KERNEL_SEMA_OK;
 }
 if (time != nullptr && requestedTime == 0) {
  if (KernelTraceWaitEnabled()) KernelTraceWait_nid_postfix("sema", caller, 0, true);
  traceSyncWaitEnd(SCE_KERNEL_ERROR_ETIMEDOUT);
  return FailWithErrno(SCE_KERNEL_ERROR_ETIMEDOUT);
 }
 const std::uint64_t generation = sem->cancelGeneration;
 KernelSemaWaiter waiter{need};
 if (sem->priorityQueue && scePthreadGetprio(scePthreadSelf(), &waiter.priority) == 0) {
  const auto lower = std::find_if(sem->queue.begin(), sem->queue.end(), [&](const KernelSemaWaiter* queued) { return queued->priority > waiter.priority; });
  sem->queue.insert(lower, &waiter);
 } else {
  sem->queue.push_back(&waiter);
 }
 ++sem->waiterCount;
 bool cleanedUp = false;
 struct WaiterGuard {
  KernelSemaPrivate* sem;
  KernelSemaWaiter* waiter;
  bool* cleaned;
  ~WaiterGuard() {
   if (*cleaned) return;
   --sem->waiterCount;
   if (waiter->outcome == KernelSemaWaiter::Outcome::Pending) {
    sem->queue.remove(waiter);
   }
   if (sem->deleted) sem->condition.NotifyAll();
  }
 } waiterGuard{sem.get(), &waiter, &cleanedUp};
 SemaWaiterExit exitContext{sem.get(), &waiter, generation, &cleanedUp};
 TimedWait::ThreadExitCleanup exitCleanup;
 exitCleanup.Register(ReleaseSemaWaiterOnThreadExit, &exitContext);

 const bool traceWaits = KernelTraceWaitEnabled();
 const auto waitStart = traceWaits ? std::chrono::steady_clock::now() : std::chrono::steady_clock::time_point{};
 const auto traceWait = [&](bool timedOut) {
  if (traceWaits) KernelTraceWait_nid_postfix("sema", caller, static_cast<std::uint64_t>(std::chrono::duration_cast<std::chrono::nanoseconds>(std::chrono::steady_clock::now() - waitStart).count()), timedOut);
 };
 const auto released = [&] { return waiter.outcome != KernelSemaWaiter::Outcome::Pending; };
 bool acquired = true;
 if (time == nullptr) {
  waiter.wake.Wait(lock, released);
  exitCleanup.Unregister();
 } else {
  const std::uint64_t deadline = TimedWait::DeadlineNanos(requestedTime);
  acquired = waiter.wake.WaitUntil(lock, deadline, released);
  exitCleanup.Unregister();
  const auto remaining = static_cast<KernelUseconds>(TimedWait::RemainingMicros(deadline));
  if (!GuestCopyOut_nid_no_patch(time, &remaining, sizeof(remaining))) {
   traceWait(!acquired);
   traceSyncWaitEnd(SCE_KERNEL_ERROR_EFAULT);
   return SCE_KERNEL_ERROR_EFAULT;
  }
 }
 traceWait(!acquired);
 if (waiter.outcome == KernelSemaWaiter::Outcome::Acquired) {
  traceSyncWaitEnd(KERNEL_SEMA_OK);
  return KERNEL_SEMA_OK;
 }
 if (waiter.outcome == KernelSemaWaiter::Outcome::Deleted) {
  traceSyncWaitEnd(SCE_KERNEL_ERROR_EACCES);
  return SCE_KERNEL_ERROR_EACCES;
 }
 if (waiter.outcome == KernelSemaWaiter::Outcome::Canceled) {
  traceSyncWaitEnd(SCE_KERNEL_ERROR_ECANCELED);
  return FailWithErrno(SCE_KERNEL_ERROR_ECANCELED);
 }
 traceSyncWaitEnd(SCE_KERNEL_ERROR_ETIMEDOUT);
 return FailWithErrno(SCE_KERNEL_ERROR_ETIMEDOUT);
}

int APS5_VABI sceKernelCancelSema(KernelSema handle, int count, int* threads) {
 const auto sem = FindSema(handle);
 if (sem == nullptr) {
  return FailWithErrno(SCE_KERNEL_ERROR_ESRCH);
 }

 std::lock_guard<std::mutex> lock(sem->mutex);
 if (count > sem->maxCount) {
  return FailWithErrno(SCE_KERNEL_ERROR_EINVAL);
 }
 if (threads != nullptr) {
  const int waiting = static_cast<int>(sem->queue.size());
  if (!GuestCopyOut_nid_no_patch(threads, &waiting, sizeof(waiting))) return SCE_KERNEL_ERROR_EFAULT;
 }
 sem->tokenCount = count < 0 ? sem->initCount : count;
 ReleaseAllWaiters(sem.get(), KernelSemaWaiter::Outcome::Canceled);
 ++sem->cancelGeneration;
 if (TraceRing()) SyncTraceRecord_nid_no_patch(SyncTraceCancel, handle, sem->name.c_str(), static_cast<std::uint64_t>(static_cast<std::int64_t>(count)), KERNEL_SEMA_OK);
 return KERNEL_SEMA_OK;
}

int APS5_VABI sceKernelDeleteSema(KernelSema handle) {
 std::shared_ptr<KernelSemaPrivate> sem;
 {
  std::lock_guard<std::mutex> lock(liveSemasMutex);
  const auto found = liveSemas.find(handle);
  if (found == liveSemas.end()) {
   return SCE_KERNEL_ERROR_ESRCH;
  }
  sem = std::move(found->second);
  liveSemas.erase(found);
 }

 std::unique_lock<std::mutex> lock(sem->mutex);
 sem->deleted = true;
 ReleaseAllWaiters(sem.get(), KernelSemaWaiter::Outcome::Deleted);
 sem->condition.Wait(lock, [&] { return sem->waiterCount == 0; });
 if (TraceRing()) SyncTraceRecord_nid_no_patch(SyncTraceDelete, handle, sem->name.c_str(), 0, 0);
 return KERNEL_SEMA_OK;
}

}
