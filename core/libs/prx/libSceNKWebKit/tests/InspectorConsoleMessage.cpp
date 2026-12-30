#include "JscHandleSupport.hpp"
#include "ProgramSdkVersion.hpp"
#include "GuestPages.hpp"
#include "prx/libSceNKWebKit/src/InspectorFrontendEvents.hpp"

#include <array>
#include <cstdlib>
#include <cstring>

using namespace InspectorTest;
using NKWebKit::InspectorAbi::ConsoleMessage;
using NKWebKit::InspectorAbi::ScriptArguments;
using NKWebKit::InspectorAbi::ScriptCallStack;
using NKWebKit::InspectorAbi::ScriptCallStackRef;

namespace {

ScriptArguments* MakeArguments(Handles& handles, std::initializer_list<std::uint64_t> values) {
    auto* const arguments = AllocateZeroed<ScriptArguments>();
    arguments->refCount = 1;
    arguments->globalObject.slot = handles.Make(ThirdCell);
    if (values.size()) arguments->arguments = AllocateZeroed<NKWebKit::JscAbi::Strong>(values.size());
    arguments->argumentCapacity = arguments->argumentCount = static_cast<unsigned>(values.size());
    std::size_t index = 0;
    for (const std::uint64_t value : values)
        arguments->arguments[index++].slot = value < 0x100 || value > 0xffffffff ? handles.MakeImmediate(value) : handles.Make(value);
    return arguments;
}

void CheckArguments() {
    context = "ScriptArguments";
    Handles handles;
    for (const auto destroy : {&_ZN9Inspector15ScriptArgumentsD1Ev, &_ZN9Inspector15ScriptArgumentsD2Ev}) {
        ScriptArguments* const arguments = MakeArguments(handles, {FirstCell, JsIntegerValue, JsUndefinedValue});
        Require(_ZNK9Inspector15ScriptArguments12globalObjectEv(arguments) == reinterpret_cast<void*>(ThirdCell));
        Require(_ZNK9Inspector15ScriptArguments10argumentAtEm(arguments, 0) == FirstCell);
        Require(_ZNK9Inspector15ScriptArguments10argumentAtEm(arguments, 1) == JsIntegerValue);
        Require(_ZNK9Inspector15ScriptArguments10argumentAtEm(arguments, 2) == JsUndefinedValue);
        RequireThrows<std::out_of_range>([arguments] { _ZNK9Inspector15ScriptArguments10argumentAtEm(arguments, 3); });
        RequireThrows<std::out_of_range>([arguments] { _ZNK9Inspector15ScriptArguments10argumentAtEm(arguments, 0x100000000); });
        Require(handles.Listed() == Values({FirstCell, ThirdCell}));
        destroy(arguments);
        handles.RequireUnused();
        _ZN3WTF8fastFreeEPv(arguments);
    }
    ScriptArguments* const empty = MakeArguments(handles, {});
    _ZN9Inspector15ScriptArgumentsD1Ev(empty);
    handles.RequireUnused();
    Require(!_ZNK9Inspector15ScriptArguments12globalObjectEv(empty));
    _ZN3WTF8fastFreeEPv(empty);
}

struct Message {
    ConsoleMessage* object = AllocateZeroed<ConsoleMessage>();
    ~Message() { _ZN3WTF8fastFreeEPv(object); }
};

void CheckFields() {
    context = "ConsoleMessage fields";
    Handles handles;
    const Message message;
    message.object->source = 4;
    message.object->type = 9;
    message.object->level = 3;
    message.object->repeatCount = 0xfffffffe;
    Require(_ZNK9Inspector14ConsoleMessage6sourceEv(message.object) == 4);
    Require(_ZNK9Inspector14ConsoleMessage4typeEv(message.object) == 9);
    Require(_ZNK9Inspector14ConsoleMessage5levelEv(message.object) == 3);
    _ZN9Inspector14ConsoleMessage14incrementCountEv(message.object);
    Require(message.object->repeatCount == 0xffffffff);
    _ZN9Inspector14ConsoleMessage14incrementCountEv(message.object);
    Require(message.object->repeatCount == 0 && !message.object->column && !message.object->requestId.impl);

    Require(!_ZNK9Inspector14ConsoleMessage13argumentCountEv(message.object));
    Require(!_ZNK9Inspector14ConsoleMessage12globalObjectEv(message.object));
    message.object->globalObject.slot = handles.Make(FirstCell);
    Require(_ZNK9Inspector14ConsoleMessage12globalObjectEv(message.object) == reinterpret_cast<void*>(FirstCell));
    message.object->arguments = MakeArguments(handles, {SecondCell, SecondCell});
    Require(_ZNK9Inspector14ConsoleMessage13argumentCountEv(message.object) == 2);
    Require(_ZNK9Inspector14ConsoleMessage12globalObjectEv(message.object) == reinterpret_cast<void*>(ThirdCell));
    _ZN9Inspector14ConsoleMessageD1Ev(message.object);
    handles.RequireUnused();
}

void CheckRepeatEvent() {
    using NKWebKit::InspectorAbi::FrontendDispatcher;
    const auto update = &_ZN9Inspector14ConsoleMessage26updateRepeatCountInConsoleERNS_25ConsoleFrontendDispatcherE;
    for (const auto sdk : {0x01000000u, 0x02300000u, 0x02ffffffu, 0x03000000u, 0x06000000u, 0x08ffffffu, 0x09000000u, 0u}) {
        context = "Console.messageRepeatCountUpdated SDK " + std::to_string(sdk);
        ProgramSdkVersion::Set(sdk);
        Channel second{{ChannelVtable}, {}};
        Session session(false);
        FrontendDispatcher dispatcher{session.router};
        alignas(ConsoleMessage) std::array<unsigned char, 96> bytes{};
        auto* const message = reinterpret_cast<ConsoleMessage*>(bytes.data());
        const bool legacy = sdk && sdk < 0x03000000u;
        const unsigned countOffset = legacy ? 80 : 72;
        const unsigned line = 41;
        const unsigned column = 53;
        std::memcpy(bytes.data() + countOffset - 8, &line, sizeof(line));
        std::memcpy(bytes.data() + countOffset - 4, &column, sizeof(column));
        if (sdk >= 0x09000000u) {
            const double originalTimestamp = 12.5;
            std::memcpy(bytes.data() + 88, &originalTimestamp, sizeof(originalTimestamp));
        }
        update(message, &dispatcher);
        Require(session.channel.messages.empty());
        _ZN9Inspector14FrontendRouter15connectFrontendERNS_15FrontendChannelE(session.router, &session.channel.base);
        _ZN9Inspector14FrontendRouter15connectFrontendERNS_15FrontendChannelE(session.router, &second.base);
        for (const unsigned count : {0u, 7u, 0x80000000u, 0xffffffffu}) {
            const unsigned previous = count - 1u;
            std::memcpy(bytes.data() + countOffset, &previous, sizeof(previous));
            auto expected = bytes;
            std::memcpy(expected.data() + countOffset, &count, sizeof(count));
            _ZN9Inspector14ConsoleMessage14incrementCountEv(message);
            Require(bytes == expected && session.channel.messages.empty() && second.messages.empty());
            const double before = _ZN3WTF8WallTime3nowEv().m_value;
            update(message, &dispatcher);
            const double after = _ZN3WTF8WallTime3nowEv().m_value;
            Require(bytes == expected && dispatcher.router == session.router);
            const std::string event = session.TakeMessage();
            Require(second.messages.size() == 1 && second.messages.front() == event);
            second.messages.clear();
            std::string prefix = R"({"method":"Console.messageRepeatCountUpdated","params":{"count":)";
            prefix += std::to_string(static_cast<int>(count));
            if (sdk < 0x09000000u) {
                RequireText(event, prefix + "}}");
                continue;
            }
            prefix += R"(,"timestamp":)";
            Require(event.starts_with(prefix));
            char* end = nullptr;
            const double timestamp = std::strtod(event.c_str() + prefix.size(), &end);
            Require(before <= timestamp && timestamp <= after);
            RequireText(end, "}}");
        }
        const unsigned protectedCount = 17;
        std::memcpy(bytes.data() + countOffset, &protectedCount, sizeof(protectedCount));
        GuestPages pages;
        auto* const storage = pages.LastBytes(bytes.size());
        std::memcpy(storage, bytes.data(), bytes.size());
        pages.MakeReadOnly();
        auto* const readOnly = reinterpret_cast<ConsoleMessage*>(storage);
        RequireThrows<std::invalid_argument>([&] { _ZN9Inspector14ConsoleMessage14incrementCountEv(readOnly); });
        Require(session.channel.messages.empty() && second.messages.empty());
        update(readOnly, &dispatcher);
        const auto event = session.TakeMessage();
        constexpr std::string_view prefix = R"({"method":"Console.messageRepeatCountUpdated","params":{"count":17)";
        Require(event.starts_with(prefix) && event[prefix.size()] == (sdk >= 0x09000000u ? ',' : '}'));
        Require(second.messages.size() == 1 && second.messages.front() == event);
        second.messages.clear();

        auto* const unavailable = reinterpret_cast<ConsoleMessage*>(pages.LastBytes(countOffset));
        RequireThrows<std::invalid_argument>([&] { _ZN9Inspector14ConsoleMessage14incrementCountEv(unavailable); });
        RequireThrows<std::invalid_argument>([&] { update(unavailable, &dispatcher); });
        Require(session.channel.messages.empty() && second.messages.empty());
        Require(std::memcmp(storage, bytes.data(), bytes.size()) == 0);

        FrontendDispatcher missing{nullptr};
        RequireThrows<std::invalid_argument>([] { _ZN9Inspector14ConsoleMessage14incrementCountEv(nullptr); });
        RequireThrows<std::invalid_argument>([&] { update(nullptr, &dispatcher); });
        RequireThrows<std::invalid_argument>([&] { update(message, nullptr); });
        RequireThrows<std::invalid_argument>([&] { update(message, &missing); });
        Require(session.channel.messages.empty() && second.messages.empty());
    }
}

void CheckClear() {
    context = "ConsoleMessage::clear";
    Handles handles;
    for (const char* const content : {static_cast<const char*>(nullptr), "", "text"}) {
        const String text = content ? Make(content) : String();
        const Message message;
        if (content) Share(message.object->message, text);
        message.object->arguments = MakeArguments(handles, {SecondCell});
        message.object->globalObject.slot = handles.Make(FirstCell);
        ScriptArguments* const arguments = message.object->arguments;
        arguments->refCount = 2;
        _ZN9Inspector14ConsoleMessage5clearEv(message.object);
        RequireText(Read(message.object->message.impl), content ? content : "<message collected>");
        Require(!message.object->arguments && !message.object->globalObject.slot && arguments->refCount == 1);
        Require(handles.Listed() == Values({SecondCell, ThirdCell}));
        message.object->arguments = arguments;
        _ZN9Inspector14ConsoleMessage5clearEv(message.object);
        Require(!message.object->arguments);
        handles.RequireUnused();

        const Slot empty = handles.MakeImmediate(0);
        message.object->globalObject.slot = empty;
        _ZN9Inspector14ConsoleMessage5clearEv(message.object);
        Require(message.object->globalObject.slot == empty);
        _ZN9Inspector14ConsoleMessageD1Ev(message.object);
        handles.RequireUnused();
    }
}

void CheckDestruction() {
    context = "ConsoleMessage destruction";
    Handles handles;
    const String text = Make("shared");
    const unsigned references = text.impl->refCount;
    for (const auto destroy : {&_ZN9Inspector14ConsoleMessageD1Ev, &_ZN9Inspector14ConsoleMessageD2Ev}) {
        const Message message;
        Share(message.object->message, text);
        Share(message.object->url, text);
        Share(message.object->requestId, text);
        message.object->logValues = AllocateZeroed<NKWebKit::InspectorAbi::JsonLogValue>(2);
        message.object->logValueCapacity = message.object->logValueCount = 2;
        Share(message.object->logValues[0].value, text);
        Share(message.object->logValues[1].value, text);
        message.object->arguments = MakeArguments(handles, {FirstCell});
        message.object->globalObject.slot = handles.Make(SecondCell);
        ScriptCallStackRef stack = _ZN9Inspector15ScriptCallStack6createEv();
        stack.ptr->refCount = 2;
        message.object->callStack = stack.ptr;
        Require(text.impl->refCount == references + 10);
        destroy(message.object);
        Require(text.impl->refCount == references && stack.ptr->refCount == 1);
        handles.RequireUnused();
    }
    const Message empty;
    _ZN9Inspector14ConsoleMessageD1Ev(empty.object);
}

void CheckNullObjects() {
    context = "null objects";
    RequireThrows<std::invalid_argument>([] { _ZN9Inspector14ConsoleMessageD1Ev(nullptr); });
    RequireThrows<std::invalid_argument>([] { _ZNK9Inspector14ConsoleMessage4typeEv(nullptr); });
    RequireThrows<std::invalid_argument>([] { _ZNK9Inspector15ScriptArguments12globalObjectEv(nullptr); });
}

}  // namespace

int main() {
    ProgramSdkVersion::Set(0);
    RunTests({&CheckArguments, &CheckFields, &CheckRepeatEvent, &CheckClear, &CheckDestruction, &CheckNullObjects});
    std::puts("Inspector console messages passed");
}
