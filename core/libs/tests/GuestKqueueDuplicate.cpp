#include "prx/libkernel/include/Api.hpp"
#include "prx/libkernel/libkernel.hpp"
#include "prx/libkernel/Equeue/Equeue.hpp"
#include <chrono>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <thread>

#define Require(condition) RequireAt((condition), __LINE__)

static void RequireAt(bool condition, int line) {
    if (condition) return;
    std::fprintf(stderr, "failed at line %d, errno %d\n", line, *__error_nid_postfix());
    std::fflush(stderr);
    std::_Exit(1);
}

static constexpr int GuestEbadf = 9;
static constexpr int GuestEinval = 22;
static constexpr int DuplicateAtLeast = 0;
static constexpr int GetDescriptorFlags = 1;
static constexpr int SetDescriptorFlags = 2;
static constexpr std::int16_t UserFilter = -11;
static constexpr std::uint32_t Trigger = 0x01000000;

static int Change(int queue, std::uintptr_t ident, std::int16_t filter, std::uint16_t flags, std::uint32_t fflags = 0) {
    KernelEvent change{};
    change.ident = ident;
    change.filter = filter;
    change.flags = flags;
    change.fflags = fflags;
    return kevent_nid_postfix(queue, &change, 1, nullptr, 0, nullptr);
}

static int Collect(int queue, KernelEvent& event, std::int64_t milliseconds) {
    const KernelTimespec limit{milliseconds / 1000, (milliseconds % 1000) * 1000000};
    event = {};
    return kevent_nid_postfix(queue, nullptr, 0, &event, 1, &limit);
}

static void RequireClosed(int queue) {
    KernelEvent event{};
    Require(Collect(queue, event, 0) == -1 && *__error_nid_postfix() == GuestEbadf);
}

static void CheckShared(int queue, int duplicate) {
    KernelEvent event{};
    Require(duplicate >= 0 && duplicate != queue);
    Require(Change(queue, 7, UserFilter, EV_ADD | EV_CLEAR) == 0);
    Require(Change(duplicate, 7, UserFilter, 0, Trigger) == 0);
    Require(Collect(queue, event, 1000) == 1 && event.ident == 7 && event.filter == UserFilter);
    Require(Collect(duplicate, event, 0) == 0);
    Require(Change(queue, 7, UserFilter, 0, Trigger) == 0);
    Require(Collect(duplicate, event, 1000) == 1 && event.ident == 7);
    Require(Collect(queue, event, 0) == 0);
    Require(Change(queue, static_cast<std::uintptr_t>(duplicate), EVFILT_READ, EV_ADD) == -1 && *__error_nid_postfix() == GuestEinval);
    Require(Change(duplicate, static_cast<std::uintptr_t>(queue), EVFILT_READ, EV_ADD) == -1 && *__error_nid_postfix() == GuestEinval);

    Require(close_nid_postfix(queue) == 0);
    RequireClosed(queue);
    Require(Change(duplicate, 7, UserFilter, 0, Trigger) == 0);
    Require(Collect(duplicate, event, 1000) == 1 && event.ident == 7);
    std::thread late([duplicate] {
        std::this_thread::sleep_for(std::chrono::milliseconds(50));
        Require(Change(duplicate, 7, UserFilter, 0, Trigger) == 0);
    });
    Require(Collect(duplicate, event, 5000) == 1 && event.ident == 7);
    late.join();
    Require(close_nid_postfix(duplicate) == 0);
    RequireClosed(duplicate);
}

static void CheckReplacement() {
    KernelEvent event{};
    const int queue = kqueue_nid_postfix();
    const int replaced = kqueue_nid_postfix();
    Require(queue >= 0 && replaced >= 0);
    Require(Change(queue, 1, UserFilter, EV_ADD) == 0 && Change(replaced, 2, UserFilter, EV_ADD) == 0);
    Require(Change(queue, 1, UserFilter, 0, Trigger) == 0 && Change(replaced, 2, UserFilter, 0, Trigger) == 0);
    Require(dup2_nid_postfix(queue, queue) == queue);
    Require(dup2_nid_postfix(queue, replaced) == replaced);
    Require(Collect(replaced, event, 1000) == 1 && event.ident == 1);
    Require(dup2_nid_postfix(queue, replaced) == replaced);
    Require(Collect(queue, event, 1000) == 1 && event.ident == 1);
    Require(close_nid_postfix(queue) == 0);
    Require(Collect(replaced, event, 1000) == 1 && event.ident == 1);
    Require(close_nid_postfix(replaced) == 0);
}

static void CheckWatchedDuplicate() {
    KernelEvent event{};
    const int queue = kqueue_nid_postfix();
    const int duplicate = dup_nid_postfix(queue);
    const int watcher = kqueue_nid_postfix();
    Require(queue >= 0 && duplicate >= 0 && watcher >= 0);
    Require(Change(queue, 3, UserFilter, EV_ADD) == 0);
    Require(Change(watcher, static_cast<std::uintptr_t>(duplicate), EVFILT_READ, EV_ADD) == 0);
    Require(Collect(watcher, event, 20) == 0);
    Require(Change(queue, 3, UserFilter, 0, Trigger) == 0);
    Require(Collect(watcher, event, 1000) == 1 && event.ident == static_cast<std::uintptr_t>(duplicate) && event.data == 1);
    Require(close_nid_postfix(duplicate) == 0);
    Require(Collect(watcher, event, 20) == 0);
    Require(Collect(queue, event, 0) == 1);
    Require(close_nid_postfix(queue) == 0 && close_nid_postfix(watcher) == 0);
}

static void CheckEventQueue() {
    KernelEqueue queue{};
    Require(sceKernelCreateEqueue(&queue, "duplicated") == 0);
    Require(sceKernelAddUserEvent(queue, 5) == 0);
    const int descriptor = static_cast<int>(static_cast<std::uint32_t>(queue));
    const int duplicate = dup_nid_postfix(descriptor);
    Require(duplicate >= 0);
    Require(sceKernelTriggerUserEvent(queue, 5, nullptr) == 0);
    KernelEvent event{};
    Require(Collect(duplicate, event, 1000) == 1 && event.ident == 5);
    Require(sceKernelDeleteEqueue(queue) == 0);
    RequireClosed(descriptor);
    Require(Collect(duplicate, event, 0) >= 0);
    Require(close_nid_postfix(duplicate) == 0);
}

int main() {
    int queue = kqueue_nid_postfix();
    Require(queue >= 0);
    CheckShared(queue, dup_nid_postfix(queue));
    queue = kqueue_nid_postfix();
    Require(queue >= 0 && fcntl_nid_postfix(queue, SetDescriptorFlags, 1) == 0);
    const int duplicate = fcntl_nid_postfix(queue, DuplicateAtLeast, queue + 5);
    Require(duplicate >= queue + 5 && fcntl_nid_postfix(duplicate, GetDescriptorFlags, 0) == 0);
    CheckShared(queue, duplicate);
    CheckReplacement();
    CheckWatchedDuplicate();
    CheckEventQueue();
    return 0;
}
