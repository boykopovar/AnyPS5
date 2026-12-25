#include "prx/libSceNKWebKit/include/WtfExports.hpp"
#include "prx/libSceNKWebKit/include/WtfMemoryPressureExports.hpp"
#include "prx/libSceNKWebKit/include/WtfRunLoopExports.hpp"
#include "prx/libSceNKWebKit/include/WtfSystemExports.hpp"
#include "prx/libc/include/General.hpp"
#include "prx/libkernel/include/Api.hpp"

#include <algorithm>
#include <chrono>
#include <cstddef>
#include <cstdio>
#include <cstdlib>
#include <string>
#include <thread>
#include <utility>

namespace {

using namespace NKWebKit::WtfAbi;

constexpr std::size_t GB = std::size_t{1} << 30;
constexpr std::size_t Huge = std::size_t{1} << 60;

void Check(bool value, int line) {
    if (value) return;
    std::fprintf(stderr, "check failed at line %d\n", line);
    std::fflush(stderr);
    std::abort();
}

#define Require(value) Check((value), __LINE__)

std::string events;

void APS5_VABI StatusChanged(MemoryStatusCallable*, std::uint32_t status) {
    events += 'S';
    events += static_cast<char>('0' + status);
}

void APS5_VABI LowMemory(LowMemoryCallable*, std::uint32_t critical, std::uint32_t synchronous) {
    Require(critical <= 1 && synchronous <= 1);
    events += critical ? 'C' : 'n';
    events += synchronous ? 'S' : 'a';
}

void APS5_VABI Kill(VoidCallableWrapper*) {
    events += 'K';
}

const MemoryStatusCallableVtable statusVtable{nullptr, nullptr, StatusChanged};
const LowMemoryCallableVtable lowMemoryVtable{nullptr, nullptr, LowMemory};
void APS5_VABI LimitExceeded(VoidCallableWrapper*) {
    events += 'E';
}

const VoidCallableWrapperVtable killVtable{nullptr, nullptr, Kill};
const VoidCallableWrapperVtable limitExceededVtable{nullptr, nullptr, LimitExceeded};

MemoryStatusCallable statusCallable{&statusVtable};
LowMemoryCallable lowMemoryCallable{&lowMemoryVtable};
VoidCallableWrapper killCallable{&killVtable};
VoidCallableWrapper limitExceededCallable{&limitExceededVtable};

MemoryPressureHandler& Handler() {
    return *_ZN3WTF21MemoryPressureHandler9singletonEv();
}

std::string TakeEvents() {
    return std::exchange(events, {});
}

void Cycle() {
    _ZN3WTF7RunLoop5cycleEj(0);
}

void Install() {
    _ZN3WTF21MemoryPressureHandler7installEv(&Handler());
}

void Trigger(bool critical) {
    _ZN3WTF21MemoryPressureHandler26triggerMemoryPressureEventEb(&Handler(), critical);
}

double HoldOffTime() {
    return _ZNK3WTF7RunLoop9TimerBase16secondsUntilFireEv(&Handler().holdOffTimer.base);
}

void EndHoldOff() {
    _ZN3WTF7RunLoop9TimerBase4stopEv(&Handler().holdOffTimer.base);
}

void UseMonitor(bool use) {
    _ZN3WTF21MemoryPressureHandler33setShouldUsePeriodicMemoryMonitorEb(&Handler(), use);
}

template<typename TField>
TField& At(std::size_t offset) {
    return *reinterpret_cast<TField*>(reinterpret_cast<std::byte*>(&Handler()) + offset);
}

void TestDefaults() {
    MemoryPressureHandler& handler = Handler();
    Require(&handler == &Handler());
    Require(!handler.pageCount && handler.memoryPressureStatus == MemoryPressureStatus::Normal && !handler.isInstalled && !handler.isSimulatingMemoryPressure && handler.shouldLogMemoryPressureEvents);
    Require(handler.processState == WebsamProcessState::Inactive && handler.memoryUsagePolicy == MemoryUsagePolicy::Unrestricted && !handler.measurementTimer);
    Require(handler.configuration.baseThreshold == std::min<std::size_t>(3 * GB, _ZN3WTF7ramSizeEv()));
    Require(handler.configuration.conservativeThresholdFraction == 0.33 && handler.configuration.strictThresholdFraction == 0.5);
    Require(!handler.configuration.killThresholdFraction.hasValue && handler.configuration.pollInterval == 30);
    Require(handler.holdOffTimer.base.runLoop == _ZN3WTF7RunLoop4mainEv() && !_ZNK3WTF7RunLoop9TimerBase8isActiveEv(&handler.holdOffTimer.base));
    _ZN3WTF21MemoryPressureHandler12setPageCountEj(9);
    _ZN3WTF21MemoryPressureHandler15setProcessStateENS_18WebsamProcessStateE(&handler, WebsamProcessState::Active);
    Require(handler.pageCount == 9 && handler.processState == WebsamProcessState::Active);
    Require(At<unsigned>(0) == 9 && At<std::uint8_t>(9) == 0 && At<void*>(112) == _ZN3WTF7RunLoop4mainEv());
    Require(At<double>(64) == 0.33 && At<double>(72) == 0.5 && !At<bool>(88) && At<double>(96) == 30);
    _ZN3WTF21MemoryPressureHandler12setPageCountEj(0);
}

void TestEvents() {
    MemoryPressureHandler& handler = Handler();
    Trigger(true);
    Require(TakeEvents().empty());
    Install();
    Require(handler.isInstalled);
    Trigger(false);
    Require(TakeEvents() == "S2naS0" && !handler.isInstalled && HoldOffTime() > 25 && HoldOffTime() <= 30);
    Install();
    Require(!handler.isInstalled);
    Trigger(true);
    Require(TakeEvents().empty());
    _ZN3WTF7RunLoop9TimerBase5startENS_7SecondsEb(&handler.holdOffTimer.base, 0, false);
    Cycle();
    Require(handler.isInstalled && HoldOffTime() == 0);

    std::thread([] {
        Trigger(true);
        Require(TakeEvents() == "S2S0");
    }).join();
    Require(handler.isInstalled);
    Cycle();
    Require(TakeEvents() == "Ca" && !handler.isInstalled && HoldOffTime() > 0);
    EndHoldOff();
}

void TestSimulatedPressure() {
    MemoryPressureHandler& handler = Handler();
    _ZN3WTF21MemoryPressureHandler26endSimulatedMemoryPressureEv(&handler);
    Require(TakeEvents().empty());
    Install();
    _ZN3WTF21MemoryPressureHandler28beginSimulatedMemoryPressureEv(&handler);
    Require(TakeEvents() == "S0CS" && handler.isSimulatingMemoryPressure && !handler.isInstalled);
    _ZN3WTF21MemoryPressureHandler28beginSimulatedMemoryPressureEv(&handler);
    Require(TakeEvents().empty());
    _ZN3WTF21MemoryPressureHandler26endSimulatedMemoryPressureEv(&handler);
    _ZN3WTF21MemoryPressureHandler26endSimulatedMemoryPressureEv(&handler);
    Require(TakeEvents() == "S0" && !handler.isSimulatingMemoryPressure);
    EndHoldOff();
}

void Measure() {
    MemoryPressureHandler& handler = Handler();
    handler.configuration.pollInterval = 0;
    UseMonitor(true);
    Cycle();
    UseMonitor(false);
    Require(!handler.measurementTimer);
}

void TestMeasurements() {
    MemoryPressureHandler& handler = Handler();
    struct Step {
        double conservative;
        double strict;
        OptionalFraction kill;
        MemoryUsagePolicy policy;
        const char* events;
    };
    const Step steps[] = {
        {1, 1, {1, true}, MemoryUsagePolicy::Unrestricted, ""},
        {0, 1, {1, true}, MemoryUsagePolicy::Conservative, "S0na"},
        {0, 1, {1, true}, MemoryUsagePolicy::Conservative, "na"},
        {0, 0, {1, true}, MemoryUsagePolicy::Strict, "S0Ca"},
        {1, 0, {1, true}, MemoryUsagePolicy::Strict, "Ca"},
        {1, 1, {1, true}, MemoryUsagePolicy::Unrestricted, "S0"},
        {1, 1, {0, true}, MemoryUsagePolicy::Unrestricted, "CSK"},
    };
    for (const Step& step : steps) {
        handler.configuration = {Huge, step.conservative, step.strict, step.kill, 0};
        const MemoryUsagePolicy current = _ZN3WTF21MemoryPressureHandler24currentMemoryUsagePolicyEv(&handler);
        Require(current == step.policy && TakeEvents().empty());
        Measure();
        Require(handler.memoryUsagePolicy == step.policy && TakeEvents() == step.events);
    }

    const std::size_t footprint = _ZN3WTF15memoryFootprintEv();
    handler.configuration = {footprint, 1000, 1000, {4, true}, 0};
    Measure();
    Require(TakeEvents().empty());
    handler.configuration.killThresholdFraction.value = 0.25;
    Measure();
    Require(TakeEvents() == "CSK");
    handler.configuration = {footprint * 4, 0.05, 1, {1, true}, 0};
    Measure();
    Require(TakeEvents() == "S0na");
    handler.configuration = {footprint * 4, 0, 0.05, {1, true}, 0};
    Measure();
    Require(TakeEvents() == "S0Ca");
    handler.configuration = {Huge, 1, 1, {}, 0};
    Measure();
    Require(TakeEvents() == "S0");
    for (const auto state : {WebsamProcessState::Active, WebsamProcessState::Inactive}) {
        _ZN3WTF21MemoryPressureHandler15setProcessStateENS_18WebsamProcessStateE(&handler, state);
        for (const bool reported : {false, true}) {
            At<bool>(8) = reported;
            Measure();
            Require(TakeEvents().empty() && !At<bool>(8) && At<std::uint8_t>(9) == static_cast<std::uint8_t>(state));
        }
    }
    handler.configuration.killThresholdFraction = {0, true};
    At<bool>(8) = true;
    Measure();
    Require(TakeEvents() == "CSK" && At<bool>(8));
    handler.configuration = {Huge, 1, 1, {}, 0};
    Measure();
    Require(TakeEvents().empty() && !At<bool>(8));

    handler.configuration.pollInterval = 0.001;
    handler.configuration.conservativeThresholdFraction = 0;
    UseMonitor(true);
    FunctionTimer* const timer = handler.measurementTimer;
    while (events.size() < 8) {
        std::this_thread::sleep_for(std::chrono::microseconds(300));
        Cycle();
    }
    Require(TakeEvents() == "S0nanana" && handler.measurementTimer == timer);
    UseMonitor(false);
    Cycle();
    Require(TakeEvents().empty());
}

template<typename TAction>
bool Faults(TAction action) {
    try {
        action();
    } catch (const GuestFaultError&) {
        return true;
    }
    return false;
}

void TestMissingCallbacks() {
    MemoryPressureHandler& handler = Handler();
    handler.lowMemoryHandler = nullptr;
    handler.memoryPressureStatusChangedCallback = nullptr;
    _ZN3WTF21MemoryPressureHandler13releaseMemoryENS_8CriticalENS_11SynchronousE(&handler, Critical::Yes, Synchronous::Yes);
    Install();
    Trigger(true);
    Require(!handler.isInstalled && TakeEvents().empty());
    EndHoldOff();
    handler.memoryKillCallback = nullptr;
    handler.configuration = {Huge, 1, 1, {0, true}, 0};
    UseMonitor(true);
    Require(Faults(Cycle));
    UseMonitor(false);
    Require(Faults([] { _ZN3WTF21MemoryPressureHandler7installEv(nullptr); }));
}

PthreadKey exitKey{};

void APS5_VABI TriggerAfterTheMainLoop_nid_no_patch(void* value) {
    if (_ZN3WTF13isMainRunLoopEv()) {
        Require(pthread_setspecific_nid_postfix(exitKey, value) == 0);
        return;
    }
    Require(_ZN3WTF12isMainThreadEv());
    Trigger(true);
    events += value ? '.' : '!';
}

void PrepareExit() {
    Handler().lowMemoryHandler = &lowMemoryCallable;
    Handler().memoryPressureStatusChangedCallback = &statusCallable;
    Install();
    Require(Handler().isInstalled && events.empty());
    Require(pthread_key_create_nid_postfix(&exitKey, reinterpret_cast<pthread_key_destructor_func_t>(TriggerAfterTheMainLoop_nid_no_patch)) == 0);
    Require(pthread_setspecific_nid_postfix(exitKey, &exitKey) == 0);
}

void RunOnTheMainThread() {
    for (int attempt = 0; attempt < 2; ++attempt) Require(Faults([] { _ZN3WTF21MemoryPressureHandler9singletonEv(); }));
    _ZN3WTF20initializeMainThreadEv();
    TestDefaults();
    At<LowMemoryCallable*>(48) = &lowMemoryCallable;
    At<MemoryStatusCallable*>(32) = &statusCallable;
    At<VoidCallableWrapper*>(24) = &killCallable;
    At<VoidCallableWrapper*>(40) = &limitExceededCallable;
    _ZN3WTF21MemoryPressureHandler13releaseMemoryENS_8CriticalENS_11SynchronousE(&Handler(), Critical::No, Synchronous::Yes);
    Require(TakeEvents() == "nS");
    TestEvents();
    TestSimulatedPressure();
    TestMeasurements();
    TestMissingCallbacks();
    PrepareExit();
}

}

int main() {
    std::thread(RunOnTheMainThread).join();
    Require(TakeEvents() == "S2CaS0.");
    std::printf("WTF memory pressure tests passed\n");
    return 0;
}
