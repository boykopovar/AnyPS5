#include "prx/libkernel/include/Api.hpp"
#include "prx/libkernel_sys/include/Api.hpp"
#include "prx/libc/include/GuestArena.hpp"
#include "SceTypes.hpp"
#include <array>
#include <atomic>
#include <chrono>
#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <thread>
#include <windows.h>

static constexpr int SigUsr1 = 30;
static constexpr int Rounds = 5;
static constexpr int MapFixed = 0x10;
static constexpr int ReadWriteExecute = 7;
static constexpr std::size_t MapBytes = 0x4000;
static constexpr std::uintptr_t BeyondArena = 0x200000000000;
static constexpr auto Limit = std::chrono::seconds(10);
static constexpr auto Window = std::chrono::milliseconds(50);
static constexpr std::size_t FaultingLoad = 46;
static constexpr std::size_t AfterLoad = 48;
static constexpr std::array<unsigned char, 64> Code{
    0x53,
    0x6a, 0x00, 0x6a, 0x00, 0x6a, 0x00, 0x6a, 0x00,
    0x48, 0x89, 0xfb,
    0xf0, 0x48, 0xff, 0x43, 0x28,
    0x48, 0x8b, 0x43, 0x10,
    0x48, 0x85, 0xc0,
    0x74, 0x0b,
    0x48, 0x8b, 0x4b, 0x18,
    0xba, 0xff, 0xff, 0xff, 0xff,
    0xff, 0xd0,
    0x48, 0x8b, 0x43, 0x20,
    0x48, 0x85, 0xc0,
    0x74, 0x02,
    0x8b, 0x00,
    0xf0, 0x48, 0xff, 0x03,
    0x80, 0x7b, 0x08, 0x00,
    0x74, 0xf6,
    0x48, 0x83, 0xc4, 0x20,
    0x5b,
    0xc3};

static constexpr std::size_t FaultHandlerOffset = 0x80;
static constexpr std::size_t FaultCountOffset = 0xc0;
static constexpr std::size_t HostBytes = 0x1000;
static constexpr std::array<unsigned char, 55> FaultHandler{
    0x48, 0x8b, 0x01,
    0x81, 0x38, 0x05, 0x00, 0x00, 0xc0,
    0x75, 0x29,
    0x48, 0x8b, 0x51, 0x08,
    0x48, 0x8d, 0x05, 0x98, 0xff, 0xff, 0xff,
    0x48, 0x39, 0x82, 0xf8, 0x00, 0x00, 0x00,
    0x75, 0x15,
    0xf0, 0xff, 0x05, 0x1a, 0x00, 0x00, 0x00,
    0x48, 0x83, 0x82, 0xf8, 0x00, 0x00, 0x00, 0x02,
    0xb8, 0xff, 0xff, 0xff, 0xff,
    0xc3,
    0x31, 0xc0,
    0xc3};
static_assert(offsetof(EXCEPTION_POINTERS, ExceptionRecord) == 0 && offsetof(EXCEPTION_POINTERS, ContextRecord) == 8 && offsetof(EXCEPTION_RECORD, ExceptionCode) == 0 && offsetof(CONTEXT, Rip) == 0xf8);
static_assert(EXCEPTION_ACCESS_VIOLATION == 0xc0000005 && EXCEPTION_CONTINUE_EXECUTION == -1 && EXCEPTION_CONTINUE_SEARCH == 0);
static_assert(FaultingLoad == 0x2e && AfterLoad - FaultingLoad == 2 && Code.size() <= FaultHandlerOffset && FaultHandlerOffset + FaultHandler.size() <= FaultCountOffset);

struct Call {
    std::atomic<std::uint64_t> spins{0};
    std::atomic<bool> leave{false};
    decltype(&WaitForSingleObject) wait = nullptr;
    HANDLE event = nullptr;
    const void* closed = nullptr;
    std::atomic<std::uint64_t> entered{0};
    const void* stub = nullptr;
    std::uint64_t returned = 0;
};
static_assert(offsetof(Call, leave) == 0x08 && offsetof(Call, wait) == 0x10 && offsetof(Call, event) == 0x18 && offsetof(Call, closed) == 0x20 && offsetof(Call, entered) == 0x28 && offsetof(Call, stub) == 0x30 && offsetof(Call, returned) == 0x38);

using Entry = void(APS5_VABI*)(Call*);

struct Worker {
    Entry entry = nullptr;
    Call first;
    Call second;
};

static std::atomic<int> deliveries{0};
static std::atomic<std::uint64_t> deliveredAt{0};
static constexpr std::size_t ContextRip = 0xe0;
static constexpr std::array<unsigned char, 16> Caller{
    0x53,
    0x48, 0x89, 0xfb,
    0xff, 0x53, 0x30,
    0x48, 0xff, 0x43, 0x38,
    0x5b,
    0xc3};
