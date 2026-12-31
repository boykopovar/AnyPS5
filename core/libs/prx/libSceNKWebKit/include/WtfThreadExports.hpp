#pragma once

#include "SceTypes.hpp"
#include "prx/libSceNKWebKit/src/WtfDumpStreamAbi.hpp"
#include "prx/libSceNKWebKit/src/WtfThreadAbi.hpp"

extern "C" {

void APS5_VABI _ZN3WTF6ThreadD1Ev(NKWebKit::WtfAbi::Thread* self);
void APS5_VABI _ZN3WTF6ThreadD2Ev(NKWebKit::WtfAbi::Thread* self);
NKWebKit::WtfAbi::Thread* APS5_VABI _ZN3WTF6Thread20initializeCurrentTLSEv();
unsigned APS5_VABI _ZN3WTF6Thread20numberOfThreadGroupsEv(NKWebKit::WtfAbi::Thread* self);
void APS5_VABI _ZN3WTF6Thread14changePriorityEi(NKWebKit::WtfAbi::Thread* self, int delta);
int APS5_VABI _ZN3WTF6Thread17waitForCompletionEv(NKWebKit::WtfAbi::Thread* self);
void APS5_VABI _ZN3WTF6Thread6detachEv(NKWebKit::WtfAbi::Thread* self);
bool APS5_VABI _ZN3WTF6Thread6signalEi(NKWebKit::WtfAbi::Thread* self, int signalNumber);
void APS5_VABI _ZNK3WTF6Thread4dumpERNS_11PrintStreamE(const NKWebKit::WtfAbi::Thread* self, NKWebKit::WtfDumpAbi::PrintStream* out);
bool APS5_VABI _ZN3WTF37canCurrentThreadAccessThreadLocalDataERNS_6ThreadE(NKWebKit::WtfAbi::Thread* thread);
void APS5_VABI _ZN3WTF11ThreadGroupD2Ev(NKWebKit::WtfAbi::ThreadGroup* self);
NKWebKit::WtfAbi::ThreadGroupAddResult APS5_VABI _ZN3WTF11ThreadGroup3addERKNS_14AbstractLockerERNS_6ThreadE(NKWebKit::WtfAbi::ThreadGroup* self, const void* locker, NKWebKit::WtfAbi::Thread* thread);
NKWebKit::WtfAbi::ThreadGroupAddResult APS5_VABI _ZN3WTF11ThreadGroup3addERNS_6ThreadE(NKWebKit::WtfAbi::ThreadGroup* self, NKWebKit::WtfAbi::Thread* thread);

}
