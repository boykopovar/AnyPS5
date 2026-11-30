#include "GuestObject.hpp"
#include "prx/libSceNKWebKit/include/InspectorStateExports.hpp"

using namespace NKWebKit::Tests;

namespace {

void CheckConsoleMessage() {
    GuestObject<96> message;
    message.Put<std::uint8_t>(0, 6);
    message.Put<std::uint32_t>(72, 1);
    auto before = message;
    _ZN9Inspector14ConsoleMessage14incrementCountEv(message.Data());
    Require(message.Get<std::uint32_t>(72) == 2 && OnlyChanged(before, message, 72, 4));
    Require(_ZNK9Inspector14ConsoleMessage6sourceEv(message.Data()) == 6);
    RequireInvalidArgument([] { _ZN9Inspector14ConsoleMessage14incrementCountEv(nullptr); });
}

void CheckDebuggerAgent() {
    GuestObject<64> debugger, agent;
    agent.Put<void*>(56, debugger.Data());
    for (unsigned flags = 0; flags < 256; ++flags) {
        debugger.Put(40, static_cast<std::uint8_t>(flags));
        Require(_ZNK9Inspector22InspectorDebuggerAgent8isPausedEv(agent.Data()) == ((flags & 0x10) != 0));
        Require(_ZNK9Inspector22InspectorDebuggerAgent17breakpointsActiveEv(agent.Data()) == ((flags & 0x20) != 0));
        for (const bool suppress : {false, true}) {
            debugger.Put(40, static_cast<std::uint8_t>(flags));
            auto before = debugger;
            _ZN9Inspector22InspectorDebuggerAgent20setSuppressAllPausesEb(agent.Data(), suppress);
            Require(debugger.bytes[40] == static_cast<std::uint8_t>(suppress ? flags | 0x80 : flags & ~0x80u));
            Require(OnlyChanged(before, debugger, 40, 1));
        }
    }
}

void CheckTargets() {
    GuestObject<24> source, controllable, inspection;
    source.Put<std::uint32_t>(8, 42);
    source.Put<bool>(12, true);

    auto before = controllable;
    Require(_ZN9Inspector24RemoteControllableTargetaSERKS0_(controllable.Data(), source.Data()) == controllable.Data());
    Require(controllable.Get<std::uint32_t>(8) == 42 && OnlyChanged(before, controllable, 8, 4));

    before = inspection;
    Require(_ZN9Inspector22RemoteInspectionTargetaSERKS0_(inspection.Data(), source.Data()) == inspection.Data());
    Require(inspection.Get<std::uint32_t>(8) == 42 && inspection.bytes[12] == 1 && OnlyChanged(before, inspection, 8, 5));
}

}

int main() {
    CheckConsoleMessage();
    CheckDebuggerAgent();
    CheckTargets();
}
