#pragma once

#include "prx/libSceNKWebKit/src/InspectorJavaScriptAgentsAbi.hpp"

extern "C" {

void APS5_VABI _ZN9Inspector18InspectorHeapAgent17didGarbageCollectEN3JSC15CollectionScopeE(NKWebKit::InspectorAbi::InspectorHeapAgent* self, NKWebKit::InspectorAbi::CollectionScope scope);
void APS5_VABI _ZN9Inspector18InspectorHeapAgent18willGarbageCollectEv(NKWebKit::InspectorAbi::InspectorHeapAgent* self);
void APS5_VABI _ZN9Inspector18InspectorHeapAgent29dispatchGarbageCollectedEventENS_8Protocol4Heap17GarbageCollection4TypeEN3WTF7SecondsES6_(NKWebKit::InspectorAbi::InspectorHeapAgent* self, NKWebKit::InspectorAbi::GarbageCollectionType type, double startTime, double endTime);
void APS5_VABI _ZN9Inspector18InspectorHeapAgentD0Ev(NKWebKit::InspectorAbi::InspectorHeapAgent* self);
void APS5_VABI _ZN9Inspector18InspectorHeapAgentD1Ev(NKWebKit::InspectorAbi::InspectorHeapAgent* self);
void APS5_VABI _ZN9Inspector18InspectorHeapAgentD2Ev(NKWebKit::InspectorAbi::InspectorHeapAgent* self);
void APS5_VABI _ZN9Inspector19InspectorAuditAgentD0Ev(NKWebKit::InspectorAbi::InspectorAuditAgent* self);
void APS5_VABI _ZN9Inspector19InspectorAuditAgentD1Ev(NKWebKit::InspectorAbi::InspectorAuditAgent* self);
void APS5_VABI _ZN9Inspector19InspectorAuditAgentD2Ev(NKWebKit::InspectorAbi::InspectorAuditAgent* self);
void APS5_VABI _ZN9Inspector21InspectorRuntimeAgent6enableERN3WTF6StringE(NKWebKit::InspectorAbi::InspectorRuntimeAgent* self, NKWebKit::WtfAbi::String& errorString);
void APS5_VABI _ZN9Inspector21InspectorRuntimeAgentD0Ev(NKWebKit::InspectorAbi::InspectorRuntimeAgent* self);
void APS5_VABI _ZN9Inspector21InspectorRuntimeAgentD1Ev(NKWebKit::InspectorAbi::InspectorRuntimeAgent* self);
void APS5_VABI _ZN9Inspector21InspectorRuntimeAgentD2Ev(NKWebKit::InspectorAbi::InspectorRuntimeAgent* self);
void APS5_VABI _ZN9Inspector28InspectorScriptProfilerAgent17didEvaluateScriptEN3WTF7SecondsEN3JSC15ProfilingReasonE(NKWebKit::InspectorAbi::InspectorScriptProfilerAgent* self, double startTime, NKWebKit::InspectorAbi::ProfilingReason reason);
void APS5_VABI _ZN9Inspector28InspectorScriptProfilerAgent8addEventEN3WTF7SecondsES2_N3JSC15ProfilingReasonE(NKWebKit::InspectorAbi::InspectorScriptProfilerAgent* self, double startTime, double endTime, NKWebKit::InspectorAbi::ProfilingReason reason);
void APS5_VABI _ZN9Inspector28InspectorScriptProfilerAgentD0Ev(NKWebKit::InspectorAbi::InspectorScriptProfilerAgent* self);
void APS5_VABI _ZN9Inspector28InspectorScriptProfilerAgentD1Ev(NKWebKit::InspectorAbi::InspectorScriptProfilerAgent* self);
bool APS5_VABI _ZNK9Inspector19InspectorAuditAgent14hasActiveAuditEv(const NKWebKit::InspectorAbi::InspectorAuditAgent* self);
bool APS5_VABI _ZNK9Inspector28InspectorScriptProfilerAgent18isAlreadyProfilingEv(const NKWebKit::InspectorAbi::InspectorScriptProfilerAgent* self);
void APS5_VABI _ZThn16_N9Inspector18InspectorHeapAgentD0Ev(void* handler);
void APS5_VABI _ZThn16_N9Inspector18InspectorHeapAgentD1Ev(void* handler);
void APS5_VABI _ZThn16_N9Inspector19InspectorAuditAgentD0Ev(void* handler);
void APS5_VABI _ZThn16_N9Inspector21InspectorRuntimeAgentD0Ev(void* handler);
void APS5_VABI _ZThn16_N9Inspector21InspectorRuntimeAgentD1Ev(void* handler);
void APS5_VABI _ZThn16_N9Inspector28InspectorScriptProfilerAgentD0Ev(void* handler);
void APS5_VABI _ZThn16_N9Inspector28InspectorScriptProfilerAgentD1Ev(void* handler);
void APS5_VABI _ZThn24_N9Inspector18InspectorHeapAgent17didGarbageCollectEN3JSC15CollectionScopeE(void* observer, NKWebKit::InspectorAbi::CollectionScope scope);
void APS5_VABI _ZThn24_N9Inspector18InspectorHeapAgent18willGarbageCollectEv(void* observer);
void APS5_VABI _ZThn24_N9Inspector18InspectorHeapAgentD1Ev(void* observer);
void APS5_VABI _ZThn24_N9Inspector28InspectorScriptProfilerAgent17didEvaluateScriptEN3WTF7SecondsEN3JSC15ProfilingReasonE(void* profilingClient, double startTime, NKWebKit::InspectorAbi::ProfilingReason reason);
void APS5_VABI _ZThn24_N9Inspector28InspectorScriptProfilerAgentD0Ev(void* profilingClient);
void APS5_VABI _ZThn24_N9Inspector28InspectorScriptProfilerAgentD1Ev(void* profilingClient);
bool APS5_VABI _ZThn24_NK9Inspector28InspectorScriptProfilerAgent18isAlreadyProfilingEv(const void* profilingClient);

}
