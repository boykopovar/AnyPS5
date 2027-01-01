#include "InspectorAgentTestSupport.hpp"
#include "JscHandleSupport.hpp"
#include "prx/libSceNKWebKit/tests/ProgramSdkVersion.hpp"

#include <array>
#include <cmath>
#include <functional>

using namespace InspectorTest;
using NKWebKit::InspectorAbi::CollectionScope;
using NKWebKit::InspectorAbi::FrontendDispatcher;
using NKWebKit::InspectorAbi::GarbageCollectionType;
using NKWebKit::InspectorAbi::HeapAgentVtable;
using NKWebKit::InspectorAbi::InspectorAuditAgent;
using NKWebKit::InspectorAbi::InspectorHeapAgent;
using NKWebKit::InspectorAbi::InspectorRuntimeAgent;
using NKWebKit::InspectorAbi::InspectorScriptProfilerAgent;
using NKWebKit::InspectorAbi::ProfilingReason;

namespace {

constexpr std::ptrdiff_t ThirdBaseOffset = 24;

void* At(void* agent, std::ptrdiff_t offset) {
    return static_cast<char*>(agent) + offset;
}

struct Fixture : Session {
    Environment environment;
    String name = Make("Agent name");

    template<typename TAgent>
    TAgent* MakeAgent() {
        auto* const agent = AllocateZeroed<TAgent>();
        Share(agent->name, name);
        if constexpr (requires { agent->frontendDispatcher; }) {
            agent->frontendDispatcher = AllocateZeroed<FrontendDispatcher>();
            agent->frontendDispatcher->router = router;
        }
        if constexpr (requires { agent->backendDispatcher; })
            agent->backendDispatcher = _ZN9Inspector22AuditBackendDispatcher6createERNS_17BackendDispatcherEPNS_29AuditBackendDispatcherHandlerE(*backend, nullptr).Leak();
        if constexpr (requires { agent->environment; }) agent->environment = &environment.base;
        return agent;
    }

