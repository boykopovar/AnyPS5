#include "prx/libkernel/include/Api.hpp"
#include "prx/libkernel/Pthread/include/Mutex.hpp"
#include "prx/libkernel/Pthread/include/Cond.hpp"
#include "prx/libc/include/Api.hpp"
#include "prx/libc/include/General.hpp"
#include "prx/libc/include/general/VabiMacros.hpp"
#include "prx/libc/include/GuestArena.hpp"
#include "prx/libc/include/SonyCrt.hpp"
#include <algorithm>
#include <array>
#include <atomic>
#include <barrier>
#include <cerrno>
#include <chrono>
#include <csignal>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <iterator>
#include <limits>
#include <string>
#include <string_view>
#include <stdexcept>
#include <thread>
#ifdef _WIN32
#include <process.h>
#include <windows.h>
#else
#include <sys/mman.h>
#include <sys/wait.h>
#include <unistd.h>
#endif


static void Require(bool value) { if (!value) std::abort(); }

template<typename TException, typename TCall>
static void RequireThrows(TCall call) {
    try {
        call();
    } catch (const TException&) {
        return;
    }
    std::abort();
}

constexpr int success = 0;
constexpr int timedout = 2;
constexpr int busy = 3;
constexpr int plain = 0x01;
constexpr int tryable = 0x02;
constexpr int timed = 0x04;
constexpr int recursive = 0x100;

static void* CreateMutex(int type) {
    void* mutex = reinterpret_cast<void*>(std::uintptr_t{1});
    Require(_Mtx_init_nid_postfix(&mutex, type) == success && mutex != nullptr);
    return mutex;
}

static Xtime RelativeTime(int milliseconds) {
    const auto point = std::chrono::system_clock::now() + std::chrono::milliseconds(milliseconds);
    const auto since = point.time_since_epoch();
    const auto seconds = std::chrono::duration_cast<std::chrono::seconds>(since);
    const auto nanos = std::chrono::duration_cast<std::chrono::nanoseconds>(since - seconds);
    return {seconds.count(), nanos.count()};
}

static void MutexBasics() {
    void* mutex = CreateMutex(tryable);
    Require(_Mtx_lock_nid_postfix(&mutex) == success);
    Require(_Mtx_lock_nid_postfix(&mutex) == busy);
    void* const locked = mutex;
    _Mtx_destroy_nid_postfix(&mutex);
    Require(mutex == locked && _Mtx_lock_nid_postfix(&mutex) == busy);
    std::thread([&] { Require(_Mtx_unlock_nid_postfix(&mutex) == success); }).join();
    Require(_Mtx_unlock_nid_postfix(&mutex) == success);
    Require(_Mtx_unlock_nid_postfix(&mutex) == success);
    void* zeroedMutex = nullptr;
    Require(_Mtx_lock_nid_postfix(&zeroedMutex) == success && zeroedMutex != nullptr);
    Require(_Mtx_lock_nid_postfix(&zeroedMutex) == busy);
    Require(_Mtx_unlock_nid_postfix(&zeroedMutex) == success);
    _Mtx_destroy_nid_postfix(&zeroedMutex);
    void* foreignCondition = nullptr;
    Require(_Cnd_init_nid_postfix(&foreignCondition) == success && foreignCondition != nullptr);
    void* foreignMutex = foreignCondition;
    RequireThrows<std::invalid_argument>([&] { _Mtx_lock_nid_postfix(&foreignMutex); });
    _Cnd_destroy_nid_postfix(&foreignCondition);
    _Mtx_destroy_nid_postfix(&mutex);

    Require(_Mtx_trylock_nid_postfix(&mutex) == 4);
    Require(_Mtx_lock_nid_postfix(&mutex) == 4);
    Require(_Mtx_unlock_nid_postfix(&mutex) == success);
    void* emptyMutex = nullptr;
    _Mtx_destroy_nid_postfix(&emptyMutex);

    RequireThrows<std::runtime_error>([] { _Mtx_destroy_nid_postfix(nullptr); });

    void* plainMutex = CreateMutex(plain);
    Require(_Mtx_lock_nid_postfix(&plainMutex) == success && _Mtx_lock_nid_postfix(&plainMutex) == busy);
    Require(_Mtx_unlock_nid_postfix(&plainMutex) == success);
    _Mtx_destroy_nid_postfix(&plainMutex);

    void* timedMutex = CreateMutex(timed | tryable);
    Require(_Mtx_lock_nid_postfix(&timedMutex) == success && _Mtx_lock_nid_postfix(&timedMutex) == busy);
    Require(_Mtx_unlock_nid_postfix(&timedMutex) == success);
    _Mtx_destroy_nid_postfix(&timedMutex);

    void* defaultMutex = nullptr;
    Require(_Mtx_init_nid_postfix(&defaultMutex, 0) == success && defaultMutex != nullptr);
    Require(_Mtx_lock_nid_postfix(&defaultMutex) == success && _Mtx_lock_nid_postfix(&defaultMutex) == busy);
    Require(_Mtx_unlock_nid_postfix(&defaultMutex) == success);
    _Mtx_destroy_nid_postfix(&defaultMutex);

    void* unknownBitsMutex = nullptr;
    Require(_Mtx_init_nid_postfix(&unknownBitsMutex, tryable | 0x8) == success && unknownBitsMutex != nullptr);
    Require(_Mtx_lock_nid_postfix(&unknownBitsMutex) == success && _Mtx_lock_nid_postfix(&unknownBitsMutex) == busy);
    Require(_Mtx_unlock_nid_postfix(&unknownBitsMutex) == success);
    _Mtx_destroy_nid_postfix(&unknownBitsMutex);

    RequireThrows<GuestFaultError>([] { _Mtx_init_nid_postfix(nullptr, tryable); });
    RequireThrows<std::invalid_argument>([] { _Mtx_lock_nid_postfix(nullptr); });
    RequireThrows<std::invalid_argument>([] { _Mtx_unlock_nid_postfix(nullptr); });
}

