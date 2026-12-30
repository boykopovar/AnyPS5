#include "InspectorAgentTestSupport.hpp"
#include "prx/libSceNKWebKit/tests/ProgramSdkVersion.hpp"

#include "prx/libSceNKWebKit/include/InspectorAgentExports.hpp"

#include <array>
#include <cstring>

using namespace InspectorTest;

namespace {

using NKWebKit::InspectorAbi::AgentContext;
using NKWebKit::InspectorAbi::DisconnectReason;
using NKWebKit::InspectorAbi::InspectorAgent;
using NKWebKit::InspectorAbi::InspectorAgentCommands;
using NKWebKit::InspectorAbi::InspectorAgentCommands610;
using NKWebKit::InspectorAbi::InspectorTarget;
using NKWebKit::InspectorAbi::InspectorTargetAgent;
using NKWebKit::InspectorAbi::InspectorTargetType;
using NKWebKit::InspectorAbi::InspectorTargetVtable;
using NKWebKit::InspectorAbi::TargetAgentCommands;
using NKWebKit::InspectorAbi::TargetAgentCommands610;

std::string TestEvent(const std::string& script) {
    return "{\"method\":\"Inspector.evaluateForTestInFrontend\",\"params\":{\"script\":\"" + script + "\"}}\n";
}

struct InspectorSession : Session {
    Environment environment;
    InspectorAgent* agent;

    explicit InspectorSession(bool isConnected = true) : Session(isConnected) {
        AgentContext context{&environment.base, nullptr, router, backend};
        agent = static_cast<InspectorAgent*>(_ZN3WTF10fastMallocEm(sizeof(InspectorAgent)));
        std::memset(static_cast<void*>(agent), 0xAA, sizeof(*agent));
        _ZN9Inspector14InspectorAgentC2ERNS_12AgentContextE(agent, context);
    }

