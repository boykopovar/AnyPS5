#pragma once

#include "SceTypes.hpp"
#include "prx/libSceNKWebKit/src/WtfMemoryPressureAbi.hpp"

extern "C" {

NKWebKit::WtfAbi::MemoryPressureHandler* APS5_VABI _ZN3WTF21MemoryPressureHandler9singletonEv();
void APS5_VABI _ZN3WTF21MemoryPressureHandler12setPageCountEj(unsigned pageCount);
void APS5_VABI _ZN3WTF21MemoryPressureHandler7installEv(NKWebKit::WtfAbi::MemoryPressureHandler* self);
void APS5_VABI _ZN3WTF21MemoryPressureHandler33setShouldUsePeriodicMemoryMonitorEb(NKWebKit::WtfAbi::MemoryPressureHandler* self, bool use);
void APS5_VABI _ZN3WTF21MemoryPressureHandler26triggerMemoryPressureEventEb(NKWebKit::WtfAbi::MemoryPressureHandler* self, bool isCritical);
NKWebKit::WtfAbi::MemoryUsagePolicy APS5_VABI _ZN3WTF21MemoryPressureHandler24currentMemoryUsagePolicyEv(NKWebKit::WtfAbi::MemoryPressureHandler* self);
void APS5_VABI _ZN3WTF21MemoryPressureHandler13releaseMemoryENS_8CriticalENS_11SynchronousE(NKWebKit::WtfAbi::MemoryPressureHandler* self, NKWebKit::WtfAbi::Critical critical, NKWebKit::WtfAbi::Synchronous synchronous);
void APS5_VABI _ZN3WTF21MemoryPressureHandler28beginSimulatedMemoryPressureEv(NKWebKit::WtfAbi::MemoryPressureHandler* self);
void APS5_VABI _ZN3WTF21MemoryPressureHandler26endSimulatedMemoryPressureEv(NKWebKit::WtfAbi::MemoryPressureHandler* self);
void APS5_VABI _ZN3WTF21MemoryPressureHandler15setProcessStateENS_18WebsamProcessStateE(NKWebKit::WtfAbi::MemoryPressureHandler* self, NKWebKit::WtfAbi::WebsamProcessState state);

}
