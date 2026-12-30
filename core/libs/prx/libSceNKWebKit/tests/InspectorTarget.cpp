#include "prx/libSceNKWebKit/libSceNKWebKit.hpp"
#include "prx/libSceNKWebKit/src/InspectorTargetAbi.hpp"

#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <stdexcept>
#include <string>

static void Check(bool value, int line) {
    if (!value) {
        std::fprintf(stderr, "Inspector::InspectorTarget check failed at line %d\n", line);
        std::abort();
    }
}

#define Require(value) Check((value), __LINE__)

struct FakeWrapper {
    void* const* vtable;
};

struct FakeTarget {
    void* const* vtable;
    FakeWrapper* resumeCallback;
    std::uint8_t isPaused;
    std::uint8_t tail[7];
};

static_assert(sizeof(FakeTarget) == 24);

using NKWebKit::InspectorAbi::InspectorTarget;
using NKWebKit::WtfAbi::VoidCallableWrapper;
using NKWebKit::WtfAbi::VoidFunction;

enum Event { Called = 1, Deleted = 2, Destroyed = 3 };

static FakeTarget* g_target = nullptr;
static int g_events[8] = {};
static int g_eventCount = 0;
static int g_pausedDuringCall = -1;
static FakeWrapper* g_callbackDuringCall = nullptr;
static FakeWrapper* g_lastThis = nullptr;

static void Record(Event event, FakeWrapper* self) {
    if (g_eventCount < 8) g_events[g_eventCount] = event;
    ++g_eventCount;
    g_lastThis = self;
}

static void APS5_VABI FakeDestroy(FakeWrapper* self) {
    Record(Destroyed, self);
}

static void APS5_VABI FakeDelete(FakeWrapper* self) {
    Record(Deleted, self);
}

static void APS5_VABI FakeCall(FakeWrapper* self) {
    g_pausedDuringCall = g_target->isPaused;
    g_callbackDuringCall = g_target->resumeCallback;
    Record(Called, self);
}

static void* const g_wrapperVtable[] = {
    reinterpret_cast<void*>(&FakeDestroy),
    reinterpret_cast<void*>(&FakeDelete),
    reinterpret_cast<void*>(&FakeCall),
};

static InspectorTarget* AsTarget(FakeTarget& target) {
    return reinterpret_cast<InspectorTarget*>(&target);
}

static void* const g_targetVtable[] = {nullptr, nullptr};

static bool TailIntact(const FakeTarget& target) {
    for (std::uint8_t byte : target.tail) {
        if (byte != 0xA5) return false;
    }
    return true;
}

template <typename Function>
static bool ThrowsInvalidArgument(Function function) {
    try {
        function();
    } catch (const std::invalid_argument&) {
        return true;
    }
    return false;
}

static void ResetEvents() {
    g_eventCount = 0;
    g_lastThis = nullptr;
}

static VoidFunction MakeCallback(FakeWrapper& wrapper) {
    return VoidFunction{reinterpret_cast<VoidCallableWrapper*>(&wrapper)};
}

