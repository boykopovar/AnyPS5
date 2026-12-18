#include "prx/libkernel/Semaphore/include/Semaphore.hpp"
#include "prx/libkernel/include/Api.hpp"
#include "prx/libkernel/Time/include/Time.hpp"
#include "prx/libc/include/General.hpp"
#include "prx/libc/include/GuestArena.hpp"
#include <algorithm>
#include <array>
#include <atomic>
#include <cerrno>
#include <chrono>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <stdexcept>
#include <string>
#include <utility>

#include "prx/libc/include/SyncTrace.hpp"

KernelSemaPrivate::KernelSemaPrivate(std::int32_t initCount, std::int32_t maxCount, std::string name, bool isFifo)
 : name(std::move(name)), tokenCount(initCount), initCount(initCount), maxCount(maxCount), isFifo(isFifo) {
}

static bool TraceSync() {
 static const bool enabled = std::getenv("APS5_TRACE_SYNC") != nullptr && SyncTraceRingMode_nid_no_patch() == 0;
 return enabled;
}

static bool TraceRing() {
 static const unsigned mode = SyncTraceRingMode_nid_no_patch();
 return mode != 0;
}

namespace {

constexpr std::size_t kSemaChunkBits = 8;
constexpr std::size_t kSemaChunkSize = std::size_t{1} << kSemaChunkBits;
constexpr std::size_t kSemaChunkMask = kSemaChunkSize - 1;
constexpr std::size_t kSemaMaxChunks = 4096;
constexpr std::size_t kSemaMaxSlots = kSemaChunkSize * kSemaMaxChunks;
constexpr unsigned kSemaIndexBits = 20;
constexpr std::uintptr_t kSemaIndexMask = (std::uintptr_t{1} << kSemaIndexBits) - 1;
constexpr std::uint64_t kSemaMaxLiveGeneration = (std::uint64_t{1} << 44) - 3;
constexpr std::uint32_t kSemaInvalidSlot = ~std::uint32_t{0};
static_assert(kSemaMaxSlots == (std::size_t{1} << kSemaIndexBits));

struct alignas(64) SemaSlot {
 std::atomic<std::uint64_t> generation{0};
 std::uint32_t nextFree = kSemaInvalidSlot;
 KernelSemaPrivate sema;
};

std::array<std::atomic<SemaSlot*>, kSemaMaxChunks> g_semaChunks{};
std::mutex g_semaAllocMutex;
std::uint32_t g_freeSemaHead = kSemaInvalidSlot;
std::uint32_t g_nextSemaSlot = 0;

KernelSema MakeSemaHandle(std::uint32_t index, std::uint64_t generation) noexcept {
 return reinterpret_cast<KernelSema>((static_cast<std::uintptr_t>(generation) << kSemaIndexBits) | index);
}

SemaSlot* LookupSemaSlot(KernelSema handle, std::uint64_t& outGeneration) noexcept {
 const auto raw = reinterpret_cast<std::uintptr_t>(handle);
 const auto generation = static_cast<std::uint64_t>(raw >> kSemaIndexBits);
 if ((generation & 1u) == 0) return nullptr;
 const auto index = static_cast<std::size_t>(raw & kSemaIndexMask);
 if (index >= kSemaMaxSlots) return nullptr;
 auto* const chunk = g_semaChunks[index >> kSemaChunkBits].load(std::memory_order_acquire);
 if (chunk == nullptr) return nullptr;
 auto* const slot = &chunk[index & kSemaChunkMask];
 if (slot->generation.load(std::memory_order_acquire) != generation) return nullptr;
 outGeneration = generation;
 return slot;
}

bool AllocateSemaSlot(std::uint32_t& outIndex, SemaSlot*& outSlot) {
 std::lock_guard<std::mutex> lock(g_semaAllocMutex);
 if (g_freeSemaHead != kSemaInvalidSlot) {
  outIndex = g_freeSemaHead;
  auto* const chunk = g_semaChunks[outIndex >> kSemaChunkBits].load(std::memory_order_relaxed);
  outSlot = &chunk[outIndex & kSemaChunkMask];
  g_freeSemaHead = outSlot->nextFree;
  outSlot->nextFree = kSemaInvalidSlot;
  return true;
 }
 if (g_nextSemaSlot >= kSemaMaxSlots) return false;
 const auto index = g_nextSemaSlot;
 const auto chunkIndex = static_cast<std::size_t>(index >> kSemaChunkBits);
 auto* chunk = g_semaChunks[chunkIndex].load(std::memory_order_relaxed);
 if (chunk == nullptr) {
  chunk = new SemaSlot[kSemaChunkSize]();
  g_semaChunks[chunkIndex].store(chunk, std::memory_order_release);
 }
 ++g_nextSemaSlot;
 outIndex = index;
 outSlot = &chunk[index & kSemaChunkMask];
 return true;
}

void RecycleSemaSlot(std::uint32_t index, std::uint64_t retiredGeneration) noexcept {
 if (retiredGeneration >= kSemaMaxLiveGeneration) return;
 auto* const chunk = g_semaChunks[index >> kSemaChunkBits].load(std::memory_order_relaxed);
 auto* const slot = &chunk[index & kSemaChunkMask];
 std::lock_guard<std::mutex> lock(g_semaAllocMutex);
 slot->nextFree = g_freeSemaHead;
 g_freeSemaHead = index;
}

}