static void DefaultNameOverrideMutex() {
    void* mutex = nullptr;
    Require(_Mtx_init_with_default_name_override_nid_postfix(&mutex, tryable, "guest mutex") == success && mutex != nullptr);
    Require(_Mtx_lock_nid_postfix(&mutex) == success && _Mtx_lock_nid_postfix(&mutex) == busy);
    Require(_Mtx_unlock_nid_postfix(&mutex) == success);
    _Mtx_destroy_nid_postfix(&mutex);
    Require(_Mtx_trylock_nid_postfix(&mutex) == 4);

    void* unnamedMutex = nullptr;
    Require(_Mtx_init_with_default_name_override_nid_postfix(&unnamedMutex, 0, nullptr) == success && unnamedMutex != nullptr);
    Require(_Mtx_lock_nid_postfix(&unnamedMutex) == success);
    Require(_Mtx_unlock_nid_postfix(&unnamedMutex) == success);
    _Mtx_destroy_nid_postfix(&unnamedMutex);

    void* recursiveMutex = nullptr;
    Require(_Mtx_init_with_default_name_override_nid_postfix(&recursiveMutex, recursive, "recursive") == success && recursiveMutex != nullptr);
    Require(_Mtx_lock_nid_postfix(&recursiveMutex) == success && _Mtx_lock_nid_postfix(&recursiveMutex) == success);
    Require(_Mtx_unlock_nid_postfix(&recursiveMutex) == success && _Mtx_unlock_nid_postfix(&recursiveMutex) == success);
    _Mtx_destroy_nid_postfix(&recursiveMutex);

    RequireThrows<GuestFaultError>([] { _Mtx_init_with_default_name_override_nid_postfix(nullptr, tryable, "null"); });
}

static void RecursiveMutex() {
    void* mutex = CreateMutex(tryable | recursive);
    for (int i = 0; i < 3; ++i) Require(_Mtx_lock_nid_postfix(&mutex) == success);
    std::atomic<bool> acquired{false};
    std::thread other([&] {
        Require(_Mtx_lock_nid_postfix(&mutex) == success);
        acquired = true;
        Require(_Mtx_unlock_nid_postfix(&mutex) == success);
    });
    for (int i = 0; i < 2; ++i) Require(_Mtx_unlock_nid_postfix(&mutex) == success);
    std::this_thread::sleep_for(std::chrono::milliseconds(20));
    Require(!acquired);
    Require(_Mtx_unlock_nid_postfix(&mutex) == success);
    other.join();
    Require(acquired);
    _Mtx_destroy_nid_postfix(&mutex);

}

static void TimedMutex() {
    void* mutex = CreateMutex(tryable);
    Xtime future = RelativeTime(60000);
    Require(_Mtx_timedlock_nid_postfix(&mutex, &future) == success);
    const auto start = std::chrono::steady_clock::now();
    Xtime shortDeadline = RelativeTime(100);
    Require(_Mtx_timedlock_nid_postfix(&mutex, &shortDeadline) == timedout);
    Require(std::chrono::steady_clock::now() - start >= std::chrono::milliseconds(90));
    void* plainOwned = CreateMutex(plain);
    Require(_Mtx_lock_nid_postfix(&plainOwned) == success);
    const auto plainStart = std::chrono::steady_clock::now();
    Xtime plainDeadline = RelativeTime(100);
    Require(_Mtx_timedlock_nid_postfix(&plainOwned, &plainDeadline) == timedout);
    Require(std::chrono::steady_clock::now() - plainStart >= std::chrono::milliseconds(90));
    const auto shortStart = std::chrono::steady_clock::now();
    auto fastestPair = std::chrono::steady_clock::duration::max();
    for (int round = 0; round < 10 || (round < 200 && fastestPair >= std::chrono::milliseconds(12)); ++round) {
        const auto pairStart = std::chrono::steady_clock::now();
        for (int wait = 0; wait < 2; ++wait) {
            Xtime brief = RelativeTime(2);
            Require(_Mtx_timedlock_nid_postfix(&plainOwned, &brief) == timedout);
        }
        fastestPair = std::min(fastestPair, std::chrono::steady_clock::now() - pairStart);
    }
    Require(std::chrono::steady_clock::now() - shortStart >= std::chrono::milliseconds(38));
    Require(fastestPair < std::chrono::milliseconds(12));
    Require(_Mtx_unlock_nid_postfix(&plainOwned) == success);
    _Mtx_destroy_nid_postfix(&plainOwned);
    Require(_Mtx_unlock_nid_postfix(&mutex) == success);

    Require(_Mtx_lock_nid_postfix(&mutex) == success);
    int result = -1;
    std::thread worker([&] {
        Xtime deadline = RelativeTime(30);
        result = _Mtx_timedlock_nid_postfix(&mutex, &deadline);
    });
    worker.join();
    Require(result == timedout);
    Require(_Mtx_unlock_nid_postfix(&mutex) == success);

    void* empty = nullptr;
    Require(_Mtx_timedlock_nid_postfix(&empty, &future) == success && empty != nullptr);
    Require(_Mtx_unlock_nid_postfix(&empty) == success);
    _Mtx_destroy_nid_postfix(&empty);
    RequireThrows<std::runtime_error>([&] { _Mtx_timedlock_nid_postfix(nullptr, &future); });
    RequireThrows<std::runtime_error>([&] { _Mtx_timedlock_nid_postfix(&mutex, nullptr); });
    _Mtx_destroy_nid_postfix(&mutex);

    void* recursiveMutex = CreateMutex(recursive);
    Require(_Mtx_timedlock_nid_postfix(&recursiveMutex, &future) == success);
    Require(_Mtx_timedlock_nid_postfix(&recursiveMutex, &future) == success);
    Require(_Mtx_unlock_nid_postfix(&recursiveMutex) == success);
    Require(_Mtx_unlock_nid_postfix(&recursiveMutex) == success);
    _Mtx_destroy_nid_postfix(&recursiveMutex);
}

static void MutualExclusion() {
    void* mutex = CreateMutex(tryable);
    long counter = 0;
    std::array<std::thread, 4> workers;
    for (auto& worker : workers) worker = std::thread([&] {
        for (int i = 0; i < 20000; ++i) {
            Require(_Mtx_lock_nid_postfix(&mutex) == success);
            ++counter;
            Require(_Mtx_unlock_nid_postfix(&mutex) == success);
        }
    });
    for (auto& worker : workers) worker.join();
    Require(counter == 80000);
    _Mtx_destroy_nid_postfix(&mutex);

}

