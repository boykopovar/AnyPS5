#include "InspectorAgentTestSupport.hpp"
#include "JscHandleSupport.hpp"

#include "prx/libSceNKWebKit/src/WtfScalarKey.hpp"
#include "prx/libSceNKWebKit/src/WtfStringKey.hpp"
#include "prx/libSceNKWebKit/tests/ProgramSdkVersion.hpp"

#include <array>
#include <cstring>

using namespace InspectorTest;
using NKWebKit::InspectorAbi::AgentContext;
using NKWebKit::InspectorAbi::ConsoleAgentCommands;
using NKWebKit::InspectorAbi::ConsoleAgentCommands610;
using NKWebKit::InspectorAbi::ConsoleMessage;
using NKWebKit::InspectorAbi::DisconnectReason;
using NKWebKit::InspectorAbi::GlobalObjectIdentifier;
using NKWebKit::InspectorAbi::IdentifiedInjectedScript;
using NKWebKit::InspectorAbi::InjectedScriptManager;
using NKWebKit::InspectorAbi::InspectorConsoleAgent;
using NKWebKit::InspectorAbi::JsonLogValue;
using NKWebKit::InspectorAbi::ScriptArguments;
using NKWebKit::InspectorAbi::ScriptCallFrame613;
using NKWebKit::InspectorAbi::ScriptCallStack;
using NKWebKit::InspectorAbi::ScriptCallStackOf;
using NKWebKit::JsonAbi::Array;
using NKWebKit::JsonAbi::RefPtr;
using NKWebKit::WtfAbi::ExpectedVoidString;
using NKWebKit::WtfAbi::HashTable;
using NKWebKit::WtfAbi::IntegerKeyTraits;
using NKWebKit::WtfAbi::PointerKeyTraits;
using NKWebKit::WtfAbi::StringKeyTraits;

namespace {

struct LabelledValue {
    String label;
    std::uint64_t value;
};

struct RawScript {
    int identifier;
    void* vtable;
    StringImpl* name;
    Slot object;
    void* globalObject;
    void* environment;
};

static_assert(sizeof(RawScript) == sizeof(IdentifiedInjectedScript));
static_assert(sizeof(LabelledValue) == sizeof(NKWebKit::InspectorAbi::ConsoleCounter));
static_assert(sizeof(LabelledValue) == sizeof(NKWebKit::InspectorAbi::ConsoleTimer));

using LabelTable = HashTable<StringKeyTraits<LabelledValue, &LabelledValue::label>>;
using ScriptTable = HashTable<IntegerKeyTraits<RawScript, &RawScript::identifier>>;
using IdentifierTable = HashTable<PointerKeyTraits<GlobalObjectIdentifier, &GlobalObjectIdentifier::globalObject>>;

const std::string Cleared = "{\"method\":\"Console.messagesCleared\"}\n";

template<typename TEntry>
void AddLabel(TEntry*& entries, const String& label) {
    LabelTable table{reinterpret_cast<LabelledValue*>(entries)};
    table.Add(label).entry->value = 1;
    entries = reinterpret_cast<TEntry*>(table.table);
}

ConsoleMessage* MakeMessage(const String& text) {
    auto* const message = AllocateZeroed<ConsoleMessage>();
    Share(message->message, text);
    message->source = 3;
    message->repeatCount = 1;
    return message;
}

std::string MessageEvent(const std::string& text, const std::string& extra = "", const std::string& source = "console-api", const std::string& level = "log", const std::string& type = "log", const std::string& place = "\"line\":0,\"column\":0,\"url\":\"\",\"repeatCount\":1") {
    return "{\"method\":\"Console.messageAdded\",\"params\":{\"message\":{\"source\":\"" + source + "\",\"level\":\"" + level + "\",\"text\":\"" + text + "\",\"type\":\"" + type + "\"," + place + extra + "}}}\n";
}

struct ConsoleSession : Session {
    Environment environment;
    InjectedScriptManager* manager = AllocateZeroed<InjectedScriptManager>();
    InspectorConsoleAgent* agent;

    explicit ConsoleSession(bool usesCompleteConstructor = true, bool answer = false) : environment(answer) {
        manager->environment = &environment.base;
        AgentContext context{&environment.base, manager, router, backend};
        agent = static_cast<InspectorConsoleAgent*>(_ZN3WTF10fastMallocEm(sizeof(InspectorConsoleAgent)));
        std::memset(static_cast<void*>(agent), 0xAA, sizeof(*agent));
        const auto construct = usesCompleteConstructor ? &_ZN9Inspector21InspectorConsoleAgentC1ERNS_12AgentContextE : &_ZN9Inspector21InspectorConsoleAgentC2ERNS_12AgentContextE;
        construct(agent, context);
    }
    ~ConsoleSession() { _ZN3WTF8fastFreeEPv(manager); }

