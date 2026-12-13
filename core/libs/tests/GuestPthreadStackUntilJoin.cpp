#include "prx/libkernel/include/Api.hpp"
#include "prx/libkernel/Pthread/include/Pthread.hpp"
#include "prx/libkernel/Pthread/include/ThreadLifecycle.hpp"
#include "SceTypes.hpp"
#include <atomic>
#include <chrono>
#include <cstddef>
#include <cstdlib>
#include <thread>
#include <windows.h>

static constexpr int SCE_OK = 0;
static constexpr std::size_t LOCAL_BYTES = 256;
static constexpr auto GUEST_END_LIMIT = std::chrono::seconds(10);
static constexpr auto HOST_EXIT_GRACE = std::chrono::milliseconds(200);

static void Require(bool value) { if (!value) std::abort(); }

enum class Ending { Return, Exit };

struct Probe {
    Ending ending;
    std::atomic<const void*> local{nullptr};
};

static void* APS5_VABI Worker(void* arg) {
    auto* probe = static_cast<Probe*>(arg);
    volatile unsigned char local[LOCAL_BYTES];
    for (std::size_t i = 0; i < LOCAL_BYTES; ++i) local[i] = static_cast<unsigned char>(i);
    probe->local.store(const_cast<const unsigned char*>(local), std::memory_order_release);
    if (probe->ending == Ending::Exit) scePthreadExit(nullptr);
    return nullptr;
}

static void RequireCommitted(const void* address) {
    MEMORY_BASIC_INFORMATION info{};
    Require(VirtualQuery(address, &info, sizeof(info)) == sizeof(info));
    Require(info.State == MEM_COMMIT);
    Require((info.Protect & (PAGE_READWRITE | PAGE_EXECUTE_READWRITE)) != 0);
    Require((info.Protect & PAGE_GUARD) == 0);
    volatile const unsigned char byte = *static_cast<const volatile unsigned char*>(address);
    static_cast<void>(byte);
}

static const void* StartAndWaitForEnd(Pthread* thread, Probe* probe) {
    Require(scePthreadCreate(thread, nullptr, Worker, probe, nullptr) == SCE_OK);
    const auto deadline = std::chrono::steady_clock::now() + GUEST_END_LIMIT;
    while (!(*thread)->_finished.load(std::memory_order_acquire)) {
        Require(std::chrono::steady_clock::now() < deadline);
        std::this_thread::sleep_for(std::chrono::milliseconds(1));
    }
    const void* local = probe->local.load(std::memory_order_acquire);
    Require(local != nullptr);
    std::this_thread::sleep_for(HOST_EXIT_GRACE);
    return local;
}

static void CheckJoined(Ending ending) {
    Probe probe{ending};
    Pthread thread = nullptr;
    const void* local = StartAndWaitForEnd(&thread, &probe);
    RequireCommitted(local);
    Require(scePthreadJoin(thread, nullptr) == SCE_OK);
}

static void CheckDetached() {
    Probe probe{Ending::Return};
    Pthread thread = nullptr;
    const void* local = StartAndWaitForEnd(&thread, &probe);
    RequireCommitted(local);
    Require(scePthreadDetach(thread) == SCE_OK);
}

int main() {
    CheckJoined(Ending::Return);
    CheckJoined(Ending::Exit);
    CheckDetached();
}
