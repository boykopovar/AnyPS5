#pragma once

#include "SceTypes.hpp"

extern "C" {

int APS5_VABI sceMusicFwGetCurrentTime(std::int32_t handle, void* output);
int APS5_VABI sceMusicFwGetLoop(std::int32_t handle, std::int32_t* output);
int APS5_VABI sceMusicFwGetMuted(std::int32_t handle, void* output);
int APS5_VABI sceMusicFwGetNetworkState(std::int32_t handle, std::int32_t* output);
int APS5_VABI sceMusicFwGetVolume(std::int32_t handle, void* output);
int APS5_VABI sceMusicFwIsEnded(std::int32_t handle, void* output);
int APS5_VABI sceMusicFwIsPlaying(std::int32_t handle, void* output);
int APS5_VABI sceMusicFwIsStopped(std::int32_t handle, void* output);
int APS5_VABI sceMusicFwRemoveSrc(std::int32_t handle);
int APS5_VABI sceMusicFwSendMessageAsynchronously(std::int32_t handle, std::int32_t message, const void* data, std::size_t dataSize, std::size_t a5, const void* a6, const void* a7);
int APS5_VABI sceMusicFwSendMessageSynchronously(std::int32_t handle, std::int32_t message, const void* data, std::size_t dataSize, std::size_t a5, const void* a6, const void* a7);
int APS5_VABI sceMusicFwSetCurrentTime(std::int32_t handle, double time);
int APS5_VABI sceMusicFwSetLoop(std::int32_t handle, std::int32_t loop);
int APS5_VABI sceMusicFwSetShuffle(std::int32_t handle, bool shuffle);
int APS5_VABI sceMusicFwSetVolume(std::int32_t handle, double volume);
int APS5_VABI sceMusicFwSkipNext(std::int32_t handle);
int APS5_VABI sceMusicFwSkipPrevious(std::int32_t handle);

}