KernelSemaPrivate* KernelSemaObjectForTests_nid_no_patch(KernelSema handle) {
 std::uint64_t generation = 0;
 SemaSlot* const slot = LookupSemaSlot(handle, generation);
 return slot == nullptr ? nullptr : &slot->sema;
}

extern "C" {

int APS5_VABI sceKernelCreateSema(KernelSema* sem, const char* name, uint32_t attr, int init, int max, void* opt) {
 (void)opt;
 if (sem == nullptr) {
  APS5_INVALID_ARG_EX;
 }
 if ((attr & ~0x103u) != 0 || (attr & 3u) == 3u || name == nullptr || init < 0 || max <= 0 || init > max) {
  return SCE_KERNEL_ERROR_EINVAL;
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
  const bool trace = TraceSync();
  const bool traceRing = TraceRing();
  const std::string traceName = (trace || traceRing) ? nameCopy : std::string();
  std::uint32_t index = 0;
  SemaSlot* slot = nullptr;
  if (!AllocateSemaSlot(index, slot)) {
   return SCE_KERNEL_ERROR_ENOMEM;
  }
  std::uint64_t liveGeneration = 0;
  {
   std::lock_guard<std::mutex> lock(slot->sema.mutex);
   slot->sema.name = std::move(nameCopy);
   slot->sema.tokenCount = init;
   slot->sema.initCount = init;
   slot->sema.maxCount = max;
   slot->sema.isFifo = (attr & 3u) == 1u;
   slot->sema.priorityQueue = (attr & 3u) == 2u;
   slot->sema.deleted = false;
   slot->sema.waiterCount = 0;
   slot->sema.queue.clear();
   slot->sema.cancelGeneration = 0;
   liveGeneration = slot->generation.load(std::memory_order_relaxed) + 1;
   slot->generation.store(liveGeneration, std::memory_order_release);
  }
  KernelSema handle = MakeSemaHandle(index, liveGeneration);
  if (!GuestCopyOut_nid_no_patch(sem, &handle, sizeof(handle))) {
   const std::uint64_t retiredGeneration = liveGeneration + 1;
   bool ownsSlot = false;
   {
    KernelSemaPrivate* const target = &slot->sema;
    std::unique_lock<std::mutex> lock(target->mutex);
    if (slot->generation.load(std::memory_order_relaxed) == liveGeneration) {
     ownsSlot = true;
     slot->generation.store(retiredGeneration, std::memory_order_release);
     target->deleted = true;
     for (KernelSemaWaiter* waiter = target->queue.head; waiter != nullptr; waiter = waiter->next) waiter->wake.NotifyOne();
     target->condition.Wait(lock, [&] { return target->waiterCount == 0; });
     std::string().swap(target->name);
    }
   }
   if (ownsSlot) RecycleSemaSlot(index, retiredGeneration);
   return SCE_KERNEL_ERROR_EFAULT;
  }
  if (traceRing) SyncTraceRecord_nid_no_patch(SyncTraceCreate, handle, traceName.c_str(), static_cast<std::uint32_t>(init) | (static_cast<std::uint64_t>(attr) << 32), static_cast<std::uint64_t>(static_cast<std::uint32_t>(max)));
  if (trace) std::fprintf(stderr, "[sema] create %p '%s' attr=0x%x init=%d max=%d\n", static_cast<void*>(handle), traceName.c_str(), attr, init, max);
 } catch (const std::bad_alloc&) {
  return SCE_KERNEL_ERROR_ENOMEM;
 }
 return KERNEL_SEMA_OK;
}

int APS5_VABI sceKernelPollSema(KernelSema handle, int need) {
 std::uint64_t slotGeneration = 0;
 SemaSlot* const slot = LookupSemaSlot(handle, slotGeneration);
 if (slot == nullptr) {
  return SCE_KERNEL_ERROR_ESRCH;
 }

 KernelSemaPrivate* const sem = &slot->sema;
 std::lock_guard<std::mutex> lock(sem->mutex);
 if (slot->generation.load(std::memory_order_relaxed) != slotGeneration) {
  return SCE_KERNEL_ERROR_ESRCH;
 }
 if (need <= 0 || need > sem->maxCount) {
  return SCE_KERNEL_ERROR_EINVAL;
 }
 if (sem->tokenCount < need) {
  const int have = sem->tokenCount;
  if (TraceRing()) SyncTraceRecord_nid_no_patch(SyncTracePoll, handle, sem->name.c_str(), static_cast<std::uint32_t>(need) | (static_cast<std::uint64_t>(static_cast<std::uint32_t>(have)) << 32), SCE_KERNEL_ERROR_EBUSY);
  return SCE_KERNEL_ERROR_EBUSY;
 }
 const int have = sem->tokenCount;
 sem->tokenCount -= need;
 if (TraceRing()) SyncTraceRecord_nid_no_patch(SyncTracePoll, handle, sem->name.c_str(), static_cast<std::uint32_t>(need) | (static_cast<std::uint64_t>(static_cast<std::uint32_t>(have)) << 32), KERNEL_SEMA_OK);
 return KERNEL_SEMA_OK;
}

int APS5_VABI sceKernelSignalSema(KernelSema handle, int count) {
 std::uint64_t slotGeneration = 0;
 SemaSlot* const slot = LookupSemaSlot(handle, slotGeneration);
 if (slot == nullptr) {
  return SCE_KERNEL_ERROR_ESRCH;
 }
 if (count <= 0) {
  return SCE_KERNEL_ERROR_EINVAL;
 }

 KernelSemaPrivate* const sem = &slot->sema;
 std::lock_guard<std::mutex> lock(sem->mutex);
 if (slot->generation.load(std::memory_order_relaxed) != slotGeneration) {
  return SCE_KERNEL_ERROR_ESRCH;
 }
 const void* caller = __builtin_return_address(0);
 if (count > sem->maxCount - sem->tokenCount) {
  return SCE_KERNEL_ERROR_EINVAL;
 }
 const auto before = sem->tokenCount;
 sem->tokenCount += count;
 if (TraceRing()) SyncTraceRecord_nid_no_patch(SyncTraceSignal, handle, sem->name.c_str(), static_cast<std::uint32_t>(count), static_cast<std::uint32_t>(before) | (static_cast<std::uint64_t>(static_cast<std::uint32_t>(sem->tokenCount)) << 32));
 if (TraceSync()) std::fprintf(stderr, "[sema] signal %p '%s' count=%d have=%d->%d caller=%p\n", static_cast<void*>(handle), sem->name.c_str(), count, before, sem->tokenCount, caller);
 for (KernelSemaWaiter* waiter = sem->queue.head; waiter != nullptr;) {
  if (waiter->need > sem->tokenCount) break;
  KernelSemaWaiter* next = waiter->next;
  sem->tokenCount -= waiter->need;
  waiter->released = true;
  sem->queue.remove(waiter);
  waiter->wake.NotifyOne();
  waiter = next;
 }
 return KERNEL_SEMA_OK;
}

int APS5_VABI sceKernelWaitSema(KernelSema handle, int need, KernelUseconds* time) {
 std::uint64_t slotGeneration = 0;
 SemaSlot* const slot = LookupSemaSlot(handle, slotGeneration);
 if (slot == nullptr) {
  return SCE_KERNEL_ERROR_ESRCH;
 }

 KernelSemaPrivate* const sem = &slot->sema;
 std::unique_lock<std::mutex> lock(sem->mutex);
 if (slot->generation.load(std::memory_order_relaxed) != slotGeneration) {
  return SCE_KERNEL_ERROR_ESRCH;
 }
 if (need <= 0 || need > sem->maxCount) {
  return SCE_KERNEL_ERROR_EINVAL;
 }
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
 KernelUseconds requestedTime = 0;
 if (time != nullptr && !GuestCopyIn_nid_no_patch(&requestedTime, time, sizeof(requestedTime))) {
  traceSyncWaitEnd(SCE_KERNEL_ERROR_EFAULT);
  return SCE_KERNEL_ERROR_EFAULT;
 }
 if (time != nullptr && requestedTime == 0) {
  if (KernelTraceWaitEnabled()) KernelTraceWait_nid_postfix("sema", caller, 0, true);
  traceSyncWaitEnd(SCE_KERNEL_ERROR_ETIMEDOUT);
  return SCE_KERNEL_ERROR_ETIMEDOUT;
 }
 if (time != nullptr) {
  if (!GuestWritable_nid_no_patch(time, sizeof(*time))) {
   const int savedErrno = errno;
   bool writable = false;
   {
    const GuestArena::HostWrite guard(time, sizeof(*time));
    writable = guard.Open() && GuestWritable_nid_no_patch(time, sizeof(*time));
   }
   errno = savedErrno;
   if (!writable) {
    traceSyncWaitEnd(SCE_KERNEL_ERROR_EFAULT);
    return SCE_KERNEL_ERROR_EFAULT;
   }
  }
 }
 const std::uint64_t generation = sem->cancelGeneration;
 KernelSemaWaiter waiter{need};
 if (sem->priorityQueue && scePthreadGetprio(scePthreadSelf(), &waiter.priority) == 0) {
  KernelSemaWaiter* lower = nullptr;
  for (KernelSemaWaiter* queued = sem->queue.head; queued != nullptr; queued = queued->next) {
   if (queued->priority > waiter.priority) {
    lower = queued;
    break;
   }
  }
  if (lower != nullptr) {
   sem->queue.insertBefore(lower, &waiter);
  } else {
   sem->queue.pushBack(&waiter);
  }
 } else {
  sem->queue.pushBack(&waiter);
 }
 ++sem->waiterCount;
 struct WaiterGuard {
  KernelSemaPrivate* sem;
  KernelSemaWaiter* waiter;
  ~WaiterGuard() {
   --sem->waiterCount;
   if (!waiter->released) {
    sem->queue.remove(waiter);
   }
   if (sem->deleted) sem->condition.NotifyAll();
  }
 } waiterGuard{sem, &waiter};

 const bool traceWaits = KernelTraceWaitEnabled();
 const auto waitStart = traceWaits ? std::chrono::steady_clock::now() : std::chrono::steady_clock::time_point{};
 const auto traceWait = [&](bool timedOut) {
  if (traceWaits) KernelTraceWait_nid_postfix("sema", caller, static_cast<std::uint64_t>(std::chrono::duration_cast<std::chrono::nanoseconds>(std::chrono::steady_clock::now() - waitStart).count()), timedOut);
 };
 const auto released = [&] { return waiter.released || sem->deleted || sem->cancelGeneration != generation; };
 bool acquired = true;
 if (time == nullptr) {
  waiter.wake.Wait(lock, released);
 } else {
  const std::uint64_t deadline = TimedWait::DeadlineNanos(requestedTime);
  acquired = waiter.wake.WaitUntil(lock, deadline, released);
  const auto remaining = static_cast<KernelUseconds>(TimedWait::RemainingMicros(deadline));
  if (!GuestCopyOut_nid_no_patch(time, &remaining, sizeof(remaining))) {
   traceWait(!acquired);
   traceSyncWaitEnd(SCE_KERNEL_ERROR_EFAULT);
   return SCE_KERNEL_ERROR_EFAULT;
  }
 }
 traceWait(!acquired);
 if (waiter.released) {
  traceSyncWaitEnd(KERNEL_SEMA_OK);
  return KERNEL_SEMA_OK;
 }
 if (sem->deleted) {
  traceSyncWaitEnd(SCE_KERNEL_ERROR_EACCES);
  return SCE_KERNEL_ERROR_EACCES;
 }
 if (sem->cancelGeneration != generation) {
  traceSyncWaitEnd(SCE_KERNEL_ERROR_ECANCELED);
  return SCE_KERNEL_ERROR_ECANCELED;
 }
 traceSyncWaitEnd(SCE_KERNEL_ERROR_ETIMEDOUT);
 return SCE_KERNEL_ERROR_ETIMEDOUT;
}

int APS5_VABI sceKernelCancelSema(KernelSema handle, int count, int* threads) {
 std::uint64_t slotGeneration = 0;
 SemaSlot* const slot = LookupSemaSlot(handle, slotGeneration);
 if (slot == nullptr) {
  return SCE_KERNEL_ERROR_ESRCH;
 }

 KernelSemaPrivate* const sem = &slot->sema;
 std::lock_guard<std::mutex> lock(sem->mutex);
 if (slot->generation.load(std::memory_order_relaxed) != slotGeneration) {
  return SCE_KERNEL_ERROR_ESRCH;
 }
 if (count > sem->maxCount) {
  return SCE_KERNEL_ERROR_EINVAL;
 }
 if (threads != nullptr) {
  const int waiting = static_cast<int>(sem->queue.size());
  if (!GuestCopyOut_nid_no_patch(threads, &waiting, sizeof(waiting))) return SCE_KERNEL_ERROR_EFAULT;
 }
 sem->tokenCount = count < 0 ? sem->initCount : count;
 for (KernelSemaWaiter* waiter = sem->queue.head; waiter != nullptr; waiter = waiter->next) waiter->wake.NotifyOne();
 sem->queue.clear();
 ++sem->cancelGeneration;
 if (TraceRing()) SyncTraceRecord_nid_no_patch(SyncTraceCancel, handle, sem->name.c_str(), static_cast<std::uint64_t>(static_cast<std::int64_t>(count)), KERNEL_SEMA_OK);
 return KERNEL_SEMA_OK;
}

int APS5_VABI sceKernelDeleteSema(KernelSema handle) {
 std::uint64_t slotGeneration = 0;
 SemaSlot* const slot = LookupSemaSlot(handle, slotGeneration);
 if (slot == nullptr) {
  return SCE_KERNEL_ERROR_ESRCH;
 }
 const auto index = static_cast<std::uint32_t>(reinterpret_cast<std::uintptr_t>(handle) & kSemaIndexMask);
 const std::uint64_t retiredGeneration = slotGeneration + 1;
 {
  KernelSemaPrivate* const sem = &slot->sema;
  std::unique_lock<std::mutex> lock(sem->mutex);
  if (slot->generation.load(std::memory_order_relaxed) != slotGeneration) {
   return SCE_KERNEL_ERROR_ESRCH;
  }
  slot->generation.store(retiredGeneration, std::memory_order_release);
  sem->deleted = true;
  for (KernelSemaWaiter* waiter = sem->queue.head; waiter != nullptr; waiter = waiter->next) waiter->wake.NotifyOne();
  sem->condition.Wait(lock, [&] { return sem->waiterCount == 0; });
  if (TraceRing()) SyncTraceRecord_nid_no_patch(SyncTraceDelete, handle, sem->name.c_str(), 0, 0);
  std::string().swap(sem->name);
 }
 RecycleSemaSlot(index, retiredGeneration);
 return KERNEL_SEMA_OK;
}

}