    template<typename TAgent>
    void RequireDestruction(std::string_view kind, const std::vector<std::function<void(TAgent*)>>& complete, const std::vector<std::function<void(TAgent*)>>& deleting) {
        int way = 0;
        for (const auto* group : {&complete, &deleting}) {
            for (const auto& destroy : *group) {
                context = std::string(kind) + " destructor " + std::to_string(way++);
                TAgent* const agent = MakeAgent<TAgent>();
                const bool hasBackendDispatcher = requires { agent->backendDispatcher; };
                Require(name.impl->refCount == 4 && backend->refCount == (hasBackendDispatcher ? 2U : 1U));
                destroy(agent);
                if (group == &complete) _ZN3WTF8fastFreeEPv(agent);
                Require(name.impl->refCount == 2 && backend->refCount == 1 && router->refCount == 2);
            }
        }
    }
};

void TestAudit() {
    Fixture fixture;
    context = "Audit";
    Handles handles;
    const AgentMemory<InspectorAuditAgent> memory;
    InspectorAuditAgent* const agent = memory.agent;
    Require(!_ZNK9Inspector19InspectorAuditAgent14hasActiveAuditEv(agent));
    agent->injectedWebInspectorAuditValue.slot = handles.MakeImmediate(0);
    Require(!_ZNK9Inspector19InspectorAuditAgent14hasActiveAuditEv(agent));
    _ZN9Inspector19InspectorAuditAgentD1Ev(agent);
    handles.RequireUnused();
    for (const auto destroy : {&_ZN9Inspector19InspectorAuditAgentD1Ev, &_ZN9Inspector19InspectorAuditAgentD2Ev}) {
        agent->injectedWebInspectorAuditValue.slot = handles.Make(FirstCell);
        Require(_ZNK9Inspector19InspectorAuditAgent14hasActiveAuditEv(agent));
        destroy(agent);
        Require(!agent->injectedWebInspectorAuditValue.slot);
        handles.RequireUnused();
    }
    fixture.RequireDestruction<InspectorAuditAgent>("Audit", {_ZN9Inspector19InspectorAuditAgentD1Ev, _ZN9Inspector19InspectorAuditAgentD2Ev}, {});
    RequireGuestFault([agent] { _ZN9Inspector19InspectorAuditAgentD0Ev(agent); });
    RequireGuestFault([agent] { _ZThn16_N9Inspector19InspectorAuditAgentD0Ev(&agent->handler); });
    RequireThrows<std::invalid_argument>([] { _ZNK9Inspector19InspectorAuditAgent14hasActiveAuditEv(nullptr); });
}

void TestRuntime() {
    Fixture fixture;
    fixture.RequireDestruction<InspectorRuntimeAgent>("Runtime",
        {_ZN9Inspector21InspectorRuntimeAgentD1Ev, _ZN9Inspector21InspectorRuntimeAgentD2Ev, [](InspectorRuntimeAgent* agent) { _ZThn16_N9Inspector21InspectorRuntimeAgentD1Ev(&agent->handler); }}, {});
    context = "Runtime";
    const AgentMemory<InspectorRuntimeAgent> memory;
    InspectorRuntimeAgent* const agent = memory.agent;
    String errorString = Make("kept");
    _ZN9Inspector21InspectorRuntimeAgent6enableERN3WTF6StringE(agent, errorString);
    const auto* bytes = reinterpret_cast<const unsigned char*>(agent);
    for (std::size_t i = 0; i < sizeof(*agent); ++i) Require(bytes[i] == (i == 48));
    RequireText(Read(errorString.impl), "kept");
    RequireGuestFault([agent] { _ZN9Inspector21InspectorRuntimeAgentD0Ev(agent); });
    RequireGuestFault([agent] { _ZThn16_N9Inspector21InspectorRuntimeAgentD0Ev(&agent->handler); });
}

struct Collection {
    InspectorHeapAgent* agent;
    GarbageCollectionType type;
    double startTime;
    double endTime;
};

std::vector<Collection> collections;

void APS5_VABI RecordCollection(InspectorHeapAgent* agent, GarbageCollectionType type, double startTime, double endTime) {
    collections.push_back({agent, type, startTime, endTime});
}

void TestHeapCollections() {
    context = "Heap collections";
    Environment environment;
    HeapAgentVtable vtable{};
    vtable.dispatchGarbageCollectedEvent = &RecordCollection;
    const AgentMemory<InspectorHeapAgent> memory;
    InspectorHeapAgent* const agent = memory.agent;
    agent->vtable = reinterpret_cast<void* const*>(&vtable);
    agent->environment = &environment.base;
    void* const observer = At(agent, ThirdBaseOffset);
    const auto start = [&](bool usesObserver) {
        if (usesObserver) _ZThn24_N9Inspector18InspectorHeapAgent18willGarbageCollectEv(observer);
        else _ZN9Inspector18InspectorHeapAgent18willGarbageCollectEv(agent);
    };
    const auto finish = [&](bool usesObserver, CollectionScope scope) {
        if (usesObserver) _ZThn24_N9Inspector18InspectorHeapAgent17didGarbageCollectEN3JSC15CollectionScopeE(observer, scope);
        else _ZN9Inspector18InspectorHeapAgent17didGarbageCollectEN3JSC15CollectionScopeE(agent, scope);
    };
    for (const bool usesObserver : {false, true}) {
        agent->isEnabled = false;
        agent->collectionStartTime = 3;
        environment.stopwatch.elapsedTime = 1.5;
        start(usesObserver);
        Require(agent->collectionStartTime == 3);
        finish(usesObserver, CollectionScope::Full);
        Require(std::isnan(agent->collectionStartTime));
        agent->isEnabled = true;
        finish(usesObserver, CollectionScope::Full);
        Require(collections.empty() && std::isnan(agent->collectionStartTime));

        for (const CollectionScope scope : {CollectionScope::Eden, CollectionScope::Full, static_cast<CollectionScope>(2)}) {
            environment.stopwatch.elapsedTime = 1.5;
            start(usesObserver);
            Require(agent->collectionStartTime == 1.5 && collections.empty());
            environment.stopwatch.elapsedTime = 4;
            finish(usesObserver, scope);
            Require(collections.size() == 1 && std::isnan(agent->collectionStartTime));
            const Collection& seen = collections.front();
            Require(static_cast<int>(seen.type) == (scope == CollectionScope::Eden ? 135 : 134));
            Require(seen.agent == agent && seen.startTime == 1.5 && seen.endTime == 4);
            collections.clear();
        }

        for (const auto& [version, full] : {std::pair{0x05ffffffu, 126}, std::pair{0x06000000u, 134}, std::pair{0x08ffffffu, 134}, std::pair{0x09000000u, 148}}) {
            ProgramSdkVersion::Set(version);
            for (const CollectionScope scope : {CollectionScope::Eden, CollectionScope::Full}) {
                start(usesObserver);
                finish(usesObserver, scope);
                Require(collections.size() == 1 && static_cast<int>(collections.front().type) == full + (scope == CollectionScope::Eden));
                collections.clear();
            }
        }
        ProgramSdkVersion::Set(0);

        const double before = _ZN3WTF13MonotonicTime3nowEv().m_value;
        environment.stopwatch.lastStartTime = before - 100;
        start(usesObserver);
        const double after = _ZN3WTF13MonotonicTime3nowEv().m_value;
        Require(agent->collectionStartTime >= 103.999 && agent->collectionStartTime <= 104.001 + after - before);
        environment.stopwatch.lastStartTime = std::numeric_limits<double>::quiet_NaN();
    }
    Require(!agent->isTracking && agent->isEnabled);
}

void TestHeapEvents() {
    Fixture fixture;
    context = "Heap events";
    InspectorHeapAgent* const agent = fixture.MakeAgent<InspectorHeapAgent>();
    const auto dispatch = [agent](int type, double startTime, double endTime) {
        _ZN9Inspector18InspectorHeapAgent29dispatchGarbageCollectedEventENS_8Protocol4Heap17GarbageCollection4TypeEN3WTF7SecondsES6_(agent, static_cast<GarbageCollectionType>(type), startTime, endTime);
    };
    for (const int full : {126, 134, 148}) {
        dispatch(full, 1.5, 2);
        dispatch(full + 1, 0, 0.25);
        RequireText(TakeAll(fixture),
            "{\"method\":\"Heap.garbageCollected\",\"params\":{\"collection\":{\"type\":\"full\",\"startTime\":1.5,\"endTime\":2}}}\n"
            "{\"method\":\"Heap.garbageCollected\",\"params\":{\"collection\":{\"type\":\"partial\",\"startTime\":0,\"endTime\":0.25}}}\n");
        for (const int type : {full - 1, full + 2}) {
            RequireStop([&] { dispatch(type, 0, 0); }, "_ZN9Inspector18InspectorHeapAgent29dispatchGarbageCollectedEventENS_8Protocol4Heap17GarbageCollection4TypeEN3WTF7SecondsES6_");
        }
    }
    _ZN9Inspector18InspectorHeapAgentD0Ev(agent);
    fixture.RequireDestruction<InspectorHeapAgent>("Heap",
        {_ZN9Inspector18InspectorHeapAgentD1Ev, _ZN9Inspector18InspectorHeapAgentD2Ev,
         [](InspectorHeapAgent* object) { _ZThn16_N9Inspector18InspectorHeapAgentD1Ev(&object->handler); },
         [](InspectorHeapAgent* object) { _ZThn24_N9Inspector18InspectorHeapAgentD1Ev(At(object, ThirdBaseOffset)); }},
        {_ZN9Inspector18InspectorHeapAgentD0Ev, [](InspectorHeapAgent* object) { _ZThn16_N9Inspector18InspectorHeapAgentD0Ev(&object->handler); }});
}

void TestScriptProfiler() {
    Fixture fixture;
    context = "ScriptProfiler";
    InspectorScriptProfilerAgent* const agent = fixture.MakeAgent<InspectorScriptProfilerAgent>();
    void* const client = At(agent, ThirdBaseOffset);
    agent->isTracking = agent->isSamplingProfilerEnabled = true;
    Require(!_ZNK9Inspector28InspectorScriptProfilerAgent18isAlreadyProfilingEv(agent));
    Require(!_ZThn24_NK9Inspector28InspectorScriptProfilerAgent18isAlreadyProfilingEv(client));
    const std::array<std::string, 4> names = {"API", "Microtask", "Other", "Other"};
    const auto event = [&names](int reason, const std::string& startTime, const std::string& endTime) {
        return "{\"method\":\"ScriptProfiler.trackingUpdate\",\"params\":{\"event\":{\"startTime\":" + startTime + ",\"endTime\":" + endTime + ",\"type\":\"" + names[reason] + "\"}}}\n";
    };
    fixture.environment.stopwatch.elapsedTime = 2.5;
    for (int reason = 0; reason < 4; ++reason) {
        agent->isEvaluatingScript = true;
        Require(_ZNK9Inspector28InspectorScriptProfilerAgent18isAlreadyProfilingEv(agent));
        Require(_ZThn24_NK9Inspector28InspectorScriptProfilerAgent18isAlreadyProfilingEv(client));
        _ZN9Inspector28InspectorScriptProfilerAgent17didEvaluateScriptEN3WTF7SecondsEN3JSC15ProfilingReasonE(agent, 0.5, static_cast<ProfilingReason>(reason));
        Require(!agent->isEvaluatingScript && agent->isTracking && agent->isSamplingProfilerEnabled);
        agent->isEvaluatingScript = true;
        _ZThn24_N9Inspector28InspectorScriptProfilerAgent17didEvaluateScriptEN3WTF7SecondsEN3JSC15ProfilingReasonE(client, 1.25, static_cast<ProfilingReason>(reason));
        Require(!agent->isEvaluatingScript);
        _ZN9Inspector28InspectorScriptProfilerAgent8addEventEN3WTF7SecondsES2_N3JSC15ProfilingReasonE(agent, 7, 8, static_cast<ProfilingReason>(reason));
        RequireText(TakeAll(fixture), event(reason, "0.5", "2.5") + event(reason, "1.25", "2.5") + event(reason, "7", "8"));
    }
    _ZN9Inspector28InspectorScriptProfilerAgentD0Ev(agent);
    using Agent = InspectorScriptProfilerAgent;
    fixture.RequireDestruction<Agent>("ScriptProfiler",
        {_ZN9Inspector28InspectorScriptProfilerAgentD1Ev,
         [](Agent* object) { _ZThn16_N9Inspector28InspectorScriptProfilerAgentD1Ev(&object->handler); },
         [](Agent* object) { _ZThn24_N9Inspector28InspectorScriptProfilerAgentD1Ev(At(object, ThirdBaseOffset)); }},
        {_ZN9Inspector28InspectorScriptProfilerAgentD0Ev,
         [](Agent* object) { _ZThn16_N9Inspector28InspectorScriptProfilerAgentD0Ev(&object->handler); },
         [](Agent* object) { _ZThn24_N9Inspector28InspectorScriptProfilerAgentD0Ev(At(object, ThirdBaseOffset)); }});
}

}  // namespace

int main() {
    ProgramSdkVersion::Set(0);
    RunTests({&TestAudit, &TestRuntime, &TestHeapCollections, &TestHeapEvents, &TestScriptProfiler});
}
