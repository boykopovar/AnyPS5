#include "prx/libSceNKWebKit/include/WtfExports.hpp"
#include "prx/libSceNKWebKit/include/WtfMemoryPressureExports.hpp"
#include "prx/libSceNKWebKit/include/WtfRunLoopExports.hpp"
#include "prx/libSceNKWebKit/include/WtfSystemExports.hpp"
#include "prx/libSceNKWebKit/tests/ProgramSdk.hpp"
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

MemoryPressureHandler* Self() {
    return _ZN3WTF21MemoryPressureHandler9singletonEv();
}

template<typename THandler>
THandler& Handler() {
    return *reinterpret_cast<THandler*>(Self());
}

std::string TakeEvents() {
    return std::exchange(events, {});
}

void Cycle() {
    _ZN3WTF7RunLoop5cycleEj(0);
}

void Install() {
    _ZN3WTF21MemoryPressureHandler7installEv(Self());
}

void Trigger(bool critical) {
    _ZN3WTF21MemoryPressureHandler26triggerMemoryPressureEventEb(Self(), critical);
}

template<typename THandler>
double HoldOffTime() {
    return _ZNK3WTF7RunLoop9TimerBase16secondsUntilFireEv(&Handler<THandler>().holdOffTimer.base);
}

template<typename THandler>
void EndHoldOff() {
    _ZN3WTF7RunLoop9TimerBase4stopEv(&Handler<THandler>().holdOffTimer.base);
}

void UseMonitor(bool use) {
    _ZN3WTF21MemoryPressureHandler33setShouldUsePeriodicMemoryMonitorEb(Self(), use);
}

template<typename TField>
TField& At(std::size_t offset) {
    return *reinterpret_cast<TField*>(reinterpret_cast<std::byte*>(Self()) + offset);
}

struct FieldOffsets {
    std::size_t status;
    std::size_t processState;
    std::size_t lowMemoryHandler;
    std::size_t configuration;
    std::size_t holdOffTimer;
};

template<typename THandler>
constexpr FieldOffsets Offsets = {4, 9, 48, 0, 56};

template<>
constexpr FieldOffsets Offsets<MemoryPressureHandler613> = {4, 9, 48, 56, 104};

template<>
constexpr FieldOffsets Offsets<MemoryPressureHandler616> = {4, 8, 40, 48, 96};

template<typename THandler>
void TestDefaults() {
    THandler& handler = Handler<THandler>();
    Require(&handler == &Handler<THandler>());
    Require(!handler.pageCount && !At<std::uint8_t>(Offsets<THandler>.status) && !handler.isInstalled && !handler.isSimulatingMemoryPressure && handler.shouldLogMemoryPressureEvents);
    Require(handler.processState == WebsamProcessState::Inactive && handler.memoryUsagePolicy == MemoryUsagePolicy::Unrestricted && !handler.measurementTimer);
    Require(handler.holdOffTimer.base.runLoop == _ZN3WTF7RunLoop4mainEv() && !_ZNK3WTF7RunLoop9TimerBase8isActiveEv(&handler.holdOffTimer.base));
    _ZN3WTF21MemoryPressureHandler12setPageCountEj(9);
    Require(At<std::uint8_t>(Offsets<THandler>.processState) == 1);
    _ZN3WTF21MemoryPressureHandler15setProcessStateENS_18WebsamProcessStateE(Self(), WebsamProcessState::Active);
    Require(At<unsigned>(0) == 9 && At<std::uint8_t>(Offsets<THandler>.processState) == 0 && At<void*>(Offsets<THandler>.holdOffTimer + 8) == _ZN3WTF7RunLoop4mainEv());
    _ZN3WTF21MemoryPressureHandler12setPageCountEj(0);
    if constexpr (requires { handler.configuration; }) {
        const std::size_t configuration = Offsets<THandler>.configuration;
        Require(At<std::size_t>(configuration) == std::min<std::size_t>(3 * GB, _ZN3WTF7ramSizeEv()));
        Require(At<double>(configuration + 8) == 0.33 && At<double>(configuration + 16) == 0.5 && !At<bool>(configuration + 32) && At<double>(configuration + 40) == 30);
    }
}

template<typename THandler>
constexpr const char* StatusUnderPressure = "S2";

template<>
constexpr const char* StatusUnderPressure<MemoryPressureHandler610> = "S1";

template<typename THandler>
constexpr const char* SimulatedStatus = "S0";

