#pragma once

#include "InspectorTestSupport.hpp"

#include <limits>

namespace InspectorTest {

using NKWebKit::InspectorAbi::AgentVtable;
using NKWebKit::InspectorAbi::HandlerOffset;
using NKWebKit::InspectorAbi::InspectorEnvironment;
using NKWebKit::InspectorAbi::InspectorEnvironmentVtable;
using NKWebKit::InspectorAbi::Stopwatch;

inline std::string TakeAll(Session& session) {
    std::string text;
    for (const std::string& message : session.channel.messages) text += message + "\n";
    session.channel.messages.clear();
    return text;
}

inline std::string Send(Session& session, std::string_view method, std::string_view parameters = "") {
    std::string message = "{\"id\":1,\"method\":\"" + std::string(method) + "\"";
    if (!parameters.empty()) message += ",\"params\":" + std::string(parameters);
    _ZN9Inspector17BackendDispatcher8dispatchERKN3WTF6StringE(session.backend, Make(message + "}"));
    return TakeAll(session);
}

inline const std::string Success = "{\"result\":{},\"id\":1}\n";

inline std::string Failure(const std::string& message) {
    return ErrorResponse({{-32000, message}}, "1") + "\n";
}

template<typename TCommands, typename TAgent>
const AgentVtable<TCommands>& VtableOf(const TAgent& agent) {
    using Vtable = AgentVtable<TCommands>;
    constexpr std::size_t PointerSize = sizeof(void*);
    constexpr std::size_t HandlerHeader = offsetof(Vtable, handlerOffsetToTop) / PointerSize;
    const auto* table = reinterpret_cast<const Vtable*>(reinterpret_cast<const char*>(agent.vtable) - offsetof(Vtable, base));
    Require(!table->offsetToTop && !table->typeInfo);
    Require(table->handlerOffsetToTop == -HandlerOffset && !table->handlerTypeInfo);
    Require(reinterpret_cast<const void*>(agent.handler.vtable) == &table->handlerCommands);
    const void* const* slots = reinterpret_cast<const void* const*>(table);
    for (std::size_t slot = 0; slot < sizeof(Vtable) / PointerSize; ++slot) {
        const bool isHeader = slot < 2 || slot == HandlerHeader || slot == HandlerHeader + 1;
        Require(isHeader || slots[slot]);
    }
    return *table;
}

struct Environment {
    InspectorEnvironment base;
    bool hasDeveloperExtras;
    bool canAccessScriptState;
    int initializedCount;
    int accessCount;
    void* lastGlobalObject;
    Stopwatch stopwatch;

    explicit Environment(bool answer = false);
};

inline Environment& EnvironmentOf(const InspectorEnvironment* environment) {
    return *reinterpret_cast<Environment*>(const_cast<InspectorEnvironment*>(environment));
}

inline const InspectorEnvironmentVtable EnvironmentVtable = {
    nullptr, nullptr,
    [](const InspectorEnvironment* self) APS5_VABI { return EnvironmentOf(self).hasDeveloperExtras; },
    [](const InspectorEnvironment* self, void* globalObject) APS5_VABI {
        Environment& environment = EnvironmentOf(self);
        ++environment.accessCount;
        environment.lastGlobalObject = globalObject;
        return environment.canAccessScriptState;
    },
    nullptr, nullptr,
    [](InspectorEnvironment* self) APS5_VABI { ++EnvironmentOf(self).initializedCount; },
    [](const InspectorEnvironment* self) APS5_VABI { return &EnvironmentOf(self).stopwatch; },
    nullptr, nullptr};

inline Environment::Environment(bool answer) : base{&EnvironmentVtable}, hasDeveloperExtras(answer), canAccessScriptState(answer), initializedCount(0), accessCount(0), lastGlobalObject(nullptr), stopwatch{1, 0, std::numeric_limits<double>::quiet_NaN()} {}

template<typename TFunction>
void RequireNotImplemented(TFunction function, std::source_location location = std::source_location::current()) {
    std::string reason;
    try {
        function();
    } catch (const std::runtime_error& error) {
        reason = error.what();
    }
    Require(reason.ends_with(" not implemented"), location);
}

template<typename TAgent>
struct AgentMemory {
    TAgent* agent = AllocateZeroed<TAgent>();
    ~AgentMemory() { _ZN3WTF8fastFreeEPv(agent); }
};

}  // namespace InspectorTest