static constexpr std::size_t CallerReturn = 7;

static void Require(bool value, const char* reason) {
    if (value) return;
    std::fprintf(stderr, "%s\n", reason);
    std::abort();
}

static void APS5_VABI Handler(int, void* context) {
    std::uint64_t rip = 0;
    std::memcpy(&rip, static_cast<const unsigned char*>(context) + ContextRip, sizeof(rip));
    deliveredAt.store(rip);
    deliveries.fetch_add(1);
}

static void* APS5_VABI Run(void* opaque) {
    auto& worker = *static_cast<Worker*>(opaque);
    const Entry entry = worker.entry;
    entry(&worker.first);
    entry(&worker.second);
    return nullptr;
}

template <typename Condition>
static void WaitUntil(Condition condition, const char* reason) {
    const auto deadline = std::chrono::steady_clock::now() + Limit;
    while (!condition()) {
        Require(std::chrono::steady_clock::now() < deadline, reason);
        std::this_thread::yield();
    }
}

template <typename Function, std::size_t Size>
static Function Place(void* code, const std::array<unsigned char, Size>& bytes) {
    std::memcpy(code, bytes.data(), bytes.size());
    Require(FlushInstructionCache(GetCurrentProcess(), code, bytes.size()) != 0, "FlushInstructionCache failed");
    Function function = nullptr;
    std::memcpy(&function, &code, sizeof(code));
    return function;
}

static std::int32_t Faults(Entry stub) {
    return std::atomic_ref<std::int32_t>(*reinterpret_cast<std::int32_t*>(reinterpret_cast<std::uintptr_t>(stub) + FaultCountOffset)).load();
}

static void KeepsHandlerOutOfHostStub(Entry stub, bool waits, const void* closed) {
    Worker worker;
    worker.entry = stub;
    worker.first.closed = closed;
    if (waits) {
        worker.first.wait = &WaitForSingleObject;
        worker.first.event = CreateEventW(nullptr, FALSE, FALSE, nullptr);
        Require(worker.first.event != nullptr, "CreateEventW failed");
    }
    const int before = deliveries.load();
    const std::int32_t faultsBefore = Faults(stub);
    Pthread thread = nullptr;
    Require(scePthreadCreate(&thread, nullptr, Run, &worker, "in a host stub") == 0, "scePthreadCreate failed");
    WaitUntil([&] { return worker.first.entered.load() != 0; }, "the thread never entered the host stub");
    std::this_thread::sleep_for(Window);
    Require(sceKernelRaiseException(thread, SigUsr1) == 0, "sceKernelRaiseException failed");
    std::this_thread::sleep_for(Window);
    if (waits) {
        Require(SetEvent(worker.first.event) != 0, "SetEvent failed");
        WaitUntil([&] { return worker.first.spins.load() != 0; }, "the thread never returned to the host stub");
        std::this_thread::sleep_for(Window);
    }
    Require(Faults(stub) == faultsBefore + (closed != nullptr ? 1 : 0), "the load in the host stub did not fault once");
    Require(deliveries.load() == before, "the handler ran while its thread was in host code outside any image");
    worker.first.leave.store(true);
    WaitUntil([&] { return worker.second.spins.load() != 0; }, "the thread never entered the second host stub");
    if (!waits) Require(deliveries.load() == before + 1, "the handler did not run when the host stub returned to guest code");
    worker.second.leave.store(true);
    Require(scePthreadJoin(thread, nullptr) == 0, "scePthreadJoin failed");
    WaitUntil([&] { return deliveries.load() == before + 1; }, "the handler never ran after the host stub");
    if (waits) CloseHandle(worker.first.event);
}

static void DeliversAtReturnToMappedGuestCode(const void* stub, void* wanted, int flags) {
    void* code = wanted;
    Require(sceKernelMapNamedFlexibleMemory(&code, MapBytes, ReadWriteExecute, flags, "guest caller") == 0, "sceKernelMapNamedFlexibleMemory failed");
    std::memcpy(code, Caller.data(), Caller.size());
    Require(FlushInstructionCache(GetCurrentProcess(), code, Caller.size()) != 0, "FlushInstructionCache failed");
    Worker worker;
    std::memcpy(&worker.entry, &code, sizeof(code));
    worker.first.stub = stub;
    worker.second.stub = stub;
    worker.second.leave.store(true);
    const int before = deliveries.load();
    Pthread thread = nullptr;
    Require(scePthreadCreate(&thread, nullptr, Run, &worker, "mapped code in a host stub") == 0, "scePthreadCreate failed");
    WaitUntil([&] { return worker.first.spins.load() != 0; }, "the thread never entered the host stub from mapped guest code");
    Require(sceKernelRaiseException(thread, SigUsr1) == 0, "sceKernelRaiseException failed");
    std::this_thread::sleep_for(Window);
    Require(deliveries.load() == before, "the handler ran while its thread was in host code called from mapped guest code");
    worker.first.leave.store(true);
    Require(scePthreadJoin(thread, nullptr) == 0, "scePthreadJoin failed");
    WaitUntil([&] { return deliveries.load() == before + 1; }, "the handler never ran after the host stub returned to mapped guest code");
    Require(deliveredAt.load() == reinterpret_cast<std::uintptr_t>(code) + CallerReturn, "the handler did not run at the return from the host stub into mapped guest code");
    Require(sceKernelMunmap(reinterpret_cast<std::uint64_t>(code), MapBytes) == 0, "sceKernelMunmap failed");
}

