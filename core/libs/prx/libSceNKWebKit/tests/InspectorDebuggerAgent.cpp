#include "InspectorAgentTestSupport.hpp"
#include "JscHandleSupport.hpp"
#include "ProgramSdkVersion.hpp"

#include "prx/libSceNKWebKit/src/WtfScalarKey.hpp"
#include "prx/libSceNKWebKit/src/WtfStringKey.hpp"

#include <cstring>
#include <functional>

using namespace InspectorTest;
using NKWebKit::InspectorAbi::AsyncStackTrace;
using NKWebKit::InspectorAbi::DebuggerAgentVtable;
using NKWebKit::InspectorAbi::DebuggerListenerEntry;
using NKWebKit::InspectorAbi::FrontendDispatcher;
using NKWebKit::InspectorAbi::InspectorDebuggerAgent;
using NKWebKit::InspectorAbi::PauseReason;
using NKWebKit::InspectorAbi::ScriptCallStack;
using NKWebKit::JscAbi::Breakpoint;
using NKWebKit::JscAbi::Debugger;
using NKWebKit::JscAbi::SourceProvider;
using NKWebKit::JscAbi::SourceProviderVtable;
using NKWebKit::JsonAbi::Object;
using NKWebKit::WtfAbi::HashTable;
using NKWebKit::WtfAbi::PointerKeyTraits;
using NKWebKit::WtfAbi::StringKeyTraits;

namespace {

constexpr std::size_t BreakpointSize = 80;

struct RawAction {
    std::uint64_t type;
    StringImpl* data;
    int identifier;
    bool emulateUserGesture;
};

struct RawScript {
    std::uint32_t sourceID;
    StringImpl* strings[4];
    SourceProvider* provider;
    std::uint64_t positions[3];
};

struct RawAsyncCall {
    unsigned type;
    int callback;
    AsyncStackTrace* stackTrace;
};

struct RawProtocolBreakpoint {
    String key;
    StringImpl* identifier;
    StringImpl* url;
    std::uint64_t place[2];
    StringImpl* condition;
    RawAction* actions;
    unsigned capacity;
    unsigned size;
    std::uint64_t counts[2];
};

struct RawDebuggerBreakpoints {
    String key;
    Breakpoint** breakpoints;
    unsigned capacity;
    unsigned size;
};

static_assert(sizeof(Breakpoint) == BreakpointSize);
static_assert(sizeof(RawAction) == sizeof(NKWebKit::JscAbi::BreakpointAction));
static_assert(sizeof(RawScript) == sizeof(NKWebKit::InspectorAbi::ScriptEntry));
static_assert(sizeof(RawAsyncCall) == sizeof(NKWebKit::InspectorAbi::AsyncCallEntry));
static_assert(sizeof(RawProtocolBreakpoint) == sizeof(NKWebKit::InspectorAbi::ProtocolBreakpointEntry));
static_assert(sizeof(RawDebuggerBreakpoints) == sizeof(NKWebKit::InspectorAbi::DebuggerBreakpointsEntry));

using ListenerTable = HashTable<PointerKeyTraits<DebuggerListenerEntry, &DebuggerListenerEntry::listener>>;

template<typename TRaw>
TRaw* MakeTable(unsigned size) {
    constexpr std::size_t MetadataCount = 4;
    auto* const metadata = static_cast<unsigned*>(_ZN3WTF16fastZeroedMallocEm(MetadataCount * sizeof(unsigned) + size * sizeof(TRaw)));
    metadata[2] = size - 1;
    metadata[3] = size;
    return reinterpret_cast<TRaw*>(metadata + MetadataCount);
}

StringImpl* Retained(const String& text) {
    text.impl->refCount += 2;
    return text.impl;
}

int deletedProviders;

const SourceProviderVtable ProviderVtable = {
    [](SourceProvider*) APS5_VABI { Require(false); },
    [](SourceProvider* self) APS5_VABI { ++deletedProviders; _ZN3WTF8fastFreeEPv(self); }};

SourceProvider* MakeProvider(unsigned refCount) {
    auto* const provider = AllocateZeroed<SourceProvider>();
    provider->vtable = &ProviderVtable;
    provider->refCount = refCount;
    return provider;
}

template<typename TValue>
void Write(void* object, std::size_t offset, TValue value) {
    std::memcpy(static_cast<char*>(object) + offset, &value, sizeof(value));
}

unsigned RefCountOf(const Breakpoint* breakpoint) {
    unsigned refCount;
    std::memcpy(&refCount, breakpoint, sizeof(refCount));
    return refCount;
}

Breakpoint* MakeBreakpoint(const String& text, unsigned refCount = 1) {
    void* const breakpoint = _ZN3WTF10fastMallocEm(BreakpointSize);
    std::memset(breakpoint, 0xff, BreakpointSize);
    auto* const actions = AllocateZeroed<RawAction>(2);
    for (int i = 0; i < 2; ++i) actions[i] = {1, Retained(text), i, true};
    Write(breakpoint, 0, refCount);
    Write(breakpoint, 32, Retained(text));
    Write(breakpoint, 40, actions);
    Write(breakpoint, 48, 2U);
    Write(breakpoint, 52, 2U);
    return static_cast<Breakpoint*>(breakpoint);
}

AsyncStackTrace* MakeTrace(unsigned refCount) {
    auto* const trace = AllocateZeroed<AsyncStackTrace>();
    trace->refCount = refCount;
    trace->callStack = AllocateZeroed<ScriptCallStack>();
    trace->callStack->refCount = 1;
    return trace;
}

int clearedStackTraces;

struct DebuggerSession : Session {
    Debugger debugger{};
    DebuggerAgentVtable vtable{};
    String name = Make("Debugger");
    InspectorDebuggerAgent* agent = AllocateZeroed<InspectorDebuggerAgent>();

