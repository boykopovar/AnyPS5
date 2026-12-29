#include "prx/libSceNKWebKit/include/WtfExports.hpp"
#include "prx/libSceNKWebKit/include/WtfMemoryPressureExports.hpp"
#include "prx/libSceNKWebKit/include/WtfRunLoopExports.hpp"
#include "prx/libSceNKWebKit/include/WtfSystemExports.hpp"
#include "prx/libSceNKWebKit/src/RunLoop.hpp"
#include "prx/libSceNKWebKit/tests/ProgramSdk.hpp"
#include "prx/libc/include/General.hpp"

#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <functional>
#include <string>
#include <utility>

namespace {

using namespace NKWebKit::WtfAbi;

constexpr std::size_t MB = std::size_t{1} << 20;
constexpr std::size_t GB = std::size_t{1} << 30;
constexpr std::size_t Huge = std::size_t{1} << 60;

std::size_t footprint = 0;
std::uint64_t ram = 16 * GB;
std::size_t freedByHandler = 0;
double now = 1000;
double secondsInHandler = 0;
std::string events;

void Check(bool value, int line) {
    if (value) return;
    std::fprintf(stderr, "check failed at line %d, events %s\n", line, events.c_str());
    std::fflush(stderr);
    std::abort();
}

#define Require(value) Check((value), __LINE__)

void APS5_VABI LowMemory(LowMemoryCallable*, std::uint32_t critical, std::uint32_t synchronous) {
    events += critical ? 'C' : 'n';
    events += synchronous ? 'S' : 'a';
    footprint -= freedByHandler;
    now += secondsInHandler;
}

void APS5_VABI Kill(VoidCallableWrapper*) {
    events += 'K';
}

void APS5_VABI LimitExceeded(VoidCallableWrapper*) {
    events += 'E';
}

const LowMemoryCallableVtable lowMemoryVtable{nullptr, nullptr, LowMemory};
const VoidCallableWrapperVtable killVtable{nullptr, nullptr, Kill};
const VoidCallableWrapperVtable limitExceededVtable{nullptr, nullptr, LimitExceeded};

LowMemoryCallable lowMemoryCallable{&lowMemoryVtable};
VoidCallableWrapper killCallable{&killVtable};
VoidCallableWrapper limitExceededCallable{&limitExceededVtable};

MemoryPressureHandler* Self() {
    return _ZN3WTF21MemoryPressureHandler9singletonEv();
}

template<typename THandler>
THandler& Handler() {
    return *reinterpret_cast<THandler*>(Self());
}

std::string Measure(std::size_t bytes) {
    footprint = bytes;
    _ZN3WTF21MemoryPressureHandler33setShouldUsePeriodicMemoryMonitorEb(Self(), true);
    _ZN3WTF7RunLoop5cycleEj(0);
    _ZN3WTF21MemoryPressureHandler33setShouldUsePeriodicMemoryMonitorEb(Self(), false);
    return std::exchange(events, {});
}

void SetState(WebsamProcessState state) {
    _ZN3WTF21MemoryPressureHandler15setProcessStateENS_18WebsamProcessStateE(Self(), state);
}

void SetPageCount(unsigned count) {
    _ZN3WTF21MemoryPressureHandler12setPageCountEj(count);
}

template<typename THandler>
void TestPolicyThresholds() {
    Handler<THandler>().configuration = {1000, 0.25, 0.5, {}, 0};
    SetState(WebsamProcessState::Active);
    Require(Measure(249).empty());
    Require(Measure(250) == "na");
    Require(Measure(499) == "na");
    Require(Measure(500) == "Ca");
    Handler<THandler>().configuration = {Huge, 1, 1, {}, 0};
    Require(Measure(1).empty());
}

template<typename THandler>
void TestInactiveProcessIsKilled() {
    SetState(WebsamProcessState::Inactive);
    Require(Measure(3 * GB - 1).empty());
    Require(Measure(3 * GB) == "CSK");
    freedByHandler = 1;
    Require(Measure(3 * GB) == "CS");
    freedByHandler = 0;
    SetPageCount(2);
    Require(Measure(5 * GB - 1).empty());
    Require(Measure(5 * GB) == "CSK");
    ram = 4 * GB;
    const auto limit = static_cast<std::size_t>(static_cast<double>(ram) * 0.9);
    Require(Measure(limit - 1).empty());
    Require(Measure(limit) == "CSK");
    ram = 16 * GB;
}

void TestActiveProcessIsOnlyReported() {
    using THandler = MemoryPressureHandler613;
    SetState(WebsamProcessState::Active);
    Require(Measure(5 * GB).empty());
    Require(Measure(5 * GB + 1) == "E");
    Require(Measure(9 * GB).empty());
    Require(Measure(5 * GB).empty());
    Require(Measure(9 * GB) == "E");
    SetState(WebsamProcessState::Inactive);
    Require(Measure(9 * GB) == "CSK");
    SetState(WebsamProcessState::Active);
    Handler<THandler>().configuration.killThresholdFraction = {0.5, true};
    Handler<THandler>().configuration.baseThreshold = 8 * GB;
    Require(Measure(4 * GB - 1).empty());
    Require(Measure(4 * GB) == "CSK");
    Handler<THandler>().configuration = {Huge, 1, 1, {}, 0};
    SetPageCount(0);
}

void TestActiveProcessIsKilledAtAHigherLimit() {
    MemoryPressureConfiguration& configuration = Handler<MemoryPressureHandler616>().configuration;
    SetState(WebsamProcessState::Active);
    SetPageCount(0);
    Require(Measure(7 * GB - 1).empty());
    Require(Measure(7 * GB) == "CSK");
    SetPageCount(3);
    ram = 4 * GB;
    Require(Measure(10 * GB - 1).empty());
    Require(Measure(10 * GB) == "CSK");
    ram = 16 * GB + 1;
    Require(Measure(18 * GB - 1).empty());
    Require(Measure(18 * GB) == "CSK");
    ram = 16 * GB;
    configuration.killThresholdFraction = {0.5, true};
    configuration.baseThreshold = 8 * GB;
    Require(Measure(4 * GB - 1).empty());
    Require(Measure(4 * GB) == "CSK");
    configuration = {Huge, 1, 1, {}, 0};
    SetPageCount(0);
}

std::string FireMonitor(std::size_t bytes) {
    footprint = bytes;
    _ZN3WTF21MemoryPressureHandler33setShouldUsePeriodicMemoryMonitorEb(Self(), true);
    _ZN3WTF7RunLoop9TimerBase5startENS_7SecondsEb(&Handler<MemoryPressureHandler610>().measurementTimer->base, 0, true);
    _ZN3WTF7RunLoop5cycleEj(0);
    _ZN3WTF21MemoryPressureHandler33setShouldUsePeriodicMemoryMonitorEb(Self(), false);
    return std::exchange(events, {});
}

void TestFixedLimits() {
    ram = 1000;
    SetState(WebsamProcessState::Inactive);
    Require(FireMonitor(329).empty());
    Require(FireMonitor(330) == "na");
    Require(FireMonitor(499) == "na");
    Require(FireMonitor(500) == "Ca");
    Require(FireMonitor(899) == "Ca");
    Require(FireMonitor(900) == "CSK");
    ram = 16 * GB;
    Require(FireMonitor(static_cast<std::size_t>(0.33 * 3 * GB) - 1).empty());
    struct Limit {
        WebsamProcessState state;
        unsigned pages;
        std::size_t bytes;
        const char* below;
    };
    const Limit limits[] = {
        {WebsamProcessState::Inactive, 0, 2 * GB, "Ca"},
        {WebsamProcessState::Inactive, 1, 2 * GB, "Ca"},
        {WebsamProcessState::Inactive, 2, 3 * GB, "Ca"},
        {WebsamProcessState::Inactive, 9, 6 * GB, "Ca"},
        {WebsamProcessState::Active, 0, 4 * GB, "CaE"},
        {WebsamProcessState::Active, 3, 6 * GB, "CaE"},
        {WebsamProcessState::Active, 9, 8 * GB, "CaE"},
    };
    for (const Limit& limit : limits) {
        SetState(WebsamProcessState::Inactive);
        Require(FireMonitor(GB / 2).empty());
        SetState(limit.state);
        SetPageCount(limit.pages);
        Require(FireMonitor(limit.bytes - 1) == limit.below);
        Require(FireMonitor(limit.bytes) == "CSK");
    }
    SetPageCount(0);
}

template<typename THandler>
void TestHoldOffTime() {
    struct Step {
        std::size_t freed;
        double seconds;
        double holdOff;
    };
    const Step steps[] = {
        {0, 0, 30},
        {MB - 1, 2, 30},
        {MB, 0, 5},
        {MB, 0.125, 5},
        {MB, 0.5, 10},
        {5 * MB, 4, 80},
    };
    for (const Step& step : steps) {
        for (const bool critical : {false, true}) {
            _ZN3WTF21MemoryPressureHandler7installEv(Self());
            Require(Handler<THandler>().isInstalled);
            footprint = 100 * MB;
            freedByHandler = step.freed;
            secondsInHandler = step.seconds;
            _ZN3WTF21MemoryPressureHandler26triggerMemoryPressureEventEb(Self(), critical);
            Require(std::exchange(events, {}) == (critical ? "Ca" : "na") && !Handler<THandler>().isInstalled);
            const ScheduledTask& holdOff = *Handler<THandler>().holdOffTimer.base.scheduledTask;
            Require(holdOff.isActive && !holdOff.isRepeating && holdOff.fireInterval == step.holdOff);
            _ZN3WTF7RunLoop9TimerBase4stopEv(&Handler<THandler>().holdOffTimer.base);
        }
    }
}

template<typename THandler>
void Prepare(std::uint32_t version) {
    ProgramSdk::Use(version);
    THandler& handler = Handler<THandler>();
    handler.lowMemoryHandler = &lowMemoryCallable;
    handler.memoryKillCallback = &killCallable;
    if constexpr (requires { handler.inactiveLimitExceededWhileActiveCallback; }) handler.inactiveLimitExceededWhileActiveCallback = &limitExceededCallable;
    freedByHandler = 0;
    secondsInHandler = 0;
}

}