static void ConditionBroadcast() {
    void* condition = reinterpret_cast<void*>(std::uintptr_t{1});
    Require(_Cnd_init_nid_postfix(&condition) == success && condition != nullptr);
    void* mutex = CreateMutex(tryable);
    bool ready = false;
    int waiting = 0, woken = 0;
    std::array<std::thread, 2> waiters;
    for (auto& waiter : waiters) waiter = std::thread([&] {
        Require(_Mtx_lock_nid_postfix(&mutex) == success);
        ++waiting;
        while (!ready) Require(_Cnd_wait_nid_postfix(&condition, &mutex) == success);
        ++woken;
        Require(_Mtx_lock_nid_postfix(&mutex) == busy);
        Require(_Mtx_unlock_nid_postfix(&mutex) == success);
    });
    for (;;) {
        Require(_Mtx_lock_nid_postfix(&mutex) == success);
        const bool all = waiting == 2;
        Require(_Mtx_unlock_nid_postfix(&mutex) == success);
        if (all) break;
        std::this_thread::yield();
    }
    Require(_Mtx_lock_nid_postfix(&mutex) == success);
    ready = true;
    Require(_Cnd_broadcast_nid_postfix(&condition) == success);
    Require(_Mtx_unlock_nid_postfix(&mutex) == success);
    for (auto& waiter : waiters) waiter.join();
    Require(woken == 2);
    Require(_Cnd_broadcast_nid_postfix(&condition) == success);

    Require(_Cnd_wait_nid_postfix(&condition, &mutex) == success);
    void* recursiveMutex = CreateMutex(tryable | recursive);
    Require(_Mtx_lock_nid_postfix(&recursiveMutex) == success && _Mtx_lock_nid_postfix(&recursiveMutex) == success);
    Require(_Cnd_wait_nid_postfix(&condition, &recursiveMutex) == success);
    Require(_Mtx_unlock_nid_postfix(&recursiveMutex) == success && _Mtx_unlock_nid_postfix(&recursiveMutex) == success);
    _Mtx_destroy_nid_postfix(&recursiveMutex);

    RequireThrows<std::invalid_argument>([&] { _Cnd_wait_nid_postfix(&mutex, &mutex); });
    void* unset = nullptr;
    Require(_Cnd_broadcast_nid_postfix(&unset) == success);
    _Cnd_destroy_nid_postfix(&unset);
    unset = nullptr;
    Require(_Cnd_signal_nid_postfix(&unset) == success);
    _Cnd_destroy_nid_postfix(&unset);
    RequireThrows<std::invalid_argument>([] { _Cnd_broadcast_nid_postfix(nullptr); });
    RequireThrows<GuestFaultError>([] { _Cnd_init_nid_postfix(nullptr); });
    _Cnd_destroy_nid_postfix(&condition);

    Require(condition == reinterpret_cast<void*>(std::uintptr_t{1}));
    Require(_Cnd_broadcast_nid_postfix(&condition) == success);
    Require(_Cnd_signal_nid_postfix(&condition) == success);
    Require(_Cnd_wait_nid_postfix(&condition, &mutex) == success);
    const Xtime passed{0, 0};
    Require(_Cnd_timedwait_nid_postfix(&condition, &mutex, &passed) == 4);
    _Cnd_destroy_nid_postfix(&condition);
    Require(condition == reinterpret_cast<void*>(std::uintptr_t{1}));
    Require(_Cnd_init_nid_postfix(&condition) == success && _Cnd_signal_nid_postfix(&condition) == success);
    _Cnd_destroy_nid_postfix(&condition);
    void* emptyCondition = nullptr;
    _Cnd_destroy_nid_postfix(&emptyCondition);

    RequireThrows<GuestFaultError>([] { _Cnd_destroy_nid_postfix(nullptr); });
    _Mtx_destroy_nid_postfix(&mutex);

}

static void ConditionSignal() {
    void* condition = nullptr;
    Require(_Cnd_init_nid_postfix(&condition) == success);
    Require(_Cnd_signal_nid_postfix(&condition) == success);
    _Cnd_destroy_nid_postfix(&condition);

}

static void ConditionInitWithName() {
    constexpr std::array<std::size_t, 3> acceptedLengths{0, 1, 31};
    for (const std::size_t length : acceptedLengths) {
        const std::string name(length, 'c');
        void* condition = nullptr;
        Require(_Cnd_init_with_name_nid_postfix(&condition, name.c_str()) == success && condition != nullptr);
        Require(_Cnd_signal_nid_postfix(&condition) == success);
        _Cnd_destroy_nid_postfix(&condition);
        Require(condition == reinterpret_cast<void*>(std::uintptr_t{1}));
    }
    void* unnamed = nullptr;
    Require(_Cnd_init_with_name_nid_postfix(&unnamed, nullptr) == success && unnamed != nullptr);
    Require(_Cnd_signal_nid_postfix(&unnamed) == success);
    _Cnd_destroy_nid_postfix(&unnamed);
    Require(unnamed == reinterpret_cast<void*>(std::uintptr_t{1}));

    constexpr std::array<std::size_t, 6> rejectedLengths{32, 33, 47, 48, 63, 64};
    for (const std::size_t length : rejectedLengths) {
        const std::string name(length, 'c');
        void* sentinel = reinterpret_cast<void*>(std::uintptr_t{0x5a5a});
        errno = 0;
        Require(_Cnd_init_with_name_nid_postfix(&sentinel, name.c_str()) == 4);
        Require(errno == 63);
        Require(sentinel == reinterpret_cast<void*>(std::uintptr_t{0x5a5a}));
    }
}

struct TestPad {
    unsigned (APS5_VABI* const* vtable)(GuestPad*);
    void* condition;
    void* mutex;
    bool started;
    std::atomic<bool> ran{false};
};

struct HostPadThread {
    std::thread worker;
    void* result = nullptr;
};

static const void* lastCreateAttrSlot = nullptr;

static int APS5_VABI HostPthreadCreate(void** thread, const void* attrSlot, void* (APS5_VABI* entry)(void*), void* arg, const char*) {
    lastCreateAttrSlot = attrSlot;
    auto* handle = new HostPadThread{};
    handle->worker = std::thread([handle, entry, arg] { handle->result = entry(arg); });
    *thread = handle;
    return 0;
}

static int APS5_VABI HostPthreadJoin(void* thread, void** value) {
    if (!thread) return 22;
    auto* handle = static_cast<HostPadThread*>(thread);
    handle->worker.join();
    if (value) *value = handle->result;
    delete handle;
    return 0;
}

static int APS5_VABI HostPthreadDetach(void* thread) {
    if (!thread) return 22;
    static_cast<HostPadThread*>(thread)->worker.detach();
    return 0;
}

static unsigned APS5_VABI TestPadGo(GuestPad* base) {
    auto* pad = reinterpret_cast<TestPad*>(base);
    pad->ran.store(true);
    _ZNSt4_Pad8_ReleaseEv_nid_postfix(base);

    return 42;
}

