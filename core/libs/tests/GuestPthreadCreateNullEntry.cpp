#include "SceTypes.hpp"
#include "prx/libkernel/include/Api.hpp"
#include <atomic>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <type_traits>

#ifdef _WIN32
#include <windows.h>
#else
#include <csignal>
#include <ucontext.h>
#endif

#define Require(...) do { if (!(__VA_ARGS__)) { std::fprintf(stderr, "Require failed: %s at line %d\n", #__VA_ARGS__, __LINE__); std::abort(); } } while (false)

static std::atomic<int> nullCalls{0};
static std::atomic<Pthread> faultingThread{nullptr};

static void* APS5_VABI Recovered(void* arg) {
    faultingThread.store(scePthreadSelf());
    return arg;
}

#ifdef _WIN32
static LONG CALLBACK RecoverNullCall(EXCEPTION_POINTERS* info) {
    constexpr ULONG_PTR executeAccess = 8;
    const auto& record = *info->ExceptionRecord;
    if (record.ExceptionCode != EXCEPTION_ACCESS_VIOLATION || info->ContextRecord->Rip != 0) return EXCEPTION_CONTINUE_SEARCH;
    Require(record.NumberParameters >= 2 && record.ExceptionInformation[0] == executeAccess && record.ExceptionInformation[1] == 0);
    nullCalls.fetch_add(1);
    info->ContextRecord->Rip = reinterpret_cast<DWORD64>(&Recovered);
    return EXCEPTION_CONTINUE_EXECUTION;
}

static void InstallRecovery() {
    Require(AddVectoredExceptionHandler(1, RecoverNullCall) != nullptr);
}
#else
static void RecoverNullCall(int, siginfo_t* info, void* context) {
    auto& host = static_cast<ucontext_t*>(context)->uc_mcontext;
#ifdef __APPLE__
    auto& rip = host->__ss.__rip;
#else
    auto& rip = host.gregs[REG_RIP];
#endif
    Require(rip == 0 && info->si_addr == nullptr);
    nullCalls.fetch_add(1);
    rip = static_cast<std::remove_reference_t<decltype(rip)>>(reinterpret_cast<std::uintptr_t>(&Recovered));
}

static void InstallRecovery() {
    struct sigaction action{};
    action.sa_sigaction = RecoverNullCall;
    action.sa_flags = SA_SIGINFO;
    sigemptyset(&action.sa_mask);
    Require(sigaction(SIGSEGV, &action, nullptr) == 0);
}
#endif

template<typename TCreate>
static void RequireFaultOnTheNewThread(TCreate create) {
    nullCalls.store(0);
    faultingThread.store(nullptr);
    Pthread thread = nullptr;
    int marker = 0;
    Require(create(&thread, &marker) == 0);
    Require(thread != nullptr && thread != scePthreadSelf());
    void* result = nullptr;
    Require(scePthreadJoin(thread, &result) == 0);
    Require(result == &marker && nullCalls.load() == 1 && faultingThread.load() == thread);
}

int main() {
    InstallRecovery();
    RequireFaultOnTheNewThread([](Pthread* thread, void* arg) { return scePthreadCreate(thread, nullptr, nullptr, arg, "null entry"); });
    RequireFaultOnTheNewThread([](Pthread* thread, void* arg) { return pthread_create_nid_postfix(thread, nullptr, nullptr, arg); });
    RequireFaultOnTheNewThread([](Pthread* thread, void* arg) { return pthread_create_name_np_nid_postfix(thread, nullptr, nullptr, arg, "null entry"); });
    return 0;
}