    DebuggerSession() {
        vtable.didClearAsyncStackTraceData = [](InspectorDebuggerAgent*) APS5_VABI { ++clearedStackTraces; };
        agent->vtable = reinterpret_cast<void* const*>(&vtable);
        Share(agent->name, name);
        agent->debugger = &debugger;
        agent->frontendDispatcher = AllocateZeroed<FrontendDispatcher>();
        agent->frontendDispatcher->router = router;
        agent->backendDispatcher = _ZN9Inspector25DebuggerBackendDispatcher6createERNS_17BackendDispatcherEPNS_32DebuggerBackendDispatcherHandlerE(*backend, nullptr).Leak();
    }
    ~DebuggerSession() {
        if (agent->frontendDispatcher) Destroy(&_ZN9Inspector22InspectorDebuggerAgentD1Ev);
        _ZN3WTF8fastFreeEPv(agent);
    }

    template<typename TDestroy>
    void Destroy(TDestroy destroy) {
        destroy(agent);
        agent->frontendDispatcher = nullptr;
        Require(name.impl->refCount == 2 && backend->refCount == 1 && router->refCount == 2);
    }
};

void TestFlags() {
    context = "Debugger flags";
    DebuggerSession session;
    InspectorDebuggerAgent* const agent = session.agent;
    const auto isPaused = &_ZNK9Inspector22InspectorDebuggerAgent8isPausedEv;
    const auto isActive = &_ZNK9Inspector22InspectorDebuggerAgent17breakpointsActiveEv;
    const auto suppress = &_ZN9Inspector22InspectorDebuggerAgent20setSuppressAllPausesEb;
    auto* const flags = reinterpret_cast<std::uint16_t*>(reinterpret_cast<char*>(&session.debugger) + 40);
    for (int bit = 0; bit < 16; ++bit) {
        *flags = static_cast<std::uint16_t>(1U << bit);
        Require(isPaused(agent) == (bit == 4) && isActive(agent) == (bit == 5));
        *flags = static_cast<std::uint16_t>(~(1U << bit));
        Require(isPaused(agent) == (bit != 4) && isActive(agent) == (bit != 5));
    }
    for (const unsigned initial : {0U, 0xff7fU, 0xffffU, 0x0080U}) {
        *flags = static_cast<std::uint16_t>(initial);
        suppress(agent, true);
        Require(*flags == (initial | 0x80));
        suppress(agent, false);
        Require(*flags == (initial & 0xff7f));
    }
    auto* const bytes = reinterpret_cast<unsigned char*>(agent);
    for (int offset = 224; offset < 231; ++offset) {
        bytes[offset] = 1;
        Require(_ZNK9Inspector22InspectorDebuggerAgent7enabledEv(agent) == (offset == 224));
        Require(_ZNK9Inspector22InspectorDebuggerAgent27pauseOnNextStatementEnabledEv(agent) == (offset == 227));
        bytes[offset] = 0;
    }
    RequireThrows<std::invalid_argument>([] { _ZNK9Inspector22InspectorDebuggerAgent7enabledEv(nullptr); });
}

void TestPause() {
    context = "Debugger pause state";
    DebuggerSession session;
    InspectorDebuggerAgent* const agent = session.agent;
    String errorString = Make("before");
    agent->pausedGlobalObject = &session;
    Require(_ZN9Inspector22InspectorDebuggerAgent12assertPausedERN3WTF6StringE(agent, errorString));
    RequireText(Read(errorString.impl), "before");
    agent->pausedGlobalObject = nullptr;
    Require(!_ZN9Inspector22InspectorDebuggerAgent12assertPausedERN3WTF6StringE(agent, errorString));
    RequireText(Read(errorString.impl), "Must be paused");

    const auto clear = &_ZN9Inspector22InspectorDebuggerAgent17clearPauseDetailsEv;
    Object* const first = _ZN3WTF8JSONImpl6Object6createEv().Leak();
    Object* const second = _ZN3WTF8JSONImpl6Object6createEv().Leak();
    first->refCount = second->refCount = 2;
    constexpr auto Exception = static_cast<PauseReason>(251);
    agent->pauseReason = Exception;
    agent->pauseData.ptr = first;
    clear(agent);
    Require(static_cast<int>(agent->pauseReason) == 74 && !agent->pauseData);
    Require(agent->preBlackboxPauseReason == Exception && agent->preBlackboxPauseData.ptr == first && first->refCount == 2);
    agent->pauseReason = static_cast<PauseReason>(256);
    agent->pauseData.ptr = second;
    clear(agent);
    Require(agent->preBlackboxPauseReason == Exception && agent->preBlackboxPauseData.ptr == first && first->refCount == 2);
    Require(static_cast<int>(agent->pauseReason) == 74 && !agent->pauseData && second->refCount == 1);
    clear(agent);
    Require(static_cast<int>(agent->preBlackboxPauseReason) == 74 && !agent->preBlackboxPauseData && first->refCount == 1);
    NKWebKit::JsonAbi::Deref(first);
    NKWebKit::JsonAbi::Deref(second);
}

void TestListeners() {
    context = "Debugger listeners";
    DebuggerSession session;
    InspectorDebuggerAgent* const agent = session.agent;
    const auto add = &_ZN9Inspector22InspectorDebuggerAgent11addListenerERNS0_8ListenerE;
    const auto remove = &_ZN9Inspector22InspectorDebuggerAgent14removeListenerERNS0_8ListenerE;
    int listeners[40];
    const auto count = [agent] { return ListenerTable{agent->listeners}.KeyCount(); };
    const auto has = [agent](void* listener) { return ListenerTable{agent->listeners}.Find(listener) != nullptr; };
    remove(agent, &listeners[0]);
    Require(!agent->listeners);
    for (int& listener : listeners) {
        add(agent, &listener);
        add(agent, &listener);
    }
    Require(count() == 40);
    for (int& listener : listeners) Require(has(&listener));
    for (int i = 0; i < 40; i += 2) {
        remove(agent, &listeners[i]);
        remove(agent, &listeners[i]);
    }
    Require(count() == 20);
    for (int i = 0; i < 40; ++i) Require(has(&listeners[i]) == (i % 2 == 1));
    RequireThrows<std::invalid_argument>([&] { add(agent, nullptr); });
}

void TestAsyncStackTraces() {
    context = "Debugger async stack traces";
    DebuggerSession session;
    InspectorDebuggerAgent* const agent = session.agent;
    const auto clear = &_ZN9Inspector22InspectorDebuggerAgent24clearAsyncStackTraceDataEv;
    clearedStackTraces = 0;
    clear(agent);
    Require(clearedStackTraces == 1);
    auto* const calls = MakeTable<RawAsyncCall>(8);
    AsyncStackTrace* const shared = MakeTrace(3);
    calls[1] = {0, 7, shared};
    calls[3] = {0xffffffff, 7, reinterpret_cast<AsyncStackTrace*>(8)};
    calls[4] = {2, 0, shared};
    calls[7] = {1, -1, MakeTrace(1)};
    agent->pendingAsyncCalls = reinterpret_cast<NKWebKit::InspectorAbi::AsyncCallEntry*>(calls);
    auto* const words = reinterpret_cast<int*>(agent);
    words[48] = 2;
    words[49] = 7;
    words[50] = 1;
    words[51] = 200;
    clear(agent);
    Require(clearedStackTraces == 2 && shared->refCount == 1 && !agent->pendingAsyncCalls);
    Require(!words[50] && words[51] == 200);
    _ZN9Inspector15AsyncStackTraceD1Ev(shared);
    _ZN3WTF8fastFreeEPv(shared);
}

void TestEvents() {
    context = "Debugger events";
    DebuggerSession session;
    _ZN9Inspector22InspectorDebuggerAgent19failedToParseSourceERKN3WTF6StringES4_iiS4_(session.agent, Make("a.js"), Make("1 +"), 3, -4, Make("Unexpected end"));
    _ZN9Inspector22InspectorDebuggerAgent21breakpointActionSoundEi(session.agent, -9);
    RequireText(TakeAll(session),
        "{\"method\":\"Debugger.scriptFailedToParse\",\"params\":{\"url\":\"a.js\",\"scriptSource\":\"1 +\",\"startLine\":3,\"errorLine\":-4,\"errorMessage\":\"Unexpected end\"}}\n"
        "{\"method\":\"Debugger.playBreakpointActionSound\",\"params\":{\"breakpointActionId\":-9}}\n");
}

void TestPauseOnAssertions() {
    context = "Debugger pause on assertions";
    const AgentMemory<InspectorDebuggerAgent> memory;
    auto* const bytes = reinterpret_cast<unsigned char*>(memory.agent);
    String errorString = Make("kept");
    ProgramSdkVersion::Set(0x05000000);
    for (const bool enabled : {true, false}) {
        std::memset(bytes, 0xa5, sizeof(*memory.agent));
        _ZN9Inspector22InspectorDebuggerAgent20setPauseOnAssertionsERN3WTF6StringEb(memory.agent, errorString, enabled);
        for (std::size_t i = 0; i < sizeof(*memory.agent); ++i) Require(bytes[i] == (i == 202 ? enabled : 0xa5));
    }
    RequireText(Read(errorString.impl), "kept");
    ProgramSdkVersion::Set(0);
}

void TestVersions() {
    context = "Debugger versions";
    DebuggerSession session;
    InspectorDebuggerAgent* const agent = session.agent;
    String errorString;
    const std::string prefix = "_ZN9Inspector22InspectorDebuggerAgent";
    const std::string constPrefix = "_ZNK9Inspector22InspectorDebuggerAgent";
    const auto client = static_cast<void*>(reinterpret_cast<char*>(agent) + 24);
    const std::pair<std::string, std::function<void()>> of613[] = {
        {constPrefix + "7enabledEv", [&] { _ZNK9Inspector22InspectorDebuggerAgent7enabledEv(agent); }},
        {constPrefix + "27pauseOnNextStatementEnabledEv", [&] { _ZNK9Inspector22InspectorDebuggerAgent27pauseOnNextStatementEnabledEv(agent); }},
        {constPrefix + "8isPausedEv", [&] { _ZNK9Inspector22InspectorDebuggerAgent8isPausedEv(agent); }},
        {constPrefix + "17breakpointsActiveEv", [&] { _ZNK9Inspector22InspectorDebuggerAgent17breakpointsActiveEv(agent); }},
        {prefix + "20setSuppressAllPausesEb", [&] { _ZN9Inspector22InspectorDebuggerAgent20setSuppressAllPausesEb(agent, false); }},
        {prefix + "17clearPauseDetailsEv", [&] { _ZN9Inspector22InspectorDebuggerAgent17clearPauseDetailsEv(agent); }},
        {prefix + "24clearAsyncStackTraceDataEv", [&] { _ZN9Inspector22InspectorDebuggerAgent24clearAsyncStackTraceDataEv(agent); }}};
    const std::pair<std::string, std::function<void()>> since613[] = {
        {prefix + "11addListenerERNS0_8ListenerE", [&] { _ZN9Inspector22InspectorDebuggerAgent11addListenerERNS0_8ListenerE(agent, &session); }},
        {prefix + "14removeListenerERNS0_8ListenerE", [&] { _ZN9Inspector22InspectorDebuggerAgent14removeListenerERNS0_8ListenerE(agent, &session); }},
        {prefix + "19failedToParseSourceERKN3WTF6StringES4_iiS4_", [&] { _ZN9Inspector22InspectorDebuggerAgent19failedToParseSourceERKN3WTF6StringES4_iiS4_(agent, errorString, errorString, 1, 2, errorString); }},
        {prefix + "21breakpointActionSoundEi", [&] { _ZN9Inspector22InspectorDebuggerAgent21breakpointActionSoundEi(agent, 1); }}};
    const std::function<void()> destructors[] = {
        [&] { _ZN9Inspector22InspectorDebuggerAgentD1Ev(agent); },
        [&] { _ZN9Inspector22InspectorDebuggerAgentD2Ev(agent); },
        [&] { _ZThn16_N9Inspector22InspectorDebuggerAgentD1Ev(&agent->handler); },
        [&] { _ZThn24_N9Inspector22InspectorDebuggerAgentD1Ev(client); }};
    const auto setPauseOnAssertions = [&] { _ZN9Inspector22InspectorDebuggerAgent20setPauseOnAssertionsERN3WTF6StringEb(agent, errorString, true); };
    for (const std::uint32_t version : {0x05ffffffu, 0x06000000u, 0x08ffffffu, 0x09000000u}) {
        ProgramSdkVersion::Set(version);
        const bool is610 = version < 0x06000000;
        const bool is613 = !is610 && version < 0x09000000;
        for (const auto& [name, call] : of613) {
            if (is613) call();
            else RequireStop(call, name);
        }
        for (const auto& [name, call] : since613) {
            if (is610) RequireStop(call, name);
            else call();
        }
        if (!is610) RequireStop(setPauseOnAssertions, prefix + "20setPauseOnAssertionsERN3WTF6StringEb");
        if (!is613) {
            for (const auto& destroy : destructors) RequireStop(destroy, prefix + "D2Ev");
        }
        for (const std::size_t offset : {96, 104}) {
            void*& pausedGlobalObject = *reinterpret_cast<void**>(reinterpret_cast<char*>(agent) + offset);
            void* const kept = std::exchange(pausedGlobalObject, &session);
            void*& other = *reinterpret_cast<void**>(reinterpret_cast<char*>(agent) + (offset == 96 ? 104 : 96));
            void* const otherKept = std::exchange(other, nullptr);
            Require(_ZN9Inspector22InspectorDebuggerAgent12assertPausedERN3WTF6StringE(agent, errorString) == (is610 == (offset == 96)));
            pausedGlobalObject = kept;
            other = otherKept;
        }
    }
    ProgramSdkVersion::Set(0);
    TakeAll(session);
}

void Fill(InspectorDebuggerAgent& agent, const String& text, Handles& handles, Breakpoint* breakpoint, Object* data) {
    auto* const scripts = MakeTable<RawScript>(8);
    scripts[0].sourceID = 5;
    for (StringImpl*& string : scripts[0].strings) string = Retained(text);
    scripts[0].provider = MakeProvider(1);
    scripts[2].sourceID = 0xffffffff;
    scripts[2].provider = reinterpret_cast<SourceProvider*>(8);
    scripts[7].sourceID = 6;
    agent.scripts = reinterpret_cast<NKWebKit::InspectorAbi::ScriptEntry*>(scripts);

    agent.blackboxedURLs.buffer = AllocateZeroed<NKWebKit::InspectorAbi::BlackboxedURL>(2);
    agent.blackboxedURLs.capacity = agent.blackboxedURLs.size = 2;
    for (int i = 0; i < 2; ++i) agent.blackboxedURLs.buffer[i].url.impl = Retained(text);
    _ZN9Inspector22InspectorDebuggerAgent11addListenerERNS0_8ListenerE(&agent, &handles);
    agent.currentCallStack.slot = handles.Make(FirstCell);

    auto* const protocolBreakpoints = MakeTable<RawProtocolBreakpoint>(8);
    RawProtocolBreakpoint& protocol = protocolBreakpoints[6];
    Share(protocol.key, text);
    protocol.identifier = Retained(text);
    protocol.url = Retained(text);
    protocol.condition = Retained(text);
    protocol.actions = AllocateZeroed<RawAction>();
    protocol.actions->data = Retained(text);
    protocol.capacity = protocol.size = 1;
    protocolBreakpoints[1].key.impl = reinterpret_cast<StringImpl*>(~std::uintptr_t{0});
    agent.protocolBreakpoints = reinterpret_cast<NKWebKit::InspectorAbi::ProtocolBreakpointEntry*>(protocolBreakpoints);

    auto* const debuggerBreakpoints = MakeTable<RawDebuggerBreakpoints>(8);
    Share(debuggerBreakpoints[3].key, text);
    debuggerBreakpoints[3].breakpoints = AllocateZeroed<Breakpoint*>(2);
    debuggerBreakpoints[3].breakpoints[0] = debuggerBreakpoints[3].breakpoints[1] = breakpoint;
    debuggerBreakpoints[3].capacity = debuggerBreakpoints[3].size = 2;
    agent.debuggerBreakpoints = reinterpret_cast<NKWebKit::InspectorAbi::DebuggerBreakpointsEntry*>(debuggerBreakpoints);

    agent.continueToLocationBreakpoint.ptr = breakpoint;
    agent.pauseOnAssertionsBreakpoint.ptr = breakpoint;
    agent.pauseOnMicrotasksBreakpoint.ptr = breakpoint;
    agent.pauseData.ptr = agent.preBlackboxPauseData.ptr = data;

    auto* const calls = MakeTable<RawAsyncCall>(8);
    calls[2] = {3, 1, MakeTrace(1)};
    agent.pendingAsyncCalls = reinterpret_cast<NKWebKit::InspectorAbi::AsyncCallEntry*>(calls);
}

void TestDestruction() {
    const String text = Make("shared");
    Object* const data = _ZN3WTF8JSONImpl6Object6createEv().Leak();
    const auto client = [](InspectorDebuggerAgent* agent) { return static_cast<void*>(reinterpret_cast<char*>(agent) + 24); };
    for (int way = 0; way < 4; ++way) {
        context = "Debugger destructor " + std::to_string(way);
        Handles handles;
        DebuggerSession session;
        InspectorDebuggerAgent& agent = *session.agent;
        Breakpoint* const breakpoint = MakeBreakpoint(text, 6);
        data->refCount = 3;
        deletedProviders = 0;
        Fill(agent, text, handles, breakpoint, data);
        SourceProvider* const sharedProvider = MakeProvider(2);
        agent.scripts[7].sourceProvider.ptr = sharedProvider;
        Require(text.impl->refCount == 2 + 2 * (3 + 4 + 2 + 5 + 1));
        session.Destroy([way, &client](InspectorDebuggerAgent* object) {
            switch (way) {
            case 0: _ZN9Inspector22InspectorDebuggerAgentD1Ev(object); break;
            case 1: _ZN9Inspector22InspectorDebuggerAgentD2Ev(object); break;
            case 2: _ZThn16_N9Inspector22InspectorDebuggerAgentD1Ev(&object->handler); break;
            case 3: _ZThn24_N9Inspector22InspectorDebuggerAgentD1Ev(client(object)); break;
            }
        });
        Require(RefCountOf(breakpoint) == 1 && text.impl->refCount == 2 + 2 * 3);
        Require(deletedProviders == 1 && sharedProvider->refCount == 1 && data->refCount == 1);
        handles.RequireUnused();
        NKWebKit::JscAbi::Release(breakpoint);
        Require(text.impl->refCount == 2);
        _ZN3WTF8fastFreeEPv(sharedProvider);
    }
    NKWebKit::JsonAbi::Deref(data);

    const AgentMemory<InspectorDebuggerAgent> memory;
    InspectorDebuggerAgent* const agent = memory.agent;
    RequireGuestFault([agent] { _ZN9Inspector22InspectorDebuggerAgentD0Ev(agent); });
    RequireGuestFault([agent] { _ZThn16_N9Inspector22InspectorDebuggerAgentD0Ev(&agent->handler); });
    RequireGuestFault([&] { _ZThn24_N9Inspector22InspectorDebuggerAgentD0Ev(client(agent)); });
}

}  // namespace

int main() {
    ProgramSdkVersion::Set(0);
    RunTests({&TestFlags, &TestPause, &TestListeners, &TestAsyncStackTraces, &TestEvents, &TestPauseOnAssertions, &TestVersions, &TestDestruction});
}