static void RequireExit(bool value, const char* message) {
    if (!value) {
        std::fprintf(stderr, "CRT exit lifecycle: %s\n", message);
        std::abort();
    }
}

struct CrtExitState {
    int code = 0;
    int key = -1;
    std::barrier<>* ready = nullptr;
    void* parent = nullptr;
    void* self = nullptr;
    std::atomic<unsigned> destructors{0};
    std::atomic<bool> returned{false};
};

static void APS5_VABI CrtExitDestructor(void* value) {
    auto& state = *static_cast<CrtExitState*>(value);
    RequireExit(_Thrd_current_nid_postfix() == state.self, "identity during destructor");
    RequireExit(_Tss_get_nid_postfix(state.key) == nullptr, "value cleared before destructor");
    if (state.destructors.fetch_add(1) == 0)
        RequireExit(_Tss_set_nid_postfix(state.key, &state) == 0, "reinstall value for another cleanup pass");
}

static auto volatile crtExit = &_Thrd_exit_nid_postfix;

static void* APS5_VABI CrtExitEntry(void* value) {
    auto& state = *static_cast<CrtExitState*>(value);
    state.self = _Thrd_current_nid_postfix();
    RequireExit(state.self && _Thrd_equal_nid_postfix(state.self, state.self) == 1, "current identity");
    RequireExit(_Thrd_equal_nid_postfix(state.self, state.parent) == 0, "different parent identity");
    RequireExit(_Tss_get_nid_postfix(state.key) == nullptr, "child starts with empty value");
    RequireExit(_Tss_set_nid_postfix(state.key, &state) == 0, "set child value");
    state.ready->arrive_and_wait();
    RequireExit(_Tss_get_nid_postfix(state.key) == &state, "child value isolation");
    crtExit(state.code);
    state.returned = true;
    return nullptr;
}

static void ThreadExitLifecycle() {
    constexpr std::array<int, 5> codes{0, 42, -1, std::numeric_limits<int>::min(), std::numeric_limits<int>::max()};
    constexpr std::array<std::uintptr_t, 5> expected{0, 42, 0xffffffffu, 0x80000000u, 0x7fffffffu};
    std::barrier ready(6);
    std::array<CrtExitState, 5> states;
    std::array<Pthread, 5> threads{};
    int key = -1, parentValue = 31;
    void* parent = _Thrd_current_nid_postfix();
    RequireExit(_Tss_create_nid_postfix(&key, CrtExitDestructor) == 0, "create destructor key");
    RequireExit(_Tss_set_nid_postfix(key, &parentValue) == 0, "set parent value");
    for (unsigned i = 0; i < states.size(); ++i) {
        states[i].code = codes[i];
        states[i].key = key;
        states[i].ready = &ready;
        states[i].parent = parent;
        RequireExit(scePthreadCreate(&threads[i], nullptr, CrtExitEntry, &states[i], "CRT exit audit") == 0, "create child");
    }
    RequireExit(_Tss_get_nid_postfix(key) == &parentValue, "parent isolated before release");
    ready.arrive_and_wait();
    for (unsigned i = 0; i < states.size(); ++i) {
        void* result = nullptr;
        RequireExit(scePthreadJoin(threads[i], &result) == 0, "join exiting child");
        RequireExit(reinterpret_cast<std::uintptr_t>(result) == expected[i], "full zero-extended exit result");
        RequireExit(!states[i].returned, "exit must not return");
        RequireExit(states[i].destructors == 2, "reinstalled destructor runs twice before join returns");
        RequireExit(states[i].self == threads[i], "created and current identity match");
    }
    RequireExit(_Tss_get_nid_postfix(key) == &parentValue, "parent isolated after children exit");
    RequireExit(_Tss_delete_nid_postfix(key) == 0, "delete key");
    RequireExit(_Tss_get_nid_postfix(key) == nullptr, "deleted key value unavailable");
    std::puts("PASS CRT lifecycle: five concurrent exit codes, full return width, identity, parent/child isolation, two destructor passes, key deletion");
}

static void PadLaunchAndJoin() {
    unsigned (APS5_VABI* vtable[1])(GuestPad*) = {TestPadGo};
    TestPad unregPad{};
    unregPad.vtable = vtable;
    _ZNSt4_PadC2Ev_nid_postfix(reinterpret_cast<GuestPad*>(&unregPad));

    RegisterPthreadCreate_nid_no_patch(nullptr);
    RegisterPthreadJoin_nid_no_patch(nullptr);
    void* unregThread = nullptr;
    RequireThrows<std::runtime_error>([&] {
        _ZNSt4_Pad7_LaunchEPP7pthread_nid_postfix(reinterpret_cast<GuestPad*>(&unregPad), &unregThread);

    });
    RequireThrows<std::runtime_error>([&] {
        int code = 0;
        _Thrd_join_nid_postfix(&unregPad, &code);

    });
    _ZNSt4_PadD2Ev_nid_postfix(reinterpret_cast<GuestPad*>(&unregPad));

    RegisterPthreadCreate_nid_no_patch(HostPthreadCreate);
    RegisterPthreadJoin_nid_no_patch(HostPthreadJoin);

    TestPad pad{};
    pad.vtable = vtable;
    _ZNSt4_PadC2Ev_nid_postfix(reinterpret_cast<GuestPad*>(&pad));

    void* thread = nullptr;
    _ZNSt4_Pad7_LaunchEPP7pthread_nid_postfix(reinterpret_cast<GuestPad*>(&pad), &thread);

    Require(thread != nullptr && pad.started && pad.ran.load());
    Require(lastCreateAttrSlot == nullptr);
    _ZNSt4_PadD2Ev_nid_postfix(reinterpret_cast<GuestPad*>(&pad));

    int code = 0;
    Require(_Thrd_join_nid_postfix(thread, &code) == success && code == 42);
    Require(_Thrd_join_nid_postfix(nullptr, &code) == 4);

    RegisterPthreadCreate_nid_no_patch(nullptr);
    RegisterPthreadJoin_nid_no_patch(nullptr);
}