template<>
constexpr const char* SimulatedStatus<MemoryPressureHandler610> = "S1";

template<typename THandler>
void TestEvents() {
    THandler& handler = Handler<THandler>();
    const std::string underPressure = StatusUnderPressure<THandler>;
    Trigger(true);
    Require(TakeEvents().empty());
    Install();
    Require(handler.isInstalled);
    Trigger(false);
    Require(TakeEvents() == underPressure + "naS0" && !handler.isInstalled && HoldOffTime<THandler>() > 25 && HoldOffTime<THandler>() <= 30);
    Install();
    Require(!handler.isInstalled);
    Trigger(true);
    Require(TakeEvents().empty());
    _ZN3WTF7RunLoop9TimerBase5startENS_7SecondsEb(&handler.holdOffTimer.base, 0, false);
    Cycle();
    Require(handler.isInstalled && HoldOffTime<THandler>() == 0);

    std::thread([&] {
        Trigger(true);
        Require(TakeEvents() == underPressure + "S0");
    }).join();
    Require(handler.isInstalled);
    Cycle();
    Require(TakeEvents() == "Ca" && !handler.isInstalled && HoldOffTime<THandler>() > 0);
    EndHoldOff<THandler>();
}

template<typename THandler>
void TestSimulatedPressure() {
    THandler& handler = Handler<THandler>();
    const std::string simulatedPressure = SimulatedStatus<THandler>;
    _ZN3WTF21MemoryPressureHandler26endSimulatedMemoryPressureEv(Self());
    Require(TakeEvents().empty());
    Install();
    _ZN3WTF21MemoryPressureHandler28beginSimulatedMemoryPressureEv(Self());
    Require(TakeEvents() == simulatedPressure + "CS" && handler.isSimulatingMemoryPressure && !handler.isInstalled);
    _ZN3WTF21MemoryPressureHandler28beginSimulatedMemoryPressureEv(Self());
    Require(TakeEvents().empty());
    _ZN3WTF21MemoryPressureHandler26endSimulatedMemoryPressureEv(Self());
    _ZN3WTF21MemoryPressureHandler26endSimulatedMemoryPressureEv(Self());
    Require(TakeEvents() == "S0" && !handler.isSimulatingMemoryPressure);
    EndHoldOff<THandler>();
}

template<typename THandler>
void Measure() {
    THandler& handler = Handler<THandler>();
    handler.configuration.pollInterval = 0;
    UseMonitor(true);
    Cycle();
    UseMonitor(false);
    Require(!handler.measurementTimer);
}

template<typename THandler>
void TestMeasurements() {
    THandler& handler = Handler<THandler>();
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
        const MemoryUsagePolicy current = _ZN3WTF21MemoryPressureHandler24currentMemoryUsagePolicyEv(Self());
        Require(current == step.policy && TakeEvents().empty());
        Measure<THandler>();
        Require(handler.memoryUsagePolicy == step.policy && TakeEvents() == step.events);
    }

    const std::size_t footprint = _ZN3WTF15memoryFootprintEv();
    handler.configuration = {footprint, 1000, 1000, {4, true}, 0};
    Measure<THandler>();
    Require(TakeEvents().empty());
    handler.configuration.killThresholdFraction.value = 0.25;
    Measure<THandler>();
    Require(TakeEvents() == "CSK");
    handler.configuration = {footprint * 4, 0.05, 1, {1, true}, 0};
    Measure<THandler>();
    Require(TakeEvents() == "S0na");
    handler.configuration = {footprint * 4, 0, 0.05, {1, true}, 0};
    Measure<THandler>();
    Require(TakeEvents() == "S0Ca");
    handler.configuration = {Huge, 1, 1, {}, 0};
    Measure<THandler>();
    Require(TakeEvents() == "S0");
    if constexpr (requires { handler.hasReportedInactiveLimitExceededWhileActive; }) {
        for (const auto state : {WebsamProcessState::Active, WebsamProcessState::Inactive}) {
            _ZN3WTF21MemoryPressureHandler15setProcessStateENS_18WebsamProcessStateE(Self(), state);
            for (const bool reported : {false, true}) {
                At<bool>(8) = reported;
                Measure<THandler>();
                Require(TakeEvents().empty() && !At<bool>(8) && At<std::uint8_t>(9) == static_cast<std::uint8_t>(state));
            }
        }
        handler.configuration.killThresholdFraction = {0, true};
        At<bool>(8) = true;
        Measure<THandler>();
        Require(TakeEvents() == "CSK" && At<bool>(8));
        handler.configuration = {Huge, 1, 1, {}, 0};
        Measure<THandler>();
        Require(TakeEvents().empty() && !At<bool>(8));
    }
    _ZN3WTF21MemoryPressureHandler15setProcessStateENS_18WebsamProcessStateE(Self(), WebsamProcessState::Inactive);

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