    void EvaluateForTest(const String& script) { _ZN9Inspector14InspectorAgent25evaluateForTestInFrontendERKN3WTF6StringE(agent, script); }
};

void TestInspectorAgentLifetime() {
    for (int way = 0; way < 6; ++way) {
        context = "Inspector destructor " + std::to_string(way);
        InspectorSession session;
        InspectorAgent* agent = session.agent;
        const auto& table = VtableOf<InspectorAgentCommands>(*agent);
        RequireText(Read(agent->name.impl), "Inspector");
        Require(agent->environment == &session.environment.base && agent->frontendDispatcher->router == session.router);
        Require(session.backend->refCount == 2 && session.router->refCount == 2);
        Require(!agent->pendingEvaluateTestCommands.buffer && !agent->pendingEvaluateTestCommands.capacity && !agent->pendingEvaluateTestCommands.size);
        Require(!agent->pendingInspectData.object && !agent->pendingInspectData.hints && !agent->isEnabled);
        const String script = Make("kept");
        session.EvaluateForTest(script);
        Require(script.impl->refCount == 4);
        void* handler = &agent->handler;
        switch (way) {
        case 0: _ZN9Inspector14InspectorAgentD2Ev(agent); break;
        case 1: _ZThn16_N9Inspector14InspectorAgentD1Ev(handler); break;
        case 2: table.handlerCompleteDestructor(handler); break;
        case 3: _ZN9Inspector14InspectorAgentD0Ev(agent); break;
        case 4: _ZThn16_N9Inspector14InspectorAgentD0Ev(handler); break;
        case 5: table.base.deletingDestructor(agent); break;
        }
        if (way < 3) _ZN3WTF8fastFreeEPv(agent);
        Require(script.impl->refCount == 2 && session.backend->refCount == 1 && session.router->refCount == 2);
        Require(session.channel.messages.empty());
    }
}

void TestInspectorAgentCommands() {
    context = "Inspector commands";
    InspectorSession session;
    InspectorAgent* agent = session.agent;
    const auto& base = VtableOf<InspectorAgentCommands>(*agent).base;
    RequireText(Send(session, "Inspector.initialized"), Success);
    Require(session.environment.initializedCount == 1 && !agent->isEnabled);
    RequireText(Send(session, "Inspector.enable"), Success);
    Require(agent->isEnabled);
    session.EvaluateForTest(Make("now"));
    session.EvaluateForTest(String());
    RequireText(TakeAll(session), TestEvent("now") + TestEvent(""));
    RequireText(Send(session, "Inspector.disable"), Success);
    Require(!agent->isEnabled);

    std::string expected;
    for (int i = 0; i < 22; ++i) {
        const std::string script = "script " + std::to_string(i);
        session.EvaluateForTest(Make(script));
        expected += TestEvent(script);
        Require(agent->pendingEvaluateTestCommands.size == static_cast<unsigned>(i + 1));
        Require(agent->pendingEvaluateTestCommands.capacity == (i < 16 ? 16U : i < 21 ? 21U : 27U));
    }
    Require(session.channel.messages.empty());
    base.didCreateFrontendAndBackend(agent, session.router, session.backend);
    base.discardValues(agent);
    base.discardAgent(agent);
    Require(agent->pendingEvaluateTestCommands.size == 22 && !agent->isEnabled);
    RequireText(Send(session, "Inspector.enable"), expected + Success);
    Require(!agent->pendingEvaluateTestCommands.buffer && !agent->pendingEvaluateTestCommands.capacity && !agent->pendingEvaluateTestCommands.size);
    RequireText(Send(session, "Inspector.enable"), Success);

    RequireText(Send(session, "Inspector.disable"), Success);
    session.EvaluateForTest(Make("dropped"));
    base.willDestroyFrontendAndBackend(agent, DisconnectReason::InspectedTargetDestroyed);
    RequireText(Send(session, "Inspector.enable"), Success);
    base.willDestroyFrontendAndBackend(agent, DisconnectReason::InspectorDestroyed);
    Require(!agent->isEnabled);

    using NKWebKit::JsonAbi::Object;
    agent->pendingInspectData.object.ptr = _ZN3WTF8JSONImpl6Object6createEv().Leak();
    agent->pendingInspectData.hints.ptr = reinterpret_cast<Object*>(_ZN3WTF8JSONImpl5Array6createEv().Leak());
    session.EvaluateForTest(Make("after inspect"));
    RequireText(Send(session, "Inspector.enable"), "{\"method\":\"Inspector.inspect\",\"params\":{\"object\":{},\"hints\":[]}}\n" + TestEvent("after inspect") + Success);
    Require(!agent->pendingInspectData.object && !agent->pendingInspectData.hints);
    RequireText(Send(session, "Inspector.enable"), Success);
    _ZN9Inspector14InspectorAgentD0Ev(agent);
    RequireThrows<std::invalid_argument>([] { _ZN9Inspector14InspectorAgentD0Ev(nullptr); });
}

template<typename TCommand, typename... TArguments>
std::string ErrorOf(TCommand command, void* self, const TArguments&... arguments) {
    String error = Make("untouched");
    command(self, error, arguments...);
    return Read(error.impl);
}

void TestInspectorAgentWebKit610() {
    for (const std::uint32_t version : {0x03000000U, 0x04500000U, 0x05500000U}) {
        for (const bool isHandler : {false, true}) {
            context = "Inspector commands of WebKit 610, " + std::to_string(version) + (isHandler ? " handler" : "");
            ProgramSdkVersion::Set(version);
            InspectorSession session;
            InspectorAgent* agent = session.agent;
            const auto& table = VtableOf<InspectorAgentCommands610>(*agent);
            const InspectorAgentCommands610& commands = isHandler ? table.handlerCommands : table.commands;
            void* self = isHandler ? static_cast<void*>(&agent->handler) : agent;
            session.EvaluateForTest(Make("later"));
            RequireText(ErrorOf(commands.initialized, self), "untouched");
            Require(session.environment.initializedCount == 1 && !agent->isEnabled && session.channel.messages.empty());
            RequireText(ErrorOf(commands.enable, self), "untouched");
            Require(agent->isEnabled);
            RequireText(TakeAll(session), TestEvent("later"));
            session.EvaluateForTest(Make("now"));
            RequireText(TakeAll(session), TestEvent("now"));
            RequireText(ErrorOf(commands.disable, self), "untouched");
            Require(!agent->isEnabled && session.environment.initializedCount == 1);
            table.base.willDestroyFrontendAndBackend(agent, DisconnectReason::InspectorDestroyed);
            table.handlerDeletingDestructor(&agent->handler);
        }
    }
    ProgramSdkVersion::Set(0);
}

struct Target {
    InspectorTarget base;
    String identifier;
    InspectorTargetType type;
    bool isProvisional;
    std::string* log;
    const Channel* channel;
};

Target& Self(const InspectorTarget* target) {
    return *reinterpret_cast<Target*>(const_cast<InspectorTarget*>(target));
}

void Log(const InspectorTarget* target, const std::string& text) {
    *Self(target).log += Read(Self(target).identifier.impl) + " " + text + "\n";
}

void APS5_VABI Connect(InspectorTarget* self, ConnectionType type) {
    const std::string announcement = "{\"targetInfo\":{\"targetId\":\"" + Read(Self(self).identifier.impl) + "\"";
    for (const std::string& message : Self(self).channel->messages) Require(message.find(announcement) == std::string::npos);
    Log(self, std::string("connect ") + (type == ConnectionType::Local ? "local" : "remote") + (self->isPaused ? " paused" : ""));
}

const InspectorTargetVtable TargetVtable = {
    nullptr, nullptr,
    [](const InspectorTarget* self) APS5_VABI -> String { return Self(self).identifier; },
    [](const InspectorTarget* self) APS5_VABI { return Self(self).type; },
    [](const InspectorTarget* self) APS5_VABI { return Self(self).isProvisional; },
    &Connect,
    [](InspectorTarget* self) APS5_VABI { Log(self, "disconnect"); },
    [](InspectorTarget* self, const String& message) APS5_VABI { Log(self, "message " + Read(message.impl)); }};

std::string CreatedEvent(const std::string& identifier, const std::string& type, const std::string& extra = "") {
    return "{\"method\":\"Target.targetCreated\",\"params\":{\"targetInfo\":{\"targetId\":\"" + identifier + "\",\"type\":\"" + type + "\"" + extra + "}}}\n";
}

std::string MessageParameters(const std::string& identifier, const std::string& message) {
    return "{\"targetId\":\"" + identifier + "\",\"message\":\"" + message + "\"}";
}

struct TargetSession : Session {
    InspectorTargetAgent* agent;
    std::string log;