static void PadLaunchWithAttributes() {
    unsigned (APS5_VABI* vtable[1])(GuestPad*) = {TestPadGo};
    RegisterPthreadCreate_nid_no_patch(HostPthreadCreate);
    RegisterPthreadJoin_nid_no_patch(HostPthreadJoin);

    TestPad pad{};
    pad.vtable = vtable;
    _ZNSt4_PadC2Ev_nid_postfix(reinterpret_cast<GuestPad*>(&pad));

    int attribute = 0;
    void* attrSlot = &attribute;
    void* thread = nullptr;
    lastCreateAttrSlot = nullptr;
    _ZNSt4_Pad7_LaunchEPP12pthread_attrPP7pthread_nid_postfix(reinterpret_cast<GuestPad*>(&pad), &attrSlot, &thread);
    Require(thread != nullptr && pad.started && pad.ran.load());
    Require(attrSlot == &attribute);
    Require(lastCreateAttrSlot == &attrSlot);

    _ZNSt4_PadD2Ev_nid_postfix(reinterpret_cast<GuestPad*>(&pad));
    int code = 0;
    Require(_Thrd_join_nid_postfix(thread, &code) == success && code == 42);

    RegisterPthreadCreate_nid_no_patch(nullptr);
    RegisterPthreadJoin_nid_no_patch(nullptr);
}

static void PadDetach() {
    unsigned (APS5_VABI* vtable[1])(GuestPad*) = {TestPadGo};
    RegisterPthreadDetach_nid_no_patch(nullptr);
    RequireThrows<std::runtime_error>([] { _Thrd_detach_nid_postfix(nullptr); });

    RegisterPthreadCreate_nid_no_patch(HostPthreadCreate);
    RegisterPthreadDetach_nid_no_patch(HostPthreadDetach);

    TestPad pad{};
    pad.vtable = vtable;
    _ZNSt4_PadC2Ev_nid_postfix(reinterpret_cast<GuestPad*>(&pad));

    void* thread = nullptr;
    _ZNSt4_Pad7_LaunchEPP7pthread_nid_postfix(reinterpret_cast<GuestPad*>(&pad), &thread);

    Require(thread != nullptr && pad.ran.load());
    _ZNSt4_PadD2Ev_nid_postfix(reinterpret_cast<GuestPad*>(&pad));

    Require(_Thrd_detach_nid_postfix(thread) == success);
    Require(_Thrd_detach_nid_postfix(nullptr) == 4);

    RegisterPthreadCreate_nid_no_patch(nullptr);
    RegisterPthreadDetach_nid_no_patch(nullptr);
}

static void KernelKeys() {
    Require(_Thrd_current_nid_postfix() == scePthreadSelf());
    Require(_Thrd_id_nid_postfix() == scePthreadSelf());
    int key = -1;
    Require(_Tss_create_nid_postfix(&key, nullptr) == success && key >= 0);
    int value = 0;
    Require(_Tss_get_nid_postfix(key) == nullptr);
    Require(_Tss_set_nid_postfix(key, &value) == success && _Tss_get_nid_postfix(key) == &value);
    Require(_Tss_delete_nid_postfix(key) == success);
}

struct ForwardLog {
    std::int32_t* flag;
    void (APS5_VABI* function)(void);
    int key;
    void* value;
    void* first;
    void* second;
};
static ForwardLog forwardLog;

static int APS5_VABI FakeOnce(std::int32_t* flag, void (APS5_VABI* function)(void)) {
    forwardLog.flag = flag;
    forwardLog.function = function;
    return 7;
}
static int APS5_VABI FakeKeyCreate(int* key, void (APS5_VABI*)(void*)) { *key = 41; return 0x80020016; }
static int APS5_VABI FakeKeyDelete(int key) { forwardLog.key = key; return 0x80020002; }
static void* APS5_VABI FakeGetSpecific(int key) { forwardLog.key = key; return &forwardLog; }
static int APS5_VABI FakeSetSpecific(int key, void* value) { forwardLog.key = key; forwardLog.value = value; return 0; }
static int APS5_VABI FakeEqual(void* first, void* second) { forwardLog.first = first; forwardLog.second = second; return 1; }
static void* APS5_VABI FakeSelf() { return &forwardLog.key; }
static void APS5_VABI FakeExit(void*) { std::abort(); }
static void APS5_VABI OnceTarget() {}

static void ForwardedCalls() {
    static const ThreadForwards_nid_no_patch fakes{FakeOnce, FakeKeyCreate, FakeKeyDelete, FakeGetSpecific, FakeSetSpecific, FakeEqual, FakeSelf, FakeExit};
    RegisterThreadForwards_nid_no_patch(&fakes);
    std::int32_t flag = 0;
    _Call_once_nid_postfix(&flag, OnceTarget);

    Require(forwardLog.flag == &flag && forwardLog.function == OnceTarget);
    int key = 0;
    Require(_Tss_create_nid_postfix(&key, nullptr) == static_cast<int>(0x80020016) && key == 41);
    Require(_Tss_delete_nid_postfix(5) == static_cast<int>(0x80020002) && forwardLog.key == 5);
    Require(_Tss_get_nid_postfix(6) == &forwardLog && forwardLog.key == 6);
    Require(_Tss_set_nid_postfix(8, &flag) == success && forwardLog.key == 8 && forwardLog.value == &flag);
    Require(_Thrd_equal_nid_postfix(&flag, &key) == 1 && forwardLog.first == &flag && forwardLog.second == &key);
    Require(_Thrd_lt_nid_postfix(&flag, &flag) == 0);
    Require(_Thrd_lt_nid_postfix(&flag, &key) != _Thrd_lt_nid_postfix(&key, &flag));
    Require(_Thrd_current_nid_postfix() == &forwardLog.key);
    Require(_Thrd_id_nid_postfix() == &forwardLog.key);
    Require(_Mtx_current_owns_nid_postfix(nullptr) == 1);

    RegisterThreadForwards_nid_no_patch(nullptr);
    RequireThrows<std::runtime_error>([] { _Thrd_current_nid_postfix(); });
    RequireThrows<std::runtime_error>([] { _Thrd_id_nid_postfix(); });
    RequireThrows<std::runtime_error>([] { _Tss_get_nid_postfix(0); });
}

struct VersionedShared {
    PthreadMutex mutex = nullptr;
    PthreadCond condition = nullptr;
    std::atomic<int> stage{0};
    int tryResult = -1;
};

