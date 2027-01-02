#pragma once

#include "prx/libSceNKWebKit/src/InspectorTargetAbi.hpp"

extern "C" {

void APS5_VABI _ZN9Inspector15InspectorTarget17setResumeCallbackEON3WTF8FunctionIFvvEEE(NKWebKit::InspectorAbi::InspectorTarget* self, NKWebKit::WtfAbi::VoidFunction& callback);
void APS5_VABI _ZN9Inspector15InspectorTarget5pauseEv(NKWebKit::InspectorAbi::InspectorTarget* self);
void APS5_VABI _ZN9Inspector15InspectorTarget6resumeEv(NKWebKit::InspectorAbi::InspectorTarget* self);
void APS5_VABI _ZN9Inspector15InspectorTargetC2Ev(NKWebKit::InspectorAbi::InspectorTarget* self);
void APS5_VABI _ZN9Inspector15InspectorTargetD0Ev(NKWebKit::InspectorAbi::InspectorTarget* self);
void APS5_VABI _ZN9Inspector15InspectorTargetD1Ev(NKWebKit::InspectorAbi::InspectorTarget* self);
void APS5_VABI _ZN9Inspector15InspectorTargetD2Ev(NKWebKit::InspectorAbi::InspectorTarget* self);
bool APS5_VABI _ZNK9Inspector15InspectorTarget8isPausedEv(const NKWebKit::InspectorAbi::InspectorTarget* self);

}
