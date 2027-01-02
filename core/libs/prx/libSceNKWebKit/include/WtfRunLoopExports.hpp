#pragma once

#include "SceTypes.hpp"
#include "prx/libSceNKWebKit/src/WtfRunLoopAbi.hpp"

extern "C" {

NKWebKit::WtfAbi::RunLoop* APS5_VABI _ZN3WTF7RunLoop7currentEv();
NKWebKit::WtfAbi::RunLoop* APS5_VABI _ZN3WTF7RunLoop4mainEv();
void APS5_VABI _ZN3WTF7RunLoop8dispatchEONS_8FunctionIFvvEEE(NKWebKit::WtfAbi::RunLoop* self, NKWebKit::WtfAbi::VoidFunction* function);
void* APS5_VABI _ZN3WTF7RunLoop13dispatchAfterENS_7SecondsEONS_8FunctionIFvvEEE(void* resultOrSelf, double delay, void* selfOrFunction, NKWebKit::WtfAbi::VoidFunction* functionAfterSelf);
void APS5_VABI _ZN3WTF7RunLoop38suspendFunctionDispatchForCurrentCycleEv(NKWebKit::WtfAbi::RunLoop* self);
void APS5_VABI _ZN3WTF7RunLoop3runEv();
NKWebKit::WtfAbi::RunLoopCycleResult APS5_VABI _ZN3WTF7RunLoop5cycleEj(unsigned mode);
void APS5_VABI _ZN3WTF7RunLoop4stopEv(NKWebKit::WtfAbi::RunLoop* self);
void APS5_VABI _ZN3WTF7RunLoop17setWakeUpCallbackEONS_8FunctionIFvvEEE(NKWebKit::WtfAbi::VoidFunction* function);
void APS5_VABI _ZN3WTF7RunLoop9TimerBaseC2ERS0_(NKWebKit::WtfAbi::TimerBase* self, NKWebKit::WtfAbi::RunLoop* runLoop);
void APS5_VABI _ZN3WTF7RunLoop9TimerBaseD1Ev(NKWebKit::WtfAbi::TimerBase* self);
void APS5_VABI _ZN3WTF7RunLoop9TimerBaseD2Ev(NKWebKit::WtfAbi::TimerBase* self);
void APS5_VABI _ZN3WTF7RunLoop9TimerBase5startENS_7SecondsEb(NKWebKit::WtfAbi::TimerBase* self, double interval, bool repeating);
void APS5_VABI _ZN3WTF7RunLoop9TimerBase4stopEv(NKWebKit::WtfAbi::TimerBase* self);
bool APS5_VABI _ZNK3WTF7RunLoop9TimerBase8isActiveEv(const NKWebKit::WtfAbi::TimerBase* self);
double APS5_VABI _ZNK3WTF7RunLoop9TimerBase16secondsUntilFireEv(const NKWebKit::WtfAbi::TimerBase* self);

}