static void* APS5_VABI VersionedWorker(void* argument) {
    auto* shared = static_cast<VersionedShared*>(argument);
    shared->tryResult = _ZNSt8__sce_v212_Mtx_trylockEPP13pthread_mutex_nid_postfix(reinterpret_cast<void**>(&shared->mutex));
    shared->stage = 1;
    Require(_ZNSt8__sce_v29_Mtx_lockEPP13pthread_mutex_nid_postfix(reinterpret_cast<void**>(&shared->mutex)) == success);
    shared->stage = 2;
    Require(_ZNSt8__sce_v211_Cnd_signalEPP12pthread_cond_nid_postfix(reinterpret_cast<void**>(&shared->condition)) == success);
    Require(_ZNSt8__sce_v211_Mtx_unlockEPP13pthread_mutex_nid_postfix(reinterpret_cast<void**>(&shared->mutex)) == success);
    return reinterpret_cast<void*>(std::intptr_t{42});
}

static void* APS5_VABI DetachedWorker(void*) { return nullptr; }

static void VersionedSync() {
    PthreadMutex recursiveMutex = reinterpret_cast<PthreadMutex>(std::uintptr_t{1});
    Require(_ZNSt8__sce_v29_Mtx_initEPP13pthread_mutexi_nid_postfix(reinterpret_cast<void**>(&recursiveMutex), plain | recursive) == success && recursiveMutex != nullptr);
    Require(_ZNSt8__sce_v29_Mtx_lockEPP13pthread_mutex_nid_postfix(reinterpret_cast<void**>(&recursiveMutex)) == success);
    Require(_ZNSt8__sce_v29_Mtx_lockEPP13pthread_mutex_nid_postfix(reinterpret_cast<void**>(&recursiveMutex)) == success);
    Require(_ZNSt8__sce_v212_Mtx_trylockEPP13pthread_mutex_nid_postfix(reinterpret_cast<void**>(&recursiveMutex)) == success);
    for (int unlock = 0; unlock < 3; ++unlock) Require(_ZNSt8__sce_v211_Mtx_unlockEPP13pthread_mutex_nid_postfix(reinterpret_cast<void**>(&recursiveMutex)) == success);
    Require(_ZNSt8__sce_v212_Mtx_destroyEPP13pthread_mutex_nid_postfix(reinterpret_cast<void**>(&recursiveMutex)) == success);

    PthreadMutex plainMutex = nullptr;
    Require(_ZNSt8__sce_v219_Mtx_init_with_nameEPP13pthread_mutexiPKc_nid_postfix(reinterpret_cast<void**>(&plainMutex), plain, "") == success);
    Require(_ZNSt8__sce_v29_Mtx_lockEPP13pthread_mutex_nid_postfix(reinterpret_cast<void**>(&plainMutex)) == success);
    Require(_ZNSt8__sce_v29_Mtx_lockEPP13pthread_mutex_nid_postfix(reinterpret_cast<void**>(&plainMutex)) == busy);
    Require(_ZNSt8__sce_v211_Mtx_unlockEPP13pthread_mutex_nid_postfix(reinterpret_cast<void**>(&plainMutex)) == success);
    PthreadCond unownedCondition = nullptr;
    Require(_ZNSt8__sce_v29_Cnd_initEPP12pthread_cond_nid_postfix(reinterpret_cast<void**>(&unownedCondition)) == success);
    Require(scePthreadMutexUnlock(&plainMutex) != 0);
    Require(scePthreadCondWait(&unownedCondition, &plainMutex) != 0);
    Require(_ZNSt8__sce_v211_Mtx_unlockEPP13pthread_mutex_nid_postfix(reinterpret_cast<void**>(&plainMutex)) == success);
    Require(_ZNSt8__sce_v29_Cnd_waitEPP12pthread_condPP13pthread_mutex_nid_postfix(reinterpret_cast<void**>(&unownedCondition), reinterpret_cast<void**>(&plainMutex)) == success);
    Require(_ZNSt8__sce_v212_Cnd_destroyEPP12pthread_cond_nid_postfix(reinterpret_cast<void**>(&unownedCondition)) == success);
    Require(_ZNSt8__sce_v212_Mtx_destroyEPP13pthread_mutex_nid_postfix(reinterpret_cast<void**>(&plainMutex)) == success);

    VersionedShared shared;
    Require(_ZNSt8__sce_v29_Mtx_initEPP13pthread_mutexi_nid_postfix(reinterpret_cast<void**>(&shared.mutex), plain) == success);
    Require(_ZNSt8__sce_v219_Cnd_init_with_nameEPP12pthread_condPKc_nid_postfix(reinterpret_cast<void**>(&shared.condition), "versioned") == success);
    Require(_ZNSt8__sce_v29_Mtx_lockEPP13pthread_mutex_nid_postfix(reinterpret_cast<void**>(&shared.mutex)) == success);
    Pthread thread = nullptr;
    Require(scePthreadCreate(&thread, nullptr, VersionedWorker, &shared, "versioned") == 0);
    while (shared.stage.load() == 0) std::this_thread::yield();
    while (shared.stage.load() == 1) Require(_ZNSt8__sce_v29_Cnd_waitEPP12pthread_condPP13pthread_mutex_nid_postfix(reinterpret_cast<void**>(&shared.condition), reinterpret_cast<void**>(&shared.mutex)) == success);
    Require(shared.tryResult == busy);
    Require(_ZNSt8__sce_v211_Mtx_unlockEPP13pthread_mutex_nid_postfix(reinterpret_cast<void**>(&shared.mutex)) == success);
    int code = 0;
    Require(_ZNSt8__sce_v210_Thrd_joinEP7pthreadPi_nid_postfix(thread, &code) == success && code == 42);
    Require(_ZNSt8__sce_v210_Thrd_joinEP7pthreadPi_nid_postfix(thread, &code) == 4);
    Require(_ZNSt8__sce_v214_Cnd_broadcastEPP12pthread_cond_nid_postfix(reinterpret_cast<void**>(&shared.condition)) == success);
    Require(_ZNSt8__sce_v212_Cnd_destroyEPP12pthread_cond_nid_postfix(reinterpret_cast<void**>(&shared.condition)) == success);
    Require(_ZNSt8__sce_v212_Mtx_destroyEPP13pthread_mutex_nid_postfix(reinterpret_cast<void**>(&shared.mutex)) == success);

    PthreadCond condition = nullptr;
    Require(_ZNSt8__sce_v29_Cnd_initEPP12pthread_cond_nid_postfix(reinterpret_cast<void**>(&condition)) == success);
    Require(_ZNSt8__sce_v212_Cnd_destroyEPP12pthread_cond_nid_postfix(reinterpret_cast<void**>(&condition)) == success);

    Pthread detached = nullptr;
    Require(scePthreadCreate(&detached, nullptr, DetachedWorker, nullptr, "detached") == 0);
    Require(_ZNSt8__sce_v212_Thrd_detachEP7pthread_nid_postfix(detached) == success);
    Require(_ZNSt8__sce_v212_Thrd_detachEP7pthread_nid_postfix(nullptr) == 4);
    _ZNSt8__sce_v211_Thrd_yieldEv_nid_postfix();

    Require(_ZNSt8__sce_v28_Thrd_idEv_nid_postfix() != nullptr);
}

