#pragma once

#include "SceTypes.hpp"

extern "C" {

int APS5_VABI sceGnmSetPsShader(std::uint32_t* cmd, std::uint32_t size, const std::uint32_t* regs);
int APS5_VABI sceGnmSetVsShader(std::uint32_t* cmd, std::uint32_t size, const std::uint32_t* regs, std::uint32_t modifier);
int APS5_VABI sceGnmSetCsShader(std::uint32_t* cmd, std::uint32_t size, const std::uint32_t* regs);
int APS5_VABI sceGnmSetEsShader(std::uint32_t* cmd, std::uint32_t size, const std::uint32_t* regs, std::uint32_t modifier);
int APS5_VABI sceGnmSetGsShader(std::uint32_t* cmd, std::uint32_t size, const std::uint32_t* regs);
int APS5_VABI sceGnmSetHsShader(std::uint32_t* cmd, std::uint32_t size, const std::uint32_t* regs, std::uint32_t lsHsConfig);
int APS5_VABI sceGnmSetLsShader(std::uint32_t* cmd, std::uint32_t size, const std::uint32_t* regs, std::uint32_t modifier);
std::uint32_t APS5_VABI sceGnmDrawInitDefaultHardwareState_nid_disambig1(std::uint32_t* cmd, std::uint32_t size);
std::uint32_t APS5_VABI sceGnmDrawInitDefaultHardwareState175(std::uint32_t* cmd, std::uint32_t size);
std::uint32_t APS5_VABI sceGnmDrawInitDefaultHardwareState200_nid_disambig1(std::uint32_t* cmd, std::uint32_t size);
std::uint32_t APS5_VABI sceGnmDrawInitDefaultHardwareState350_nid_disambig1(std::uint32_t* cmd, std::uint32_t size);
std::uint32_t APS5_VABI sceGnmDrawInitToDefaultContextState_nid_disambig1(std::uint32_t* cmd, std::uint32_t size);
std::uint32_t APS5_VABI sceGnmDrawInitToDefaultContextState400_nid_disambig1(std::uint32_t* cmd, std::uint32_t size);
std::uint32_t APS5_VABI sceGnmDispatchInitDefaultHardwareState(std::uint32_t* cmd, std::uint32_t size);
int APS5_VABI sceGnmSetVgtControl_nid_disambig1(std::uint32_t* cmdbuf, std::uint32_t size, std::uint32_t primGroupSizeMinusOne, std::uint32_t partialVsWaveMode, std::uint32_t switchOnlyOnEop);
int APS5_VABI sceGnmResetVgtControl_nid_disambig1(std::uint32_t* cmdbuf, std::uint32_t size);
int APS5_VABI sceGnmInsertPushMarker(std::uint32_t* cmd, std::uint32_t size, const char* marker);
int APS5_VABI sceGnmInsertSetMarker(std::uint32_t* cmd, std::uint32_t size, const char* marker);
int APS5_VABI sceGnmInsertPushColorMarker(std::uint32_t* cmd, std::uint32_t size, const char* marker, std::uint32_t color);
int APS5_VABI sceGnmInsertPopMarker(std::uint32_t* cmd, std::uint32_t size);
int APS5_VABI sceGnmInsertDingDongMarker_nid_disambig1(std::uint32_t* cmd, std::uint32_t size);
int APS5_VABI sceGnmInsertSetColorMarker(std::uint32_t* cmd, std::uint32_t size, const char* marker, std::uint32_t color);
int APS5_VABI sceGnmInsertWaitFlipDone(std::uint32_t* cmd, std::uint32_t size, std::uint32_t handle, std::uint32_t index);
int APS5_VABI sceGnmSubmitCommandBuffers(std::uint32_t count, std::uint32_t* const* dcbs, const std::uint32_t* dcbBytes, std::uint32_t* const* ccbs, const std::uint32_t* ccbBytes);
int APS5_VABI sceGnmSubmitAndFlipCommandBuffers(std::uint32_t count, std::uint32_t* const* dcbs, const std::uint32_t* dcbBytes, std::uint32_t* const* ccbs, const std::uint32_t* ccbBytes,
    std::uint32_t handle, std::uint32_t index, std::uint32_t flipMode, std::int64_t flipArg);
int APS5_VABI sceGnmSubmitDone();
int APS5_VABI sceGnmAreSubmitsAllowed();
void APS5_VABI sceGnmFlushGarlic();
int APS5_VABI sceGnmAddEqEvent(KernelEqueue eq, std::uint64_t id, void* udata);
int APS5_VABI sceGnmDeleteEqEvent(KernelEqueue eq, std::uint64_t id);
int APS5_VABI sceGnmGetEqEventType(const KernelEvent* ev);
int APS5_VABI sceGnmGetOffChipTessellationBufferSize_nid_disambig1(void);
bool APS5_VABI sceGnmDriverTraceInProgress_nid_disambig1(void);
bool APS5_VABI sceGnmIsUserPaEnabled();
bool APS5_VABI sceGnmDriverCaptureInProgress();
int APS5_VABI sceGnmCreateWorkloadStream_nid_disambig1(std::uint64_t name, std::uint32_t* stream);
int APS5_VABI sceGnmBeginWorkload_nid_disambig1(std::uint32_t stream, std::uint64_t* workload);
int APS5_VABI sceGnmEndWorkload_nid_disambig1(std::uint64_t workload);
int APS5_VABI sceGnmDriverTriggerCapture();
int APS5_VABI sceGnmValidateCommandBuffers();
bool APS5_VABI sceRazorIsLoaded();
int APS5_VABI sceRazorCaptureImmediate();
int APS5_VABI sceRazorCaptureSinceLastFlip();
int APS5_VABI sceRazorCaptureCommandBuffersOnlyImmediate();
int APS5_VABI sceRazorCaptureCommandBuffersOnlySinceLastFlip();
int APS5_VABI sceGnmDebugHardwareStatus();
int APS5_VABI sceGnmDingDong(std::uint32_t id, std::uint32_t nextOffsetInDwords);
int APS5_VABI sceGnmDisableMipStatsReport();
int APS5_VABI sceGnmGetEqTimeStamp();
std::uint64_t APS5_VABI sceGnmGetTheTessellationFactorRingBufferBaseAddress();
int APS5_VABI sceGnmLogicalCuIndexToPhysicalCuIndex(std::uint32_t engine, std::uint32_t cuIndex);
std::uint32_t APS5_VABI sceGnmLogicalCuMaskToPhysicalCuMask(std::uint32_t, std::uint32_t mask);
int APS5_VABI sceGnmMapComputeQueue(std::uint32_t pipe, std::uint32_t queue, void* ring, std::uint32_t ringSizeInDwords, void* readOffset);
int APS5_VABI sceGnmRequestFlipAndSubmitDone();
int APS5_VABI sceGnmRequestMipStatsReportAndReset(void* reportBuffer, std::uint32_t reportSize);
int APS5_VABI sceGnmSetGsRingSizes(std::uint32_t esgsRingSize, std::uint32_t gsvsRingSize);
int APS5_VABI sceGnmSetupMipStatsReport(void* reportBuffer, std::uint32_t reportSize);
int APS5_VABI sceGnmUnmapComputeQueue(std::uint32_t id);
int APS5_VABI sceGnmSetEmbeddedPsShader_nid_disambig1(std::uint32_t* cmdbuf, std::uint32_t, std::uint32_t shaderId, std::uint32_t);
int APS5_VABI sceGnmSetEmbeddedVsShader_nid_disambig1(std::uint32_t* cmdbuf, std::uint32_t, std::uint32_t shaderId, std::uint32_t);
int APS5_VABI sceGnmDestroyWorkloadStream_nid_disambig1(std::uint32_t stream);
int APS5_VABI sceGnmDingDongForWorkload_nid_disambig1(std::uint32_t vqueueId, std::uint32_t nextOffsetDw, std::uint64_t workloadId);
int APS5_VABI sceGnmGetGpuBlockStatus_nid_disambig1(void);
int APS5_VABI sceGnmGetGpuCoreClockFrequency_nid_disambig1(void);
int APS5_VABI sceGnmGetGpuInfoStatus_nid_disambig1(void);
int APS5_VABI sceGnmGetLastWaitedAddress_nid_disambig1(void);
int APS5_VABI sceGnmGetNumTcaUnits_nid_disambig1(void);
int APS5_VABI sceGnmGetPhysicalCounterFromVirtualized_nid_disambig1(void);
int APS5_VABI sceGnmGetProtectionFaultTimeStamp_nid_disambig1(void);
int APS5_VABI sceGnmGetShaderProgramBaseAddress_nid_disambig1(void);
int APS5_VABI sceGnmGetShaderStatus_nid_disambig1(void);
int APS5_VABI sceGnmInsertThreadTraceMarker_nid_disambig1(void);
int APS5_VABI sceGnmLogicalTcaUnitToPhysical_nid_disambig1(std::uint32_t unit);
int APS5_VABI sceGnmMapComputeQueueWithPriority_nid_disambig1(std::uint32_t pipe, std::uint32_t queue, void* ring, std::uint32_t ringSizeInDwords, void* readOffset, std::uint32_t priority);
int APS5_VABI sceGnmRequestFlipAndSubmitDoneForWorkload_nid_disambig1(std::uint64_t workload, std::uint32_t* cmdbuf, std::uint32_t size, std::uint32_t handle, std::uint32_t index, std::uint32_t flipMode, std::int64_t flipArg);
int APS5_VABI sceGnmSetWaveLimitMultipliers_nid_disambig1(std::uint32_t, const std::uint8_t*);
int APS5_VABI sceGnmSubmitAndFlipCommandBuffersForWorkload_nid_disambig1(std::uint64_t workload, std::uint32_t count, std::uint32_t* const* dcbs, const std::uint32_t* dcbBytes, std::uint32_t* const* ccbs, const std::uint32_t* ccbBytes,
    std::uint32_t handle, std::uint32_t index, std::uint32_t flipMode, std::int64_t flipArg);
int APS5_VABI sceGnmSubmitCommandBuffersForWorkload_nid_disambig1(std::uint64_t workload, std::uint32_t count, std::uint32_t* const* dcbs, const std::uint32_t* dcbBytes, std::uint32_t* const* ccbs, const std::uint32_t* ccbBytes);
int APS5_VABI sceGnmValidateDisableDiagnostics_nid_disambig1(void);
int APS5_VABI sceGnmValidateDisableDiagnostics2_nid_disambig1(void);
int APS5_VABI sceGnmValidateDispatchCommandBuffers_nid_disambig1(void);
int APS5_VABI sceGnmValidateDrawCommandBuffers_nid_disambig1(void);
int APS5_VABI sceGnmValidateGetDiagnosticInfo_nid_disambig1(void);
int APS5_VABI sceGnmValidateGetDiagnostics_nid_disambig1(void);
int APS5_VABI sceGnmValidateGetVersion_nid_disambig1(void);
int APS5_VABI sceGnmValidateOnSubmitEnabled_nid_disambig1(void);
int APS5_VABI sceGnmValidateResetState_nid_disambig1(void);
int APS5_VABI sceGnmValidationRegisterMemoryCheckCallback_nid_disambig1(void);


int APS5_VABI sceGnmComputeWaitOnAddress_nid_disambig1(std::uint32_t* cmdbuf, std::uint32_t size, std::uint64_t address, std::uint32_t mask, std::uint32_t compare, std::uint32_t reference);
int APS5_VABI sceGnmComputeWaitSemaphore_nid_disambig1(std::uint32_t* cmdbuf, std::uint32_t size, std::uint64_t semaphoreAddress, std::uint32_t flags);
int APS5_VABI sceGnmDispatchDirect_nid_disambig1(std::uint32_t* cmdbuf, std::uint32_t size, std::uint32_t threadsX, std::uint32_t threadsY, std::uint32_t threadsZ, std::uint32_t flags);
int APS5_VABI sceGnmDispatchIndirect_nid_disambig1(std::uint32_t* cmdbuf, std::uint32_t size, std::uint32_t dataOffset, std::uint32_t flags);
int APS5_VABI sceGnmDispatchIndirectOnMec_nid_disambig1(std::uint32_t* cmdbuf, std::uint32_t size, std::uint64_t args, std::uint32_t modifier);
int APS5_VABI sceGnmSetCsShaderWithModifier_nid_disambig1(std::uint32_t* cmdbuf, std::uint32_t size, const std::uint32_t* regs, std::uint32_t modifier);
int APS5_VABI sceGnmSetPsShader350_nid_disambig1(std::uint32_t* cmdbuf, std::uint32_t size, const std::uint32_t* regs);
int APS5_VABI sceGnmUpdateGsShader_nid_disambig1(std::uint32_t* cmdbuf, std::uint32_t size, const std::uint32_t* regs);
int APS5_VABI sceGnmUpdateHsShader_nid_disambig1(std::uint32_t* cmdbuf, std::uint32_t size, const std::uint32_t* regs, std::uint32_t lsHsConfig);
int APS5_VABI sceGnmUpdatePsShader_nid_disambig1(std::uint32_t* cmdbuf, std::uint32_t size, const std::uint32_t* regs);
int APS5_VABI sceGnmUpdatePsShader350_nid_disambig1(std::uint32_t* cmdbuf, std::uint32_t size, const std::uint32_t* regs);
int APS5_VABI sceGnmUpdateVsShader_nid_disambig1(std::uint32_t* cmdbuf, std::uint32_t size, const std::uint32_t* regs, std::uint32_t modifier);
int APS5_VABI sceGnmRegisterOwner_nid_disambig1(void* handle, const char* name);
int APS5_VABI sceGnmSetResourceRegistrationUserMemory_nid_disambig1(void);
int APS5_VABI sceGnmGetResourceShaderGuid_nid_disambig1(void);
int APS5_VABI sceGnmGetResourceName_nid_disambig1(void);
int APS5_VABI sceGnmGetResourceType_nid_disambig1(void);
int APS5_VABI sceGnmRegisterGdsResource_nid_disambig1(void);
int APS5_VABI sceGnmGetOwnerName_nid_disambig1(void);
int APS5_VABI sceGnmRegisterResource_nid_disambig1(void);
int APS5_VABI sceGnmUnregisterAllResourcesForOwner_nid_disambig1(void);
int APS5_VABI sceGnmUnregisterResource_nid_disambig1(void);
int APS5_VABI sceGnmSetResourceUserData_nid_disambig1(void);
int APS5_VABI sceGnmQueryResourceRegistrationUserMemoryRequirements_nid_disambig1(void);
int APS5_VABI sceGnmGetResourceBaseAddressAndSizeInBytes_nid_disambig1(void);
int APS5_VABI sceGnmFindResourcesPublic_nid_disambig1(void);
int APS5_VABI sceGnmGetResourceUserData_nid_disambig1(void);
int APS5_VABI sceGnmUnregisterOwnerAndResources_nid_disambig1(void);
int APS5_VABI sceGnmRegisterOwnerForSystem_nid_disambig1(void);

}
