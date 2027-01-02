#include "JscHandleSupport.hpp"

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
    RunTests({&CheckArguments, &CheckFields, &CheckClear, &CheckDestruction, &CheckNullObjects});
    std::puts("Inspector console messages passed");
}