    explicit TargetSession(bool isConnected = true, bool usesCompleteConstructor = true) : Session(isConnected) {
        agent = static_cast<InspectorTargetAgent*>(_ZN3WTF10fastMallocEm(sizeof(InspectorTargetAgent)));
        std::memset(static_cast<void*>(agent), 0xAA, sizeof(*agent));
        const auto construct = usesCompleteConstructor ? &_ZN9Inspector20InspectorTargetAgentC1ERNS_14FrontendRouterERNS_17BackendDispatcherE : &_ZN9Inspector20InspectorTargetAgentC2ERNS_14FrontendRouterERNS_17BackendDispatcherE;
        construct(agent, *router, *backend);
    }

    Target MakeTarget(std::string_view identifier, InspectorTargetType type = InspectorTargetType::Page, bool isProvisional = false) {
        return {{&TargetVtable, {}, false}, Make(identifier), type, isProvisional, &log, &channel};
    }

    std::string TakeLog() { return std::exchange(log, std::string()); }
    void Create(Target& target) { _ZN9Inspector20InspectorTargetAgent13targetCreatedERNS_15InspectorTargetE(agent, target.base); }
    void Destroy(Target& target) { _ZN9Inspector20InspectorTargetAgent15targetDestroyedERNS_15InspectorTargetE(agent, target.base); }
    void Commit(const String& from, const String& to) { _ZN9Inspector20InspectorTargetAgent26didCommitProvisionalTargetERKN3WTF6StringES4_(agent, from, to); }
};

void TestTargetAgentLifetime() {
    for (int way = 0; way < 7; ++way) {
        context = "Target destructor " + std::to_string(way);
        TargetSession session(true, way % 2);
        InspectorTargetAgent* agent = session.agent;
        const auto& table = VtableOf<TargetAgentCommands>(*agent);
        RequireText(Read(agent->name.impl), "Target");
        Require(agent->router == session.router && agent->frontendDispatcher->router == session.router);
        Require(session.backend->refCount == 2 && session.router->refCount == 2);
        Require(!agent->targets && !agent->isConnected && !agent->shouldPauseOnStart);
        Target target = session.MakeTarget("kept");
        session.Create(target);
        Require(target.identifier.impl->refCount == 4);
        void* handler = &agent->handler;
        switch (way) {
        case 0: _ZN9Inspector20InspectorTargetAgentD2Ev(agent); break;
        case 1: _ZN9Inspector20InspectorTargetAgentD1Ev(agent); break;
        case 2: _ZThn16_N9Inspector20InspectorTargetAgentD1Ev(handler); break;
        case 3: table.base.completeDestructor(agent); break;
        case 4: _ZN9Inspector20InspectorTargetAgentD0Ev(agent); break;
        case 5: _ZThn16_N9Inspector20InspectorTargetAgentD0Ev(handler); break;
        case 6: table.handlerDeletingDestructor(handler); break;
        }
        if (way < 4) _ZN3WTF8fastFreeEPv(agent);
        Require(target.identifier.impl->refCount == 2 && session.backend->refCount == 1 && session.router->refCount == 2);
        Require(session.log.empty() && session.channel.messages.empty());
    }
}

void TestTargetSession() {
    context = "Target session";
    TargetSession session;
    InspectorTargetAgent* agent = session.agent;
    const auto& base = VtableOf<TargetAgentCommands>(*agent).base;
    Target page = session.MakeTarget("page");
    Target worker = session.MakeTarget("worker", InspectorTargetType::DedicatedWorker);
    Target service = session.MakeTarget("service", InspectorTargetType::ServiceWorker, true);
    session.Create(page);
    session.Commit(Make("old"), Make("page"));
    session.Destroy(worker);
    Require(session.log.empty() && session.channel.messages.empty());

    _ZN9Inspector20InspectorTargetAgent27didCreateFrontendAndBackendEPNS_14FrontendRouterEPNS_17BackendDispatcherE(agent, session.router, session.backend);
    Require(agent->isConnected);
    RequireText(session.TakeLog(), "page connect local\n");
    RequireText(TakeAll(session), CreatedEvent("page", "page"));
    session.Create(worker);
    RequireText(session.TakeLog(), "worker connect local\n");
    RequireText(TakeAll(session), CreatedEvent("worker", "worker"));

    RequireText(Send(session, "Target.setPauseOnStart", "{\"pauseOnStart\":true}"), Success);
    Require(agent->shouldPauseOnStart && !service.base.isPaused);
    session.Create(service);
    RequireText(session.TakeLog(), "service connect local paused\n");
    RequireText(TakeAll(session), CreatedEvent("service", "service-worker", ",\"isProvisional\":true,\"isPaused\":true"));

    RequireText(Send(session, "Target.resume", "{\"targetId\":\"none\"}"), Failure("Missing target for given targetId"));
    RequireText(Send(session, "Target.resume", "{\"targetId\":\"page\"}"), Failure("Target for given targetId is not paused"));
    RequireText(Send(session, "Target.resume", "{\"targetId\":\"service\"}"), Success);
    Require(!service.base.isPaused);
    RequireText(Send(session, "Target.resume", "{\"targetId\":\"service\"}"), Failure("Target for given targetId is not paused"));
    RequireText(Send(session, "Target.sendMessageToTarget", MessageParameters("worker", "hello")), Success);
    RequireText(Send(session, "Target.sendMessageToTarget", MessageParameters("none", "hello")), Failure("Missing target for given targetId"));
    RequireText(Send(session, "Target.sendMessageToTarget", MessageParameters("", "hello")), Failure("Missing target for given targetId"));
    RequireText(session.TakeLog(), "worker message hello\n");

    session.Commit(Make("old"), Make("service"));
    RequireText(TakeAll(session), "{\"method\":\"Target.didCommitProvisionalTarget\",\"params\":{\"oldTargetId\":\"old\",\"newTargetId\":\"service\"}}\n");
    session.Commit(Make("service"), Make("none"));
    Require(session.channel.messages.empty());
    _ZN9Inspector20InspectorTargetAgent31sendMessageFromTargetToFrontendERKN3WTF6StringES4_(agent, Make("page"), Make("reply"));
    RequireText(TakeAll(session), "{\"method\":\"Target.dispatchMessageFromTarget\",\"params\":{\"targetId\":\"page\",\"message\":\"reply\"}}\n");

    session.Destroy(page);
    session.Destroy(service);
    const std::string destroyed = "{\"method\":\"Target.targetDestroyed\",\"params\":{\"targetId\":\"";
    RequireText(TakeAll(session), destroyed + "page\"}}\n" + destroyed + "service\"}}\n");
    Require(session.log.empty() && page.identifier.impl->refCount == 2);
    Target replacement = session.MakeTarget("worker");
    session.Create(replacement);
    RequireText(TakeAll(session), CreatedEvent("worker", "page", ",\"isPaused\":true"));
    session.TakeLog();
    _ZN9Inspector20InspectorTargetAgent16connectToTargetsEv(agent);
    RequireText(TakeAll(session), CreatedEvent("worker", "page", ",\"isPaused\":true"));
    _ZN9Inspector20InspectorTargetAgent21disconnectFromTargetsEv(agent);
    RequireText(session.TakeLog(), "worker connect local paused\nworker disconnect\n");
    Require(agent->isConnected && agent->shouldPauseOnStart);

    _ZN9Inspector20InspectorTargetAgent29willDestroyFrontendAndBackendENS_16DisconnectReasonE(agent, DisconnectReason::InspectorDestroyed);
    Require(!agent->isConnected && !agent->shouldPauseOnStart);
    RequireText(session.TakeLog(), "worker disconnect\n");
    base.didCreateFrontendAndBackend(agent, session.router, session.backend);
    Require(agent->isConnected);
    base.discardValues(agent);
    base.discardAgent(agent);
    base.willDestroyFrontendAndBackend(agent, DisconnectReason::InspectedTargetDestroyed);
    Require(!agent->isConnected);
    RequireText(session.TakeLog(), "worker connect local paused\nworker disconnect\n");
    TakeAll(session);
    _ZN9Inspector20InspectorTargetAgentD0Ev(agent);
}

void TestTargetAgentWebKit610() {
    for (const std::uint32_t version : {0x03000000U, 0x04500000U, 0x05500000U}) {
        for (const bool isHandler : {false, true}) {
            context = "Target commands of WebKit 610, " + std::to_string(version) + (isHandler ? " handler" : "");
            ProgramSdkVersion::Set(version);
            TargetSession session(true, isHandler);
            InspectorTargetAgent* agent = session.agent;
            const auto& table = VtableOf<TargetAgentCommands610>(*agent);
            const TargetAgentCommands610& commands = isHandler ? table.handlerCommands : table.commands;
            void* self = isHandler ? static_cast<void*>(&agent->handler) : agent;
            Target first = session.MakeTarget("first"), paused = session.MakeTarget("paused");
            table.base.didCreateFrontendAndBackend(agent, session.router, session.backend);
            session.Create(first);
            RequireText(ErrorOf(commands.setPauseOnStart, self, true), "untouched");
            Require(agent->shouldPauseOnStart && !first.base.isPaused);
            session.Create(paused);
            RequireText(session.TakeLog(), "first connect local\npaused connect local paused\n");
            RequireText(TakeAll(session), CreatedEvent("first", "page") + CreatedEvent("paused", "page", ",\"isPaused\":true"));
            RequireText(ErrorOf(commands.setPauseOnStart, self, false), "untouched");
            Require(!agent->shouldPauseOnStart);

            const String firstName = Make("first"), pausedName = Make("paused"), missingName = Make("none"), message = Make("hello");
            RequireText(ErrorOf(commands.resume, self, missingName), "Missing target for given targetId");
            RequireText(ErrorOf(commands.resume, self, firstName), "Target for given targetId is not paused");
            RequireText(ErrorOf(commands.resume, self, pausedName), "untouched");
            Require(!paused.base.isPaused);
            RequireText(ErrorOf(commands.resume, self, pausedName), "Target for given targetId is not paused");
            RequireText(ErrorOf(commands.sendMessageToTarget, self, firstName, message), "untouched");
            RequireText(ErrorOf(commands.sendMessageToTarget, self, missingName, message), "Missing target for given targetId");
            RequireText(ErrorOf(commands.sendMessageToTarget, self, Make(""), message), "Missing target for given targetId");
            RequireText(session.TakeLog(), "first message hello\n");
            Require(session.channel.messages.empty());
            table.base.willDestroyFrontendAndBackend(agent, DisconnectReason::InspectorDestroyed);
            table.handlerDeletingDestructor(&agent->handler);
        }
    }
    ProgramSdkVersion::Set(0);
}

void TestTargetChurn() {
    context = "Target churn";
    TargetSession session;
    Target previous = session.MakeTarget("first");
    session.Create(previous);
    for (int i = 0; i < 60; ++i) {
        Target next = session.MakeTarget("target " + std::to_string(i));
        session.Create(next);
        Require(next.identifier.impl->refCount == 4);
        session.Destroy(previous);
        Require(previous.identifier.impl->refCount == 2);
        previous = next;
        session.Create(previous);
    }
    Require(session.log.empty() && session.channel.messages.empty());
    _ZN9Inspector20InspectorTargetAgent27didCreateFrontendAndBackendEPNS_14FrontendRouterEPNS_17BackendDispatcherE(session.agent, session.router, session.backend);
    RequireText(session.TakeLog(), "target 59 connect local\n");
    RequireText(TakeAll(session), CreatedEvent("target 59", "page"));
    _ZN9Inspector20InspectorTargetAgentD0Ev(session.agent);
}

void TestTargetOrder() {
    const std::pair<std::uint32_t, std::vector<std::string>> orders[] = {
        {0x00000000U, {"page-13", "page-18", "page-2", "page-8"}},
        {0x03000000U, {"page-13", "page-18", "page-2", "page-8"}},
        {0x05500000U, {"page-13", "page-18", "page-2", "page-8"}},
        {0x06000000U, {"page-13", "page-18", "page-2", "page-8"}},
        {0x08600000U, {"page-13", "page-18", "page-2", "page-8"}},
        {0x09000000U, {"page-2", "page-13", "page-8", "page-18"}}};
    for (const auto& [version, order] : orders) {
        context = "Target order, " + std::to_string(version);
        ProgramSdkVersion::Set(version);
        TargetSession session;
        Target targets[] = {session.MakeTarget("page-2"), session.MakeTarget("page-13"), session.MakeTarget("page-18"), session.MakeTarget("page-8")};
        for (Target& target : targets) session.Create(target);
        Require(session.log.empty() && session.channel.messages.empty());
        std::string connected, disconnected, created;
        for (const std::string& identifier : order) {
            connected += identifier + " connect local\n";
            disconnected += identifier + " disconnect\n";
            created += CreatedEvent(identifier, "page");
        }
        _ZN9Inspector20InspectorTargetAgent27didCreateFrontendAndBackendEPNS_14FrontendRouterEPNS_17BackendDispatcherE(session.agent, session.router, session.backend);
        RequireText(session.TakeLog(), connected);
        RequireText(TakeAll(session), created);
        _ZN9Inspector20InspectorTargetAgent21disconnectFromTargetsEv(session.agent);
        RequireText(session.TakeLog(), disconnected);
        for (Target& target : targets) {
            session.Destroy(target);
            Require(target.identifier.impl->refCount == 2);
        }
        _ZN9Inspector20InspectorTargetAgent16connectToTargetsEv(session.agent);
        Require(session.log.empty());
        TakeAll(session);
        _ZN9Inspector20InspectorTargetAgentD0Ev(session.agent);
    }
    ProgramSdkVersion::Set(0);
}

void TestTargetConnectionType() {
    context = "Target connection type";
    TargetSession session(false);
    Require(_ZNK9Inspector20InspectorTargetAgent14connectionTypeEv(session.agent) == ConnectionType::Remote);
    Target target = session.MakeTarget("page");
    _ZN9Inspector20InspectorTargetAgent27didCreateFrontendAndBackendEPNS_14FrontendRouterEPNS_17BackendDispatcherE(session.agent, session.router, session.backend);
    session.Create(target);
    RequireText(session.TakeLog(), "page connect remote\n");
    _ZN9Inspector14FrontendRouter15connectFrontendERNS_15FrontendChannelE(session.router, &session.channel.base);
    Require(_ZNK9Inspector20InspectorTargetAgent14connectionTypeEv(session.agent) == ConnectionType::Local);
    _ZN9Inspector20InspectorTargetAgentD0Ev(session.agent);
    RequireThrows<std::invalid_argument>([] { _ZN9Inspector20InspectorTargetAgent21disconnectFromTargetsEv(nullptr); });
}

void TestLaterVersions() {
    for (const std::uint32_t version : {0x06000000U, 0x08000000U, 0x09000000U}) {
        ProgramSdkVersion::Set(version);
        TestInspectorAgentLifetime();
        TestInspectorAgentCommands();
        TestTargetAgentLifetime();
        TestTargetSession();
    }
    ProgramSdkVersion::Set(0);
}

}  // namespace

int main() {
    ProgramSdkVersion::Set(0);
    RunTests({
        &TestInspectorAgentLifetime,
        &TestInspectorAgentCommands,
        &TestInspectorAgentWebKit610,
        &TestTargetAgentLifetime,
        &TestTargetSession,
        &TestTargetConnectionType,
        &TestTargetAgentWebKit610,
        &TestTargetChurn,
        &TestTargetOrder,
        &TestLaterVersions,
    });
}
