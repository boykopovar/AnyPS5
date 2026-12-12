#pragma once

#include "SceTypes.hpp"

extern "C" {

int APS5_VABI sceMusicFwAddSrc(const void* a1, const void* a2, const void* a3);
int APS5_VABI sceMusicFwFinalize();
int APS5_VABI sceMusicFwGetCapability(std::int32_t handle, void* output);
int APS5_VABI sceMusicFwGetDuration(std::int32_t handle, void* output);
int APS5_VABI sceMusicFwGetShuffle(std::int32_t handle, void* output);
int APS5_VABI sceMusicFwGetVolume2(void* output);
int APS5_VABI sceMusicFwInitialize();
int APS5_VABI sceMusicFwInitialize2(const void* param);
int APS5_VABI sceMusicFwIsPaused(std::int32_t handle, void* output);
int APS5_VABI sceMusicFwIsSeeking(std::int32_t handle, void* output);
int APS5_VABI sceMusicFwLoad(std::int32_t handle);
int APS5_VABI sceMusicFwPause(std::int32_t handle);
int APS5_VABI sceMusicFwPlay(std::int32_t handle);
int APS5_VABI sceMusicFwSetMuted(std::int32_t handle, bool muted);
int APS5_VABI sceMusicFwSetVolume2();
int APS5_VABI sceMusicFwStop(std::int32_t handle);
int APS5_VABI libSceMusicFrameworkInterfaceUnknown_X9GN6gWabWM_nid_no_patch(std::int32_t handle, void* output);
int APS5_VABI sceMusicFwRegisterNotifyMessage(const void* a1, const void* a2, const void* a3);
int APS5_VABI sceMusicFwUnregisterNotifyMessage(std::int32_t handle);
int APS5_VABI sceMusicFwAbortMessage(std::int32_t handle);

}
