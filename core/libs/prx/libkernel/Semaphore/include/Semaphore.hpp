#ifndef CORE_LIBS_PRX_LIBKERNEL_SEMAPHORE_SEMAPHORE_HPP
#define CORE_LIBS_PRX_LIBKERNEL_SEMAPHORE_SEMAPHORE_HPP

#include <chrono>
#include <cstddef>
#include <cstdint>
#include <mutex>
#include <string>

#include "SceTypes.hpp"
#include "prx/libc/include/General.hpp"
#include "prx/libkernel/KernelErrors.hpp"
#include "prx/libkernel/Time/include/TimedWait.hpp"

constexpr int KERNEL_SEMA_OK = 0;

struct KernelSemaWaiter {
    std::int32_t need;
    bool released = false;
    int priority = 0;
    KernelSemaWaiter* prev = nullptr;
    KernelSemaWaiter* next = nullptr;
    bool queued = false;
    TimedWait::Condition wake;
};

struct KernelSemaPrivate {
    struct WaiterQueue {
        KernelSemaWaiter* head = nullptr;
        KernelSemaWaiter* tail = nullptr;
        std::size_t count = 0;

        [[nodiscard]] std::size_t size() const noexcept { return count; }

        void pushBack(KernelSemaWaiter* waiter) {
            waiter->prev = tail;
            waiter->next = nullptr;
            waiter->queued = true;
            if (tail != nullptr) {
                tail->next = waiter;
            } else {
                head = waiter;
            }
            tail = waiter;
            ++count;
        }

        void insertBefore(KernelSemaWaiter* target, KernelSemaWaiter* waiter) {
            waiter->next = target;
            waiter->prev = target->prev;
            waiter->queued = true;
            if (target->prev != nullptr) {
                target->prev->next = waiter;
            } else {
                head = waiter;
            }
            target->prev = waiter;
            ++count;
        }

        void remove(KernelSemaWaiter* waiter) {
            if (!waiter->queued) return;
            if (waiter->prev != nullptr) {
                waiter->prev->next = waiter->next;
            } else if (head == waiter) {
                head = waiter->next;
            }
            if (waiter->next != nullptr) {
                waiter->next->prev = waiter->prev;
            } else if (tail == waiter) {
                tail = waiter->prev;
            }
            waiter->prev = nullptr;
            waiter->next = nullptr;
            waiter->queued = false;
            --count;
        }

        void clear() {
            for (KernelSemaWaiter* node = head; node != nullptr;) {
                KernelSemaWaiter* next = node->next;
                node->prev = nullptr;
                node->next = nullptr;
                node->queued = false;
                node = next;
            }
            head = nullptr;
            tail = nullptr;
            count = 0;
        }
    };

    KernelSemaPrivate() = default;
    KernelSemaPrivate(std::int32_t initCount, std::int32_t maxCount, std::string name, bool isFifo);

    std::mutex mutex;
    TimedWait::Condition condition;
    std::string name;
    std::int32_t tokenCount = 0;
    std::int32_t initCount = 0;
    std::int32_t maxCount = 0;
    bool isFifo = false;
    bool priorityQueue = false;
    bool deleted = false;
    std::int32_t waiterCount = 0;
    WaiterQueue queue;
    std::uint64_t cancelGeneration = 0;
};

KernelSemaPrivate* KernelSemaObjectForTests_nid_no_patch(KernelSema handle);

extern "C" {

int APS5_VABI sceKernelCreateSema(KernelSema* sem, const char* name, uint32_t attr, int init, int max, void* opt);
int APS5_VABI sceKernelDeleteSema(KernelSema sem);
int APS5_VABI sceKernelPollSema(KernelSema sem, int need);
int APS5_VABI sceKernelSignalSema(KernelSema sem, int count);
int APS5_VABI sceKernelWaitSema(KernelSema sem, int need, KernelUseconds* time);
int APS5_VABI sceKernelCancelSema(KernelSema sem, int count, int* threads);

}

#endif