static void DeliversInMappedGuestCode(void* wanted, int flags, bool inArena) {
    void* code = wanted;
    Require(sceKernelMapNamedFlexibleMemory(&code, MapBytes, ReadWriteExecute, flags, "guest code") == 0, "sceKernelMapNamedFlexibleMemory failed");
    Require(GuestArena::GuestArenaContains_nid_postfix(code, MapBytes) == inArena, "the guest code was mapped on the wrong side of the arena's end");
    Worker worker;
    worker.entry = Place<Entry>(code, Code);
    worker.second.leave.store(true);
    const int before = deliveries.load();
    Pthread thread = nullptr;
    Require(scePthreadCreate(&thread, nullptr, Run, &worker, "in mapped guest code") == 0, "scePthreadCreate failed");
    WaitUntil([&] { return worker.first.spins.load() != 0; }, "the thread never entered the mapped guest code");
    Require(sceKernelRaiseException(thread, SigUsr1) == 0, "sceKernelRaiseException failed");
    WaitUntil([&] { return deliveries.load() == before + 1; }, "the handler did not run in code the guest mapped");
    std::atomic<bool> suspended{false};
    std::thread suspender([&] {
        Require(pthread_suspend_np_nid_postfix(thread) == 0, "pthread_suspend_np failed");
        suspended.store(true);
    });
    WaitUntil([&] { return suspended.load(); }, "pthread_suspend_np did not stop a thread in code the guest mapped");
    suspender.join();
    Require(pthread_resume_np_nid_postfix(thread) == 0, "pthread_resume_np failed");
    worker.first.leave.store(true);
    Require(scePthreadJoin(thread, nullptr) == 0, "scePthreadJoin failed");
    Require(deliveries.load() == before + 1, "the handler ran more than once");
    Require(sceKernelMunmap(reinterpret_cast<std::uint64_t>(code), MapBytes) == 0, "sceKernelMunmap failed");
}

int main() {
    void* const code = VirtualAlloc(nullptr, HostBytes, MEM_RESERVE | MEM_COMMIT, PAGE_EXECUTE_READWRITE);
    void* const closed = VirtualAlloc(nullptr, MapBytes, MEM_RESERVE, PAGE_NOACCESS);
    Require(code != nullptr && closed != nullptr, "VirtualAlloc failed");
    Require(!GuestArena::GuestArenaContains_nid_postfix(code, HostBytes), "the host stub was placed in the guest arena");
    const auto stub = Place<Entry>(code, Code);
    void* const vectored = AddVectoredExceptionHandler(1, Place<PVECTORED_EXCEPTION_HANDLER>(static_cast<unsigned char*>(code) + FaultHandlerOffset, FaultHandler));
    Require(vectored != nullptr, "AddVectoredExceptionHandler failed");
    Require(sceKernelInstallExceptionHandler(SigUsr1, reinterpret_cast<void*>(&Handler)) == 0, "sceKernelInstallExceptionHandler failed");
    for (int round = 0; round < Rounds; ++round) {
        KeepsHandlerOutOfHostStub(stub, false, nullptr);
        KeepsHandlerOutOfHostStub(stub, true, nullptr);
        KeepsHandlerOutOfHostStub(stub, true, closed);
        DeliversAtReturnToMappedGuestCode(code, nullptr, 0);
        DeliversAtReturnToMappedGuestCode(code, reinterpret_cast<void*>(BeyondArena), MapFixed);
        DeliversInMappedGuestCode(nullptr, 0, true);
        DeliversInMappedGuestCode(reinterpret_cast<void*>(BeyondArena), MapFixed, false);
    }
    Require(sceKernelRemoveExceptionHandler(SigUsr1) == 0, "sceKernelRemoveExceptionHandler failed");
    Require(RemoveVectoredExceptionHandler(vectored) != 0, "RemoveVectoredExceptionHandler failed");
    Require(VirtualFree(code, 0, MEM_RELEASE) != 0 && VirtualFree(closed, 0, MEM_RELEASE) != 0, "VirtualFree failed");
    std::printf("%d raises delivered outside the host stub\n", deliveries.load());
}
