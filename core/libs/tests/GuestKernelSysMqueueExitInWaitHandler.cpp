#include "SceTypes.hpp"
#include "prx/libkernel/Pthread/include/Pthread.hpp"
#include "prx/libkernel/Pthread/include/ThreadLifecycle.hpp"
#include "prx/libkernel/include/Api.hpp"
#include "prx/libkernel_sys/include/Api.hpp"
#include <atomic>
#include <chrono>
#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <string>
#include <string_view>
#include <thread>

extern "C" std::size_t MqueueLiveQueuesForTest_nid_no_patch();

static constexpr int SigUsr1 = 30;
static constexpr int GuestORdwr = 0x0002;
static constexpr int GuestOCreat = 0x0200;
static constexpr int MessageCapacity = 16;
static constexpr auto Limit = std::chrono::seconds(5);

static int queue = -1;
static std::atomic<bool> handlerEntered{false};
static std::atomic<bool> handlerMayExit{false};

static void Check(bool value, const char* what) {
    if (value) return;
    std::fprintf(stderr, "failed: %s\n", what);
    std::fflush(stderr);
    std::_Exit(1);
}

static void Await(const std::atomic<bool>& flag, const char* what) {
    const auto deadline = std::chrono::steady_clock::now() + Limit;
    while (!flag.load()) {
        Check(std::chrono::steady_clock::now() < deadline, what);
        std::this_thread::sleep_for(std::chrono::milliseconds(1));
    }
}

static void APS5_VABI ExitingHandler(int, void*) {
    handlerEntered.store(true);
    while (!handlerMayExit.load()) std::this_thread::yield();
    scePthreadExit(nullptr);
}

struct Receiver {
    Pthread thread = nullptr;
    std::atomic<bool> started{false};
    std::atomic<std::int64_t> received{-2};
    char data = 0;
};

static void* APS5_VABI Receive(void* opaque) {
    auto& receiver = *static_cast<Receiver*>(opaque);
    char buffer[MessageCapacity]{};
    receiver.started.store(true);
    const auto length = kmq_timedreceive_nid_postfix(queue, buffer, sizeof(buffer), nullptr, nullptr);
    receiver.data = buffer[0];
    receiver.received.store(length);
    return nullptr;
}

static void StartReceiver(Receiver& receiver) {
    Check(scePthreadCreate(&receiver.thread, nullptr, Receive, &receiver, "mqueue waiter") == 0, "create the receiver");
    Await(receiver.started, "the receiver did not start");
    const auto deadline = std::chrono::steady_clock::now() + Limit;
    while (receiver.thread->waitCount.load() == 0) {
        Check(std::chrono::steady_clock::now() < deadline, "the receiver did not enter the wait");
        std::this_thread::sleep_for(std::chrono::milliseconds(1));
    }
}

static void AwaitReceived(Receiver& receiver, const char* what) {
    const auto deadline = std::chrono::steady_clock::now() + Limit;
    while (receiver.received.load() == -2) {
        Check(std::chrono::steady_clock::now() < deadline, what);
        std::this_thread::sleep_for(std::chrono::milliseconds(1));
    }
}

static void EnterHandler(Receiver& receiver) {
    handlerEntered.store(false);
    handlerMayExit.store(false);
    Check(sceKernelRaiseException(receiver.thread, SigUsr1) == 0, "raise");
    Await(handlerEntered, "the handler did not run in the wait");
    Check(receiver.received.load() == -2, "the wait ended before the handler ran");
}

static void ExitFromHandler(Receiver& receiver) {
    handlerMayExit.store(true);
    const auto deadline = std::chrono::steady_clock::now() + Limit;
    while (!receiver.thread->_finished.load()) {
        Check(std::chrono::steady_clock::now() < deadline, "the thread did not exit from the handler");
        std::this_thread::sleep_for(std::chrono::milliseconds(1));
    }
}

static void Join(Receiver& receiver) {
    Check(scePthreadJoin(receiver.thread, nullptr) == 0, "join");
}

static void Queued() {
    Receiver exiting;
    Receiver waiting;
    StartReceiver(exiting);
    StartReceiver(waiting);
    EnterHandler(exiting);
    ExitFromHandler(exiting);
    Check(kmq_timedsend_nid_postfix(queue, "Q", 1, 0, nullptr) == 0, "send");
    AwaitReceived(waiting, "the next waiter did not get the message");
    Check(waiting.received.load() == 1 && waiting.data == 'Q', "the next waiter did not get the message");
    Join(waiting);
    Join(exiting);
}

static void Signaled() {
    Receiver exiting;
    Receiver waiting;
    StartReceiver(exiting);
    StartReceiver(waiting);
    EnterHandler(exiting);
    Check(kmq_timedsend_nid_postfix(queue, "S", 1, 0, nullptr) == 0, "send");
    Check(exiting.received.load() == -2, "the exiting waiter returned from the wait before exit");
    ExitFromHandler(exiting);
    AwaitReceived(waiting, "a message taken by an exiting waiter was lost");
    Check(waiting.received.load() == 1 && waiting.data == 'S', "a message taken by an exiting waiter was lost");
    Join(waiting);
    Join(exiting);
}

int main(int argc, char** argv) {
    Check(argc == 2, "one case name");
    Check(sceKernelInstallExceptionHandler(SigUsr1, reinterpret_cast<void*>(&ExitingHandler)) == 0, "install the handler");
    const auto name = "/anyps5-mq-exit-" + std::to_string(std::chrono::steady_clock::now().time_since_epoch().count());
    const GuestMqAttr attributes{0, 1, MessageCapacity, 0, {}};
    queue = kmq_open_nid_postfix(name.c_str(), GuestORdwr | GuestOCreat, 0600, &attributes);
    Check(queue >= 0, "open the queue");
    const std::string_view test = argv[1];
    if (test == "queued") Queued();
    else if (test == "signaled") Signaled();
    else Check(false, "a known case name");
    Check(close_nid_postfix(queue) == 0, "close the queue");
    Check(kmq_unlink_nid_postfix(name.c_str()) == 0, "unlink the queue");
    Check(MqueueLiveQueuesForTest_nid_no_patch() == 0, "the abandoned waiter kept its queue alive");
    return 0;
}