static void ThreadHelpers() {
    Require(_Thrd_yield_nid_postfix() == success);
    std::thread other([&] {
        Require(_Thrd_yield_nid_postfix() == success);
    });
    other.join();
}

static void CurrentOwnsAnswersForEverySlotState() {
    void* mutex = CreateMutex(tryable);
    Require(_Mtx_current_owns_nid_postfix(&mutex) == 1);
    Require(_Mtx_lock_nid_postfix(&mutex) == success);
    Require(_Mtx_current_owns_nid_postfix(&mutex) == 1);
    Require(_Mtx_unlock_nid_postfix(&mutex) == success);
    Require(_Mtx_current_owns_nid_postfix(&mutex) == 1);
    Require(_Mtx_lock_nid_postfix(&mutex) == success);
    std::thread([&] { Require(_Mtx_current_owns_nid_postfix(&mutex) == 1); }).join();
    Require(_Mtx_unlock_nid_postfix(&mutex) == success);
    void* unused = nullptr;
    Require(_Mtx_current_owns_nid_postfix(&unused) == 1);
    _Mtx_destroy_nid_postfix(&mutex);
    Require(_Mtx_current_owns_nid_postfix(&mutex) == 1);
}

static void** ReadOnlyHandleSlot(void* value) {
#ifdef _WIN32
    auto* page = static_cast<void**>(VirtualAlloc(nullptr, 4096, MEM_RESERVE | MEM_COMMIT, PAGE_READWRITE));
    Require(page != nullptr);
    *page = value;
    DWORD previous = 0;
    Require(VirtualProtect(page, 4096, PAGE_READONLY, &previous) != 0);
#else
    const auto size = static_cast<std::size_t>(sysconf(_SC_PAGESIZE));
    void* mapping = mmap(nullptr, size, PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANONYMOUS, -1, 0);
    Require(mapping != MAP_FAILED);
    auto* page = static_cast<void**>(mapping);
    *page = value;
    Require(mprotect(page, size, PROT_READ) == 0);
#endif
    return page;
}

static void UnusableHandlePointers() {
    auto** const unmapped = reinterpret_cast<void**>(std::uintptr_t{0x10});
    auto** const readOnlyNull = ReadOnlyHandleSlot(nullptr);
    RequireThrows<GuestFaultError>([&] { _Mtx_init_nid_postfix(unmapped, plain); });
    RequireThrows<GuestFaultError>([&] { _Mtx_init_nid_postfix(readOnlyNull, plain); });
    RequireThrows<GuestFaultError>([&] { _Mtx_init_with_name_nid_postfix(unmapped, plain, "unmapped"); });
    RequireThrows<GuestFaultError>([&] { _Cnd_init_nid_postfix(unmapped); });
    RequireThrows<GuestFaultError>([&] { _Cnd_init_nid_postfix(readOnlyNull); });
    RequireThrows<GuestFaultError>([&] { _Cnd_init_with_default_name_override_nid_postfix(readOnlyNull, "read-only"); });
    RequireThrows<GuestFaultError>([&] { _Cnd_destroy_nid_postfix(unmapped); });
    RequireThrows<std::invalid_argument>([&] { _ZNSt8__sce_v219_Mtx_init_with_nameEPP13pthread_mutexiPKc_nid_postfix(unmapped, plain, "unmapped"); });
    RequireThrows<std::invalid_argument>([&] { _ZNSt8__sce_v29_Mtx_initEPP13pthread_mutexi_nid_postfix(readOnlyNull, plain); });
    RequireThrows<std::invalid_argument>([&] { _Mtx_trylock_nid_postfix(readOnlyNull); });
    Require(*static_cast<void* volatile*>(readOnlyNull) == nullptr);
    _Cnd_destroy_nid_postfix(readOnlyNull);

    void* condition = nullptr;
    Require(_Cnd_init_nid_postfix(&condition) == success && condition != nullptr);
    auto** const readOnlyCondition = ReadOnlyHandleSlot(condition);
    RequireThrows<std::invalid_argument>([&] { _Cnd_destroy_nid_postfix(readOnlyCondition); });
    Require(*static_cast<void* volatile*>(readOnlyCondition) == condition);
    Require(_Cnd_signal_nid_postfix(&condition) == success);
    _Cnd_destroy_nid_postfix(&condition);
    Require(condition == reinterpret_cast<void*>(std::uintptr_t{1}));
}

#ifdef _WIN32
static void WriteWatchedNullHandle() {
    if (!GuestArena::GuestArenaAvailable_nid_postfix() || !GuestArena::GuestArenaWriteWatched_nid_postfix()) return;
    constexpr std::size_t bytes = 0x10000;
    auto* const watched = static_cast<unsigned char*>(GuestArena::GuestArenaAllocate_nid_postfix(bytes, bytes));
    Require(watched != nullptr);
    const HANDLE section = CreateFileMappingW(INVALID_HANDLE_VALUE, nullptr, PAGE_EXECUTE_READWRITE, 0, bytes, nullptr);
    Require(section != nullptr);
    GuestArena::GuestArenaMap_nid_postfix(watched, bytes, section, 0, PAGE_READWRITE);
    CloseHandle(section);
    auto** const slot = reinterpret_cast<void**>(watched);
    *slot = nullptr;
    std::array<void*, 16> pages{};
    std::size_t count = pages.size();
    Require(GuestArena::GuestArenaCollectWrites_nid_postfix(reinterpret_cast<std::uintptr_t>(watched), bytes, pages.data(), &count, true));
    count = pages.size();
    Require(GuestArena::GuestArenaCollectWrites_nid_postfix(reinterpret_cast<std::uintptr_t>(watched), bytes, pages.data(), &count, true));
    Require(count == 0);
    MEMORY_BASIC_INFORMATION memory{};
    Require(VirtualQuery(slot, &memory, sizeof(memory)) == sizeof(memory) && memory.Protect == PAGE_READONLY);
    Require(_Mtx_trylock_nid_postfix(slot) == success);
    Require(*slot != nullptr);
    Require(_Mtx_unlock_nid_postfix(slot) == success);
    _Mtx_destroy_nid_postfix(slot);
}
#endif

