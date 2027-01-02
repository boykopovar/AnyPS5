#ifndef CORE_LIBS_PRX_LIBKERNEL_SEMAPHORE_SEMAPHORE_HPP
#define CORE_LIBS_PRX_LIBKERNEL_SEMAPHORE_SEMAPHORE_HPP

#include <chrono>
#include <cstdint>
#include <list>
#include <memory>
#include <mutex>
#include <string>

#include "SceTypes.hpp"
#include "prx/libc/include/General.hpp"
#include "prx/libkernel/KernelErrors.hpp"
#include "prx/libkernel/Time/include/TimedWait.hpp"

constexpr int KERNEL_SEMA_OK = 0;

struct KernelSemaWaiter {
    enum class Outcome {
        Pending,
        Acquired,
        Canceled,
        Deleted,
    };

    std::int32_t need;
    Outcome outcome = Outcome::Pending;
    int priority = 0;
    TimedWait::SingleWaiterCondition wake;
};

struct KernelSemaPrivate {
    KernelSemaPrivate(std::int32_t initCount, std::int32_t maxCount, std::string name, bool isFifo);

    std::mutex mutex;
    TimedWait::Condition condition;
    std::string name;
    std::int32_t tokenCount;
    std::int32_t initCount;
    std::int32_t maxCount;
    bool isFifo;
    bool priorityQueue = false;
    bool deleted = false;
    std::int32_t waiterCount = 0;
    std::list<KernelSemaWaiter*> queue;
    std::uint64_t cancelGeneration = 0;
};

std::shared_ptr<KernelSemaPrivate> KernelSemaObjectForTests_nid_no_patch(KernelSema handle);

extern "C" {

int APS5_VABI sceKernelCreateSema(KernelSema* sem, const char* name, uint32_t attr, int init, int max, void* opt);
int APS5_VABI sceKernelDeleteSema(KernelSema sem);
int APS5_VABI sceKernelPollSema(KernelSema sem, int need);
int APS5_VABI sceKernelSignalSema(KernelSema sem, int count);
int APS5_VABI sceKernelWaitSema(KernelSema sem, int need, KernelUseconds* time);
int APS5_VABI sceKernelCancelSema(KernelSema sem, int count, int* threads);

}

#endif
