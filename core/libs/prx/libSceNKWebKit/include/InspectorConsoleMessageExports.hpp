#pragma once

#include "prx/libSceNKWebKit/src/InspectorConsoleMessageAbi.hpp"

namespace NKWebKit::InspectorAbi {
struct FrontendDispatcher;
}

extern "C" {

void APS5_VABI _ZN9Inspector14ConsoleMessage14incrementCountEv(NKWebKit::InspectorAbi::ConsoleMessage* self);
void APS5_VABI _ZN9Inspector14ConsoleMessage26updateRepeatCountInConsoleERNS_25ConsoleFrontendDispatcherE(NKWebKit::InspectorAbi::ConsoleMessage* self, NKWebKit::InspectorAbi::FrontendDispatcher* dispatcher);
void APS5_VABI _ZN9Inspector14ConsoleMessage5clearEv(NKWebKit::InspectorAbi::ConsoleMessage* self);
void APS5_VABI _ZN9Inspector14ConsoleMessageD1Ev(NKWebKit::InspectorAbi::ConsoleMessage* self);
void APS5_VABI _ZN9Inspector14ConsoleMessageD2Ev(NKWebKit::InspectorAbi::ConsoleMessage* self);
void APS5_VABI _ZN9Inspector15ScriptArgumentsD1Ev(NKWebKit::InspectorAbi::ScriptArguments* self);
void APS5_VABI _ZN9Inspector15ScriptArgumentsD2Ev(NKWebKit::InspectorAbi::ScriptArguments* self);
void* APS5_VABI _ZNK9Inspector14ConsoleMessage12globalObjectEv(const NKWebKit::InspectorAbi::ConsoleMessage* self);
unsigned APS5_VABI _ZNK9Inspector14ConsoleMessage13argumentCountEv(const NKWebKit::InspectorAbi::ConsoleMessage* self);
std::uint8_t APS5_VABI _ZNK9Inspector14ConsoleMessage4typeEv(const NKWebKit::InspectorAbi::ConsoleMessage* self);
std::uint8_t APS5_VABI _ZNK9Inspector14ConsoleMessage5levelEv(const NKWebKit::InspectorAbi::ConsoleMessage* self);
std::uint8_t APS5_VABI _ZNK9Inspector14ConsoleMessage6sourceEv(const NKWebKit::InspectorAbi::ConsoleMessage* self);
std::uint64_t APS5_VABI _ZNK9Inspector15ScriptArguments10argumentAtEm(const NKWebKit::InspectorAbi::ScriptArguments* self, std::size_t index);
void* APS5_VABI _ZNK9Inspector15ScriptArguments12globalObjectEv(const NKWebKit::InspectorAbi::ScriptArguments* self);

}