void TestDefaultMonitor() {
    using THandler = MemoryPressureHandler610;
    THandler& handler = Handler<THandler>();
    Require(_ZN3WTF21MemoryPressureHandler24currentMemoryUsagePolicyEv(nullptr) == MemoryUsagePolicy::Unrestricted);
    UseMonitor(true);
    const double untilFire = _ZNK3WTF7RunLoop9TimerBase16secondsUntilFireEv(&handler.measurementTimer->base);
    Require(untilFire > 25 && untilFire <= 30);
    UseMonitor(false);
    Require(!handler.measurementTimer);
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

template<typename THandler>
void TestMissingCallbacks() {
    THandler& handler = Handler<THandler>();
    handler.lowMemoryHandler = nullptr;
    handler.memoryPressureStatusChangedCallback = nullptr;
    _ZN3WTF21MemoryPressureHandler13releaseMemoryENS_8CriticalENS_11SynchronousE(Self(), Critical::Yes, Synchronous::Yes);
    Install();
    Trigger(true);
    Require(!handler.isInstalled && TakeEvents().empty());
    EndHoldOff<THandler>();
    if constexpr (requires { handler.configuration; }) {
        handler.memoryKillCallback = nullptr;
        handler.configuration = {Huge, 1, 1, {0, true}, 0};
        UseMonitor(true);
        Require(Faults(Cycle));
        UseMonitor(false);
        Require(Faults([] { _ZN3WTF21MemoryPressureHandler24currentMemoryUsagePolicyEv(nullptr); }));
    }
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
    auto& handler = Handler<MemoryPressureHandler613>();
    handler.lowMemoryHandler = &lowMemoryCallable;
    handler.memoryPressureStatusChangedCallback = &statusCallable;
    Install();
    Require(handler.isInstalled && events.empty());
    Require(pthread_key_create_nid_postfix(&exitKey, reinterpret_cast<pthread_key_destructor_func_t>(TriggerAfterTheMainLoop_nid_no_patch)) == 0);
    Require(pthread_setspecific_nid_postfix(exitKey, &exitKey) == 0);
}

template<typename THandler>
void TestVersion(std::uint32_t version) {
    ProgramSdk::Use(version);
    TestDefaults<THandler>();
    if constexpr (requires { Handler<THandler>().inactiveLimitExceededWhileActiveCallback; }) At<VoidCallableWrapper*>(40) = &limitExceededCallable;
    At<LowMemoryCallable*>(Offsets<THandler>.lowMemoryHandler) = &lowMemoryCallable;
    At<MemoryStatusCallable*>(32) = &statusCallable;
    At<VoidCallableWrapper*>(24) = &killCallable;
    _ZN3WTF21MemoryPressureHandler13releaseMemoryENS_8CriticalENS_11SynchronousE(Self(), Critical::No, Synchronous::Yes);
    Require(TakeEvents() == "nS");
    TestEvents<THandler>();
    TestSimulatedPressure<THandler>();
    if constexpr (requires { Handler<THandler>().configuration; }) TestMeasurements<THandler>();
    else TestDefaultMonitor();
    TestMissingCallbacks<THandler>();
}

void RunOnTheMainThread() {
    for (int attempt = 0; attempt < 2; ++attempt) Require(Faults([] { _ZN3WTF21MemoryPressureHandler9singletonEv(); }));
    _ZN3WTF20initializeMainThreadEv();
    TestVersion<MemoryPressureHandler613>(0);
    TestVersion<MemoryPressureHandler610>(ProgramSdk::Sdk300);
    TestVersion<MemoryPressureHandler616>(ProgramSdk::Sdk900);
    ProgramSdk::Use(ProgramSdk::Sdk800);
    PrepareExit();
}

}

int main() {
    ProgramSdk::Install();
    std::thread(RunOnTheMainThread).join();
    Require(TakeEvents() == "S2CaS0.");
    std::printf("WTF memory pressure tests passed\n");
    return 0;
}