namespace NKWebKit {

void DispatchOnMainRunLoop(std::function<void()>) {
    Require(false);
}

}

extern "C" {

std::size_t APS5_VABI _ZN3WTF15memoryFootprintEv() {
    return footprint;
}

std::uint64_t APS5_VABI _ZN3WTF7ramSizeEv() {
    return ram;
}

WTF::MonotonicTime APS5_VABI _ZN3WTF13MonotonicTime3nowEv() {
    return {now};
}

}

int main() {
    ProgramSdk::Install();
    _ZN3WTF20initializeMainThreadEv();
    Prepare<MemoryPressureHandler613>(0);
    TestPolicyThresholds<MemoryPressureHandler613>();
    TestInactiveProcessIsKilled<MemoryPressureHandler613>();
    TestActiveProcessIsOnlyReported();
    TestHoldOffTime<MemoryPressureHandler613>();
    Prepare<MemoryPressureHandler610>(ProgramSdk::Sdk300);
    TestFixedLimits();
    TestHoldOffTime<MemoryPressureHandler610>();
    Prepare<MemoryPressureHandler616>(ProgramSdk::Sdk900);
    TestPolicyThresholds<MemoryPressureHandler616>();
    TestInactiveProcessIsKilled<MemoryPressureHandler616>();
    TestActiveProcessIsKilledAtAHigherLimit();
    TestHoldOffTime<MemoryPressureHandler616>();
    ProgramSdk::Use(0);
    std::printf("WTF memory pressure limit tests passed\n");
    return 0;
}