    void Keep(std::initializer_list<ConsoleMessage*> messages) {
        Require(!agent->messages.buffer);
        agent->messages.buffer = AllocateZeroed<ConsoleMessage*>(messages.size());
        std::copy(messages.begin(), messages.end(), agent->messages.buffer);
        agent->messages.capacity = agent->messages.size = static_cast<unsigned>(messages.size());
    }

    bool HasNoMessages() const { return !agent->messages.buffer && !agent->messages.capacity && !agent->messages.size; }

    std::string Replay(ConsoleMessage* message) {
        agent->isEnabled = false;
        Keep({message});
        std::string text = Send(*this, "Console.enable");
        Require(HasNoMessages() && text.ends_with(Success));
        text.resize(text.size() - Success.size());
        return text;
    }

    void AddScript(int identifier, void* globalObject, Slot object) {
        ScriptTable scripts{reinterpret_cast<RawScript*>(manager->injectedScripts)};
        scripts.Add(identifier).entry->object = object;
        manager->injectedScripts = reinterpret_cast<IdentifiedInjectedScript*>(scripts.table);
        IdentifierTable identifiers{manager->identifiers};
        identifiers.Add(globalObject).entry->identifier = identifier;
        manager->identifiers = identifiers.table;
    }

    void RemoveScripts() {
        ScriptTable{reinterpret_cast<RawScript*>(std::exchange(manager->injectedScripts, nullptr))}.Destroy();
        IdentifierTable{std::exchange(manager->identifiers, nullptr)}.Destroy();
    }
};

void TestLifetime() {
    const String text = Make("shared");
    for (int way = 0; way < 9; ++way) {
        context = "Console destructor " + std::to_string(way);
        ConsoleSession session(way % 2);
        InspectorConsoleAgent* const agent = session.agent;
        const auto& table = VtableOf<ConsoleAgentCommands>(*agent);
        RequireText(Read(agent->name.impl), "Console");
        Require(agent->injectedScriptManager == session.manager && agent->frontendDispatcher->router == session.router);
        Require(session.backend->refCount == 2 && session.router->refCount == 2 && !agent->heapAgent);
        Require(session.HasNoMessages() && !agent->expiredMessageCount && !agent->counters && !agent->timers);
        Require(!agent->isEnabled);
        session.Keep({MakeMessage(text), MakeMessage(text)});
        AddLabel(agent->counters, text);
        AddLabel(agent->timers, text);
        Require(text.impl->refCount == 10);
        void* const handler = &agent->handler;
        switch (way) {
        case 0: _ZN9Inspector21InspectorConsoleAgentD2Ev(agent); break;
        case 1: _ZN9Inspector21InspectorConsoleAgentD1Ev(agent); break;
        case 2: _ZThn16_N9Inspector21InspectorConsoleAgentD1Ev(handler); break;
        case 3: table.base.completeDestructor(agent); break;
        case 4: table.handlerCompleteDestructor(handler); break;
        case 5: _ZN9Inspector21InspectorConsoleAgentD0Ev(agent); break;
        case 6: _ZThn16_N9Inspector21InspectorConsoleAgentD0Ev(handler); break;
        case 7: table.base.deletingDestructor(agent); break;
        case 8: table.handlerDeletingDestructor(handler); break;
        }
        if (way < 5) _ZN3WTF8fastFreeEPv(agent);
        Require(text.impl->refCount == 2 && session.backend->refCount == 1 && session.router->refCount == 2);
        Require(session.channel.messages.empty());
    }
}

void TestCommands() {
    context = "Console commands";
    ConsoleSession session;
    InspectorConsoleAgent* const agent = session.agent;
    const auto& table = VtableOf<ConsoleAgentCommands>(*agent);
    const String text = Make("kept");
    session.Keep({MakeMessage(text), MakeMessage(String())});
    RequireText(Send(session, "Console.enable"), MessageEvent("kept") + MessageEvent("") + Success);
    Require(agent->isEnabled && _ZNK9Inspector21InspectorConsoleAgent7enabledEv(agent) && session.HasNoMessages() && text.impl->refCount == 2);

    session.Keep({MakeMessage(text)});
    RequireText(Send(session, "Console.enable"), Success);
    Require(agent->messages.size == 1 && text.impl->refCount == 4);
    agent->expiredMessageCount = 100;
    RequireText(Send(session, "Console.clearMessages"), Cleared + Success);
    Require(session.HasNoMessages() && !agent->expiredMessageCount && text.impl->refCount == 2);
    RequireText(Send(session, "Console.disable"), Success);
    Require(!agent->isEnabled && !_ZNK9Inspector21InspectorConsoleAgent7enabledEv(agent));
    session.Keep({MakeMessage(text)});
    RequireText(Send(session, "Console.clearMessages"), Success);
    Require(session.HasNoMessages() && text.impl->refCount == 2);

    RequireText(Send(session, "Console.getLoggingChannels"), "{\"result\":{\"channels\":[]},\"id\":1}\n");
    RequireText(Send(session, "Console.setLoggingChannelLevel", "{\"source\":\"webrtc\",\"level\":\"verbose\"}"), Failure("Not supported"));

    session.Keep({MakeMessage(text)});
    agent->expiredMessageCount = 5;
    agent->isEnabled = true;
    table.base.didCreateFrontendAndBackend(agent, session.router, session.backend);
    table.base.discardAgent(agent);
    Require(agent->messages.size == 1 && agent->expiredMessageCount == 5 && agent->isEnabled);
    table.base.willDestroyFrontendAndBackend(agent, DisconnectReason::InspectorDestroyed);
    Require(!agent->isEnabled && agent->messages.size == 1);
    table.base.discardValues(agent);
    Require(session.HasNoMessages() && !agent->expiredMessageCount && text.impl->refCount == 2);
    session.Keep({MakeMessage(text)});
    agent->expiredMessageCount = 5;
    agent->isEnabled = true;
    _ZN9Inspector21InspectorConsoleAgent13discardValuesEv(agent);
    Require(session.HasNoMessages() && !agent->expiredMessageCount && agent->isEnabled && text.impl->refCount == 2);
    _ZN9Inspector21InspectorConsoleAgent29willDestroyFrontendAndBackendENS_16DisconnectReasonE(agent, DisconnectReason::InspectedTargetDestroyed);
    Require(!agent->isEnabled);
    { const ExpectedVoidString result = table.commands.enable(agent); Require(result.hasValue && agent->isEnabled); }
    { const ExpectedVoidString result = table.commands.clearMessages(agent); Require(result.hasValue); }
    { const ExpectedVoidString result = table.commands.disable(agent); Require(result.hasValue && !agent->isEnabled); }
    RequireText(TakeAll(session), Cleared);

    Require(!_ZNK9Inspector21InspectorConsoleAgent22developerExtrasEnabledEv(agent));
    session.environment.hasDeveloperExtras = true;
    Require(_ZNK9Inspector21InspectorConsoleAgent22developerExtrasEnabledEv(agent));
    _ZN9Inspector21InspectorConsoleAgentD0Ev(agent);
    RequireThrows<std::invalid_argument>([] { _ZN9Inspector21InspectorConsoleAgent13discardValuesEv(nullptr); });
}

void TestExpiredMessage() {
    context = "Console expired messages";
    ConsoleSession session;
    session.agent->expiredMessageCount = 200;
    session.Keep({MakeMessage(Make("after"))});
    RequireText(Send(session, "Console.enable"), MessageEvent("200 console messages are not shown.", "", "other", "warning") + MessageEvent("after") + Success);
    Require(session.agent->expiredMessageCount == 200);
    _ZN9Inspector21InspectorConsoleAgentD0Ev(session.agent);
}

void TestMessageFields() {
    ConsoleSession session;
    const std::vector<std::string> sources = {"xml", "javascript", "network", "console-api", "storage", "appcache", "rendering", "css", "security", "content-blocker", "media", "mediasource", "webrtc", "itp-debug", "private-click-measurement", "payment-request", "other", "other"};
    const std::vector<std::string> types = {"log", "dir", "dirxml", "table", "trace", "startGroup", "startGroupCollapsed", "endGroup", "clear", "assert", "timing", "profile", "profileEnd", "image", "log"};
    const std::vector<std::string> levels = {"log", "warning", "error", "debug", "info", "log"};
    for (std::size_t i = 0; i < sources.size(); ++i) {
        context = "Console message " + std::to_string(i);
        ConsoleMessage* const message = MakeMessage(Make("text"));
        message->source = static_cast<std::uint8_t>(i);
        message->type = static_cast<std::uint8_t>(i % types.size());
        message->level = static_cast<std::uint8_t>(i % levels.size());
        message->url = Make("file.js");
        message->line = static_cast<unsigned>(i + 1);
        message->column = 0xffffffff - static_cast<unsigned>(i);
        message->repeatCount = static_cast<unsigned>(i * 7);
        message->requestId = Make("0.12");
        const std::string place = "\"line\":" + std::to_string(i + 1) + ",\"column\":-" + std::to_string(i + 1) + ",\"url\":\"file.js\",\"repeatCount\":" + std::to_string(i * 7);
        RequireText(session.Replay(message), MessageEvent("text", i == 2 ? ",\"networkRequestId\":\"0.12\"" : "", sources[i], levels[i % levels.size()], types[i % types.size()], place));
    }

    context = "Console message without a request";
    ConsoleMessage* message = MakeMessage(Make("text"));
    message->source = 2;
    message->requestId = Make("");
    RequireText(session.Replay(message), MessageEvent("text", "", "network"));
    message = MakeMessage(Make("text"));
    message->source = 2;
    RequireText(session.Replay(message), MessageEvent("text", "", "network"));

    context = "Console message with a call stack";
    message = MakeMessage(Make("text"));
    auto* const stack = AllocateZeroed<ScriptCallStackOf<ScriptCallFrame613>>();
    stack->refCount = 2;
    message->callStack = reinterpret_cast<ScriptCallStack*>(stack);
    RequireText(session.Replay(message), MessageEvent("text", ",\"stackTrace\":[]"));
    Require(stack->refCount == 1);
    stack->frames.buffer = AllocateZeroed<ScriptCallFrame613>();
    stack->frames.capacity = stack->frames.size = 1;
    stack->frames.buffer->functionName = Make("run");
    stack->frames.buffer->scriptName = Make("a.js");
    stack->frames.buffer->lineNumber = 3;
    message = MakeMessage(Make("text"));
    message->callStack = reinterpret_cast<ScriptCallStack*>(stack);
    RequireText(session.Replay(message), MessageEvent("text", ",\"stackTrace\":[{\"functionName\":\"run\",\"url\":\"a.js\",\"scriptId\":\"0\",\"lineNumber\":3,\"columnNumber\":0}]"));
    _ZN9Inspector21InspectorConsoleAgentD0Ev(session.agent);
}

ConsoleMessage* MakeScriptMessage(Handles& handles, bool usesLogValue) {
    ConsoleMessage* const message = MakeMessage(Make("values"));
    if (usesLogValue) {
        message->globalObject.slot = handles.Make(ThirdCell);
        message->logValues = AllocateZeroed<JsonLogValue>();
        message->logValues->value = Make("{}");
        message->logValueCapacity = message->logValueCount = 1;
        return message;
    }
    message->arguments = AllocateZeroed<ScriptArguments>();
    message->arguments->refCount = 1;
    message->arguments->globalObject.slot = handles.Make(ThirdCell);
    message->arguments->arguments = AllocateZeroed<NKWebKit::JscAbi::Strong>();
    message->arguments->arguments->slot = handles.MakeImmediate(JsIntegerValue);
    message->arguments->argumentCapacity = message->arguments->argumentCount = 1;
    return message;
}

void TestScriptValues() {
    void* const globalObject = reinterpret_cast<void*>(ThirdCell);
    for (const bool usesLogValue : {false, true}) {
        context = "Console script values " + std::to_string(usesLogValue);
        Handles handles;
        ConsoleSession session;
        RequireText(session.Replay(MakeScriptMessage(handles, usesLogValue)), MessageEvent("values"));
        Require(session.environment.accessCount == 1 && session.environment.lastGlobalObject == globalObject);
        session.AddScript(4, globalObject, nullptr);
        session.environment.canAccessScriptState = true;
        RequireText(session.Replay(MakeScriptMessage(handles, usesLogValue)), MessageEvent("values"));
        Require(session.environment.accessCount == 1);
        handles.RequireUnused();
        RequireNotImplemented([&session] { Send(session, "Console.clearMessages"); });
        session.RemoveScripts();

        const auto requireEngine = [&] {
            ConsoleSession other(true, true);
            if (session.environment.canAccessScriptState) {
                other.Keep({MakeScriptMessage(handles, usesLogValue)});
            } else {
                other.environment.canAccessScriptState = false;
                other.AddScript(4, globalObject, handles.Make(FirstCell));
                other.Keep({MakeScriptMessage(handles, usesLogValue)});
            }
            RequireNotImplemented([&other] { VtableOf<ConsoleAgentCommands>(*other.agent).commands.enable(other.agent); });
            other.RemoveScripts();
            _ZN9Inspector21InspectorConsoleAgentD0Ev(other.agent);
        };
        requireEngine();
        session.environment.canAccessScriptState = false;
        requireEngine();
        _ZN9Inspector21InspectorConsoleAgentD0Ev(session.agent);
    }
}

constexpr std::uint32_t WebKit610Versions[] = {0x03000000, 0x04500000, 0x05500000};

void TestCommandsWebKit610() {
    for (const std::uint32_t version : WebKit610Versions) {
        for (const bool isHandler : {false, true}) {
            context = "Console commands for SDK " + std::to_string(version >> 24) + (isHandler ? " handler" : "");
            ProgramSdkVersion::Set(version);
            ConsoleSession session;
            InspectorConsoleAgent* const agent = session.agent;
            const auto& table = VtableOf<ConsoleAgentCommands610>(*agent);
            const ConsoleAgentCommands610& commands = isHandler ? table.handlerCommands : table.commands;
            void* const self = isHandler ? static_cast<void*>(&agent->handler) : agent;
            const String text = Make("kept"), channel = Make("WebRTC"), level = Make("verbose");
            String error = Make("untouched");
            session.Keep({MakeMessage(text)});
            commands.enable(self, error);
            Require(agent->isEnabled && session.HasNoMessages() && text.impl->refCount == 2);
            RequireText(TakeAll(session), MessageEvent("kept"));
            session.Keep({MakeMessage(text)});
            agent->expiredMessageCount = 3;
            commands.clearMessages(self, error);
            Require(session.HasNoMessages() && !agent->expiredMessageCount && agent->isEnabled);
            RequireText(TakeAll(session), Cleared);
            commands.disable(self, error);
            Require(!agent->isEnabled);
            commands.clearMessages(self, error);
            RequireText(TakeAll(session), "");
            RequireText(Read(error.impl), "untouched");

            RefPtr<Array> channels;
            commands.getLoggingChannels(self, error, channels);
            Require(channels.Get() && channels.Get()->refCount == 1);
            RequireText(Serialize(channels.Get()), "[]");
            Array* const first = channels.Get();
            ++first->refCount;
            commands.getLoggingChannels(self, error, channels);
            Require(channels.Get() != first && first->refCount == 1);
            { const RefPtr<Array> last = RefPtr<Array>::Adopt(first); }
            RequireText(Read(error.impl), "untouched");
            commands.setLoggingChannelLevel(self, error, channel, level);
            RequireText(Read(error.impl), "Not supported");
            commands.setLoggingChannelLevel(self, error, String(), String());
            RequireText(Read(error.impl), "Not supported");
            Require(channel.impl->refCount == 2 && level.impl->refCount == 2);

            session.Keep({MakeMessage(text)});
            agent->isEnabled = true;
            table.base.willDestroyFrontendAndBackend(agent, DisconnectReason::InspectorDestroyed);
            table.base.discardValues(agent);
            Require(!agent->isEnabled && session.HasNoMessages());
            table.handlerDeletingDestructor(&agent->handler);
        }
    }
    ProgramSdkVersion::Set(0);
}

void TestSourceNamesByVersion() {
    struct Case {
        std::uint32_t version;
        std::array<const char*, 4> names;
        const char* expiredSource;
    };
    const Case cases[] = {
        {0x03000000, {"itp-debug", "ad-click-attribution", "other", "other"}, "other"},
        {0x05500000, {"itp-debug", "ad-click-attribution", "other", "other"}, "other"},
        {0x06000000, {"itp-debug", "private-click-measurement", "payment-request", "other"}, "other"},
        {0x09000000, {"itp-debug", "private-click-measurement", "payment-request", "other"}, "other"},
        {0, {"itp-debug", "private-click-measurement", "payment-request", "other"}, "other"}};
    for (const Case& test : cases) {
        context = "Console source names for SDK " + std::to_string(test.version >> 24);
        ProgramSdkVersion::Set(test.version);
        ConsoleSession session;
        const auto replay = [&session, &test](ConsoleMessage* message) {
            session.agent->isEnabled = false;
            session.Keep({message});
            if (test.version && test.version < 0x06000000) {
                String error;
                VtableOf<ConsoleAgentCommands610>(*session.agent).commands.enable(session.agent, error);
                Require(!error.impl);
            } else {
                const ExpectedVoidString result = VtableOf<ConsoleAgentCommands>(*session.agent).commands.enable(session.agent);
                Require(result.hasValue);
            }
            return TakeAll(session);
        };
        for (std::size_t i = 0; i < test.names.size(); ++i) {
            ConsoleMessage* const message = MakeMessage(Make("text"));
            message->source = static_cast<std::uint8_t>(13 + i);
            RequireText(replay(message), MessageEvent("text", "", test.names[i]));
        }
        session.agent->expiredMessageCount = 100;
        RequireText(replay(MakeMessage(Make("after"))), MessageEvent("100 console messages are not shown.", "", test.expiredSource, "warning") + MessageEvent("after"));
        _ZN9Inspector21InspectorConsoleAgentD0Ev(session.agent);
    }
    ProgramSdkVersion::Set(0);
}

int clearCount;

void TestResetWebKit610() {
    for (const std::uint32_t version : WebKit610Versions) {
        context = "Console reset for SDK " + std::to_string(version >> 24);
        ProgramSdkVersion::Set(version);
        ConsoleSession session;
        InspectorConsoleAgent* const agent = session.agent;
        const String label = Make("label");
        for (const bool isEnabled : {false, true}) {
            agent->isEnabled = isEnabled;
            agent->expiredMessageCount = 3;
            session.Keep({MakeMessage(label)});
            AddLabel(agent->counters, label);
            AddLabel(agent->timers, label);
            _ZN9Inspector21InspectorConsoleAgent5resetEv(agent);
            Require(session.HasNoMessages() && !agent->expiredMessageCount && !agent->counters && !agent->timers && label.impl->refCount == 2);
            RequireText(TakeAll(session), isEnabled ? Cleared : "");
        }
        AgentVtable<ConsoleAgentCommands610> derived = VtableOf<ConsoleAgentCommands610>(*agent);
        static void* cleared;
        derived.commands.clearMessages = [](void* self, String& error) APS5_VABI {
            Require(!error.impl);
            error = Make("ignored");
            cleared = self;
            ++clearCount;
        };
        void* const* const original = agent->vtable;
        agent->vtable = reinterpret_cast<void* const*>(&derived.base);
        AddLabel(agent->timers, label);
        clearCount = 0;
        _ZN9Inspector21InspectorConsoleAgent5resetEv(agent);
        Require(clearCount == 1 && cleared == agent && !agent->timers && label.impl->refCount == 2);
        clearCount = 0;
        agent->vtable = original;
        _ZN9Inspector21InspectorConsoleAgentD0Ev(agent);
    }
    ProgramSdkVersion::Set(0);
}

void TestReset() {
    context = "Console reset";
    ConsoleSession session;
    InspectorConsoleAgent* const agent = session.agent;
    const String label = Make("label");
    for (const bool isEnabled : {false, true}) {
        agent->isEnabled = isEnabled;
        agent->expiredMessageCount = 3;
        session.Keep({MakeMessage(label)});
        AddLabel(agent->counters, label);
        AddLabel(agent->timers, label);
        _ZN9Inspector21InspectorConsoleAgent5resetEv(agent);
        Require(session.HasNoMessages() && !agent->expiredMessageCount && !agent->counters && !agent->timers && label.impl->refCount == 2);
        RequireText(TakeAll(session), isEnabled ? Cleared : "");
    }
    AgentVtable<ConsoleAgentCommands> derived = VtableOf<ConsoleAgentCommands>(*agent);
    derived.commands.clearMessages = [](void*) APS5_VABI { ++clearCount; return ExpectedVoidString(Make("ignored")); };
    void* const* const original = agent->vtable;
    agent->vtable = reinterpret_cast<void* const*>(&derived.base);
    AddLabel(agent->timers, label);
    _ZN9Inspector21InspectorConsoleAgent5resetEv(agent);
    Require(clearCount == 1 && !agent->timers && label.impl->refCount == 2);
    agent->vtable = original;
    _ZN9Inspector21InspectorConsoleAgentD0Ev(agent);
}

}  // namespace

int main() {
    ProgramSdkVersion::Set(0);
    RunTests({&TestLifetime, &TestCommands, &TestCommandsWebKit610, &TestExpiredMessage, &TestMessageFields, &TestSourceNamesByVersion, &TestScriptValues, &TestReset, &TestResetWebKit610});
}
