#include "SceTypes.hpp"
#include "prx/libkernel/Apr/include/AprCommandBuffer.hpp"
#include "prx/libkernel/Pthread/include/Pthread.hpp"
#include "prx/libkernel/Pthread/include/ThreadLifecycle.hpp"
#include "prx/libkernel/include/Api.hpp"
#include <atomic>
#include <chrono>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <thread>

static constexpr int SigUsr1 = 30;
static constexpr int Raises = 3;
static constexpr auto Limit = std::chrono::seconds(5);
static constexpr auto Settle = std::chrono::milliseconds(100);
static constexpr std::uint8_t CompareEqual = 0;
static constexpr std::uint64_t Written = 7;

static std::uint64_t label = 0;
static std::uint32_t submission = 0;
static std::atomic<int> deliveries{0};
static std::atomic<bool> started{false};
static std::atomic<bool> returned{false};

static void Check(bool value, const char* what) {
    if (value) return;
    std::fprintf(stderr, "failed: %s\n", what);
    std::fflush(stderr);
    std::_Exit(1);
}

template <class TPredicate>
static void Await(TPredicate predicate, const char* what) {
    const auto deadline = std::chrono::steady_clock::now() + Limit;
    while (!predicate()) {
        Check(std::chrono::steady_clock::now() < deadline, what);
        std::this_thread::sleep_for(std::chrono::milliseconds(1));
    }
}

static void APS5_VABI Handler(int, void*) { deliveries.fetch_add(1); }

static void* APS5_VABI Waiter(void*) {
    started.store(true);
    Check(sceKernelAprWaitCommandBuffer(submission) == 0, "wait for the command buffer");
    returned.store(true);
    return nullptr;
}

int main() {
    Check(sceKernelInstallExceptionHandler(SigUsr1, reinterpret_cast<void*>(&Handler)) == 0, "install the handler");
    Apr::WaitCommand command{};
    command.header = {Apr::Opcode::WaitOnAddress, sizeof(command)};
    command.address = reinterpret_cast<std::uint64_t>(&label);
    command.reference = Written;
    command.mask = ~std::uint64_t{0};
    command.compare = CompareEqual;
    alignas(std::uint64_t) std::uint8_t memory[sizeof(command)]{};
    std::memcpy(memory, &command, sizeof(command));
    const Apr::CommandBufferObject buffer{Apr::BufferType::Apr, Apr::HostEncoded, sizeof(command), 1, sizeof(command), memory};
    Check(sceKernelAprSubmitCommandBufferAndGetId(&buffer, 0, &submission) == 0, "submit the command buffer");
    Pthread thread = nullptr;
    Check(scePthreadCreate(&thread, nullptr, Waiter, nullptr, "waiter") == 0, "create");
    Await([] { return started.load(); }, "the waiter did not start");
    std::this_thread::sleep_for(Settle);
    for (int raise = 1; raise <= Raises; ++raise) {
        Check(sceKernelRaiseException(thread, SigUsr1) == 0, "raise");
        Await([&] { return deliveries.load() == raise; }, "the handler did not run while the thread waited for a command buffer");
        Check(!returned.load(), "the wait ended before the command buffer had finished");
    }
    std::atomic_ref<std::uint64_t>(label).store(Written);
    Await([] { return returned.load(); }, "the wait did not end after the command buffer had finished");
    Check(scePthreadJoin(thread, nullptr) == 0, "join");
    return 0;
}