static void RunThrdAbortChild(const char* probeDirectory, const char* variant) {
    AddPathAlias_nid_no_patch("/guest-thrd-abort", probeDirectory);
    if (freopen_nid_postfix("/guest-thrd-abort/probe.txt", "w", __stderrp_nid_postfix) != __stderrp_nid_postfix) std::exit(2);
    _Thrd_abort_nid_postfix(std::string_view(variant) == "null" ? nullptr : "message");
}

static int SpawnSelf(const char* executable, const char* mode, const char* probe, const char* variant) {
#ifdef _WIN32
    std::string program = "\"" + std::string(executable) + "\"";
    std::string flag = "\"" + std::string(mode) + "\"";
    std::string path = "\"" + std::string(probe) + "\"";
    std::string selection = "\"" + std::string(variant) + "\"";
#else
    std::string program(executable), flag(mode), path(probe), selection(variant);
#endif
    char* arguments[] = {program.data(), flag.data(), path.data(), selection.data(), nullptr};
#ifdef _WIN32
    return static_cast<int>(_spawnv(_P_WAIT, executable, arguments));
#else
    const pid_t child = ::fork();
    Require(child >= 0);
    if (child == 0) {
        ::execv(executable, arguments);
        ::_exit(127);
    }
    int status = 0;
    Require(::waitpid(child, &status, 0) == child);
    return status;
#endif
}

static bool Aborted(int status) {
#ifdef _WIN32
    return static_cast<unsigned int>(status) == 0xC0000409u;
#else
    return WIFSIGNALED(status) && WTERMSIG(status) == SIGABRT;
#endif
}

static void CheckThrdAbort(const char* executable) {
    const auto stamp = std::chrono::steady_clock::now().time_since_epoch().count();
    const std::filesystem::path probeDirectory = std::filesystem::temp_directory_path() /
        ("anyps5-thrd-abort-" + std::to_string(stamp));
    Require(std::filesystem::create_directory(probeDirectory));
    const std::filesystem::path probe = probeDirectory / "probe.txt";
    const std::string path = probeDirectory.string();
    auto content = [&probe] {
        std::ifstream stream(probe, std::ios::binary);
        std::string text{std::istreambuf_iterator<char>(stream), std::istreambuf_iterator<char>()};
        text.erase(std::remove(text.begin(), text.end(), '\r'), text.end());
        return text;
    };
    Require(Aborted(SpawnSelf(executable, "--thrd-abort-child", path.c_str(), "message")));
    Require(content().starts_with("message\n"));
    Require(Aborted(SpawnSelf(executable, "--thrd-abort-child", path.c_str(), "null")));
    Require(content().starts_with("\n"));
    Require(std::filesystem::remove_all(probeDirectory));
}

static void CheckZeroedMutexAndCondition() {
    void* unowned = nullptr;
    Require(_Mtx_unlock_nid_postfix(&unowned) == success);
    _Mtx_destroy_nid_postfix(&unowned);
    void* condition = nullptr;
    void* destroyedCondition = nullptr;
    Require(_Cnd_init_nid_postfix(&condition) == success && _Cnd_init_nid_postfix(&destroyedCondition) == success);
    _Cnd_destroy_nid_postfix(&destroyedCondition);
    const Xtime past{};
    RequireThrows<std::invalid_argument>([&] { _Cnd_wait_nid_postfix(nullptr, &unowned); });
    RequireThrows<std::invalid_argument>([&] { _Cnd_wait_nid_postfix(&destroyedCondition, nullptr); });
    RequireThrows<std::invalid_argument>([&] { _Cnd_timedwait_nid_postfix(&destroyedCondition, nullptr, &past); });
    RequireThrows<std::invalid_argument>([&] { _Cnd_timedwait_nid_postfix(&destroyedCondition, &unowned, nullptr); });
    RequireThrows<std::invalid_argument>([&] { _Cnd_timedwait_nid_postfix(&destroyedCondition, &condition, &past); });
    Require(_Cnd_wait_nid_postfix(&destroyedCondition, &unowned) == success);
    _Cnd_destroy_nid_postfix(&condition);
    for (int round = 0; round < 50; ++round) {
        void* mutex = nullptr;
        void* condition = nullptr;
        int total = 0;
        bool woken = false;
        std::barrier start(3);
        const auto add = [&] {
            start.arrive_and_wait();
            for (int count = 0; count < 200; ++count) {
                Require(_Mtx_lock_nid_postfix(&mutex) == success);
                ++total;
                Require(_Mtx_unlock_nid_postfix(&mutex) == success);
            }
        };
        std::thread first(add);
        std::thread second(add);
        std::thread waiter([&] {
            start.arrive_and_wait();
            Require(_Mtx_lock_nid_postfix(&mutex) == success);
            while (!woken) Require(_Cnd_wait_nid_postfix(&condition, &mutex) == success);
            Require(_Mtx_unlock_nid_postfix(&mutex) == success);
        });
        first.join();
        second.join();
        Require(_Mtx_lock_nid_postfix(&mutex) == success);
        Require(total == 400);
        woken = true;
        Require(_Mtx_unlock_nid_postfix(&mutex) == success);
        Require(_Cnd_signal_nid_postfix(&condition) == success);
        waiter.join();
        _Cnd_destroy_nid_postfix(&condition);
        _Mtx_destroy_nid_postfix(&mutex);
    }
}

int main(int argc, char** argv) {
    if (argc > 1 && std::string_view(argv[1]) == "--thrd-abort-child") {
        Require(argc == 4);
        RunThrdAbortChild(argv[2], argv[3]);
    }
    CheckThrdAbort(argv[0]);
    ThreadExitLifecycle();
    KernelKeys();
    VersionedSync();
    ForwardedCalls();
    MutexBasics();
    DefaultNameOverrideMutex();
    CurrentOwnsAnswersForEverySlotState();
    RecursiveMutex();
    TimedMutex();
    MutualExclusion();
    ConditionBroadcast();
    CheckZeroedMutexAndCondition();
    ConditionSignal();
    ConditionInitWithName();
    PadLaunchAndJoin();
    PadLaunchWithAttributes();
    PadDetach();
    ThreadHelpers();
    UnusableHandlePointers();
#ifdef _WIN32
    WriteWatchedNullHandle();
#endif
}