static void TestLifetime() {
    alignas(InspectorTarget) unsigned char storage[24];
    std::memset(storage, 0xA5, sizeof(storage));
    InspectorTarget* target = reinterpret_cast<InspectorTarget*>(storage);
    _ZN9Inspector15InspectorTargetC2Ev(target);
    Require(target->vtable && !target->resumeCallback.callableWrapper && !target->isPaused);
    for (int i = 17; i < 24; ++i) Require(storage[i] == 0xA5);
    const auto* vtable = target->vtable;
    void* const* header = reinterpret_cast<void* const*>(vtable) - 2;
    Require(!header[0] && !header[1]);
    Require(!vtable->isProvisional(target));
    void* const* slots = reinterpret_cast<void* const*>(vtable);
    for (int slot : {2, 3, 5, 6, 7}) Require(slots[slot] && slots[slot] == slots[2]);
    for (int slot : {0, 1, 4}) Require(slots[slot] && slots[slot] != slots[2]);

    Require(!_ZNK9Inspector15InspectorTarget8isPausedEv(target));
    _ZN9Inspector15InspectorTarget5pauseEv(target);
    Require(_ZNK9Inspector15InspectorTarget8isPausedEv(target) && target->isPaused);
    _ZN9Inspector15InspectorTarget5pauseEv(target);
    Require(_ZNK9Inspector15InspectorTarget8isPausedEv(target));
    _ZN9Inspector15InspectorTarget6resumeEv(target);
    Require(!_ZNK9Inspector15InspectorTarget8isPausedEv(target));

    g_target = reinterpret_cast<FakeTarget*>(storage);
    ResetEvents();
    FakeWrapper first{g_wrapperVtable};
    FakeWrapper second{g_wrapperVtable};
    VoidFunction callback = MakeCallback(first);
    _ZN9Inspector15InspectorTarget17setResumeCallbackEON3WTF8FunctionIFvvEEE(target, callback);
    Require(!callback.callableWrapper && g_target->resumeCallback == &first && !g_eventCount);
    callback = MakeCallback(second);
    _ZN9Inspector15InspectorTarget17setResumeCallbackEON3WTF8FunctionIFvvEEE(target, callback);
    Require(!callback.callableWrapper && g_target->resumeCallback == &second);
    Require(g_eventCount == 1 && g_events[0] == Deleted && g_lastThis == &first);
    _ZN9Inspector15InspectorTarget5pauseEv(target);
    _ZN9Inspector15InspectorTarget6resumeEv(target);
    Require(g_eventCount == 3 && g_events[1] == Called && g_events[2] == Deleted && g_lastThis == &second && !g_pausedDuringCall);
    Require(!g_target->resumeCallback);

    ResetEvents();
    callback = MakeCallback(first);
    _ZN9Inspector15InspectorTarget17setResumeCallbackEON3WTF8FunctionIFvvEEE(target, callback);
    _ZN9Inspector15InspectorTarget17setResumeCallbackEON3WTF8FunctionIFvvEEE(target, callback);
    Require(!g_target->resumeCallback && g_eventCount == 1 && g_events[0] == Deleted && g_lastThis == &first);

    using Destructor = void (APS5_VABI*)(InspectorTarget*);
    for (const Destructor destroy : {Destructor(&_ZN9Inspector15InspectorTargetD1Ev), Destructor(&_ZN9Inspector15InspectorTargetD2Ev), vtable->completeDestructor}) {
        ResetEvents();
        callback = MakeCallback(second);
        _ZN9Inspector15InspectorTarget17setResumeCallbackEON3WTF8FunctionIFvvEEE(target, callback);
        g_target->vtable = g_targetVtable;
        destroy(target);
        Require(target->vtable == vtable && !g_target->resumeCallback);
        Require(g_eventCount == 1 && g_events[0] == Deleted && g_lastThis == &second);
    }

    for (const Destructor destroy : {Destructor(&_ZN9Inspector15InspectorTargetD0Ev), vtable->deletingDestructor}) {
        std::string reason;
        try {
            destroy(target);
        } catch (const std::runtime_error& error) {
            reason = error.what();
        }
        Require(reason.find(" called with an input the console module faults on") != std::string::npos);
    }

    Require(ThrowsInvalidArgument([] { _ZN9Inspector15InspectorTargetC2Ev(nullptr); }));
    Require(ThrowsInvalidArgument([] { _ZN9Inspector15InspectorTargetD2Ev(nullptr); }));
    Require(ThrowsInvalidArgument([] { _ZN9Inspector15InspectorTarget5pauseEv(nullptr); }));
    Require(ThrowsInvalidArgument([] { _ZNK9Inspector15InspectorTarget8isPausedEv(nullptr); }));
    Require(ThrowsInvalidArgument([&callback] { _ZN9Inspector15InspectorTarget17setResumeCallbackEON3WTF8FunctionIFvvEEE(nullptr, callback); }));
}

int main() {
    FakeTarget target{g_targetVtable, nullptr, 1, {0xA5, 0xA5, 0xA5, 0xA5, 0xA5, 0xA5, 0xA5}};
    g_target = &target;

    _ZN9Inspector15InspectorTarget6resumeEv(AsTarget(target));
    Require(target.isPaused == 0);
    Require(target.resumeCallback == nullptr);
    Require(target.vtable == g_targetVtable);
    Require(g_eventCount == 0);
    Require(TailIntact(target));

    FakeWrapper wrapper{g_wrapperVtable};
    target.isPaused = 1;
    target.resumeCallback = &wrapper;
    _ZN9Inspector15InspectorTarget6resumeEv(AsTarget(target));
    Require(g_eventCount == 2);
    Require(g_events[0] == Called);
    Require(g_events[1] == Deleted);
    Require(g_lastThis == &wrapper);
    Require(g_pausedDuringCall == 0);
    Require(g_callbackDuringCall == &wrapper);
    Require(target.resumeCallback == nullptr);
    Require(target.isPaused == 0);
    Require(target.vtable == g_targetVtable);
    Require(TailIntact(target));

    _ZN9Inspector15InspectorTarget6resumeEv(AsTarget(target));
    Require(g_eventCount == 2);
    Require(target.isPaused == 0);

    Require(ThrowsInvalidArgument([] { _ZN9Inspector15InspectorTarget6resumeEv(nullptr); }));
    FakeWrapper broken{nullptr};
    target.isPaused = 1;
    target.resumeCallback = &broken;
    Require(ThrowsInvalidArgument([&target] { _ZN9Inspector15InspectorTarget6resumeEv(AsTarget(target)); }));
    Require(target.resumeCallback == &broken);
    Require(g_eventCount == 2);

    TestLifetime();

    std::puts("Inspector::InspectorTarget tests passed");
    return 0;
}
