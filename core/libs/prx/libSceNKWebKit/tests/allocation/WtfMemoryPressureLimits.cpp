#include "prx/libSceNKWebKit/include/WtfExports.hpp"
#include "prx/libSceNKWebKit/include/WtfMemoryPressureExports.hpp"
#include "prx/libSceNKWebKit/include/WtfRunLoopExports.hpp"
#include "prx/libSceNKWebKit/include/WtfSystemExports.hpp"
#include "prx/libSceNKWebKit/src/RunLoop.hpp"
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

MemoryPressureHandler& Handler() {
    return *_ZN3WTF21MemoryPressureHandler9singletonEv();
}

std::string Measure(std::size_t bytes) {
    footprint = bytes;
    _ZN3WTF21MemoryPressureHandler33setShouldUsePeriodicMemoryMonitorEb(&Handler(), true);
    _ZN3WTF7RunLoop5cycleEj(0);
    _ZN3WTF21MemoryPressureHandler33setShouldUsePeriodicMemoryMonitorEb(&Handler(), false);
    return std::exchange(events, {});
}

void SetState(WebsamProcessState state) {
    _ZN3WTF21MemoryPressureHandler15setProcessStateENS_18WebsamProcessStateE(&Handler(), state);
}

void SetPageCount(unsigned count) {
    _ZN3WTF21MemoryPressureHandler12setPageCountEj(count);
}

void TestPolicyThresholds() {
    Handler().configuration = {1000, 0.25, 0.5, {}, 0};
    SetState(WebsamProcessState::Active);
    Require(Measure(249).empty());
    Require(Measure(250) == "na");
    Require(Measure(499) == "na");
    Require(Measure(500) == "Ca");
    Handler().configuration = {Huge, 1, 1, {}, 0};
    Require(Measure(1).empty());
}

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
    SetState(WebsamProcessState::Active);
    Require(Measure(5 * GB).empty());
    Require(Measure(5 * GB + 1) == "E");
    Require(Measure(9 * GB).empty());
    Require(Measure(5 * GB).empty());
    Require(Measure(9 * GB) == "E");
    SetState(WebsamProcessState::Inactive);
    Require(Measure(9 * GB) == "CSK");
    SetState(WebsamProcessState::Active);
    Handler().configuration.killThresholdFraction = {0.5, true};
    Handler().configuration.baseThreshold = 8 * GB;
    Require(Measure(4 * GB - 1).empty());
    Require(Measure(4 * GB) == "CSK");
    Handler().configuration = {Huge, 1, 1, {}, 0};
    SetPageCount(0);
}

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
            _ZN3WTF21MemoryPressureHandler7installEv(&Handler());
            Require(Handler().isInstalled);
            footprint = 100 * MB;
            freedByHandler = step.freed;
            secondsInHandler = step.seconds;
            _ZN3WTF21MemoryPressureHandler26triggerMemoryPressureEventEb(&Handler(), critical);
            Require(std::exchange(events, {}) == (critical ? "Ca" : "na") && !Handler().isInstalled);
            const ScheduledTask& holdOff = *Handler().holdOffTimer.base.scheduledTask;
            Require(holdOff.isActive && !holdOff.isRepeating && holdOff.fireInterval == step.holdOff);
            _ZN3WTF7RunLoop9TimerBase4stopEv(&Handler().holdOffTimer.base);
        }
    }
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
    _ZN3WTF20initializeMainThreadEv();
    Handler().lowMemoryHandler = &lowMemoryCallable;
    Handler().memoryKillCallback = &killCallable;
    Handler().inactiveLimitExceededWhileActiveCallback = &limitExceededCallable;
    TestPolicyThresholds();
    TestInactiveProcessIsKilled();
    TestActiveProcessIsOnlyReported();
    TestHoldOffTime();
    std::printf("WTF memory pressure limit tests passed\n");
    return 0;
}
